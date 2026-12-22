// SPDX-License-Identifier: MPL-2.0
#include "groove.h"
#include "hot.h"

#define B(n) ((uint8_t)(n))
#define S(n) ((uint8_t)(SC_GB_SLIDE | (n)))
#define T SC_GB_TIE
#define R SC_GB_REST
// Bit i of a lane is step i (0 = beat 1). A minor: A1 33, C2 36, G1 31, E1 28. Organ: Am (A3 C4 E4) then G (G3 B3
// D4); the bubble an octave over the bass, A2 45 / E3 52, G2 43 / D3 50. Keys an octave over the organ, inverted:
// C5 E5 A5 (72 76 81) then B4 D5 G5 (71 74 79). Guitar: E4 A4 C5 (64 69 72) then D4 G4 B4 (62 67 71); the stuck
// line A3 57 / G3 55, muted.
static const sc_groove_pat pats[SC_GROOVE_PATS] = {
    // one drop: kick and rim together on beat 3 only, hats on the eighths, a round sine bass that skips the one;
    // a soft shaker on the sixteenths between, a woodblock tick leading into beats 3 and 1
    // organ: the skank on 2 and 4, the bubble pushing the "a" of each beat
    { { 0x0100, 0x0100, 0x5555, 0xAAAA, 0x8080, 0 }, SC_WAVE_SINE, { R, R, B(33), T, T, R, B(36), T, R, R, B(31), T, B(28), T, S(31), S(33) },
      0x1010, { { 57, 60, 64 }, { 55, 59, 62 } }, { 0, 0, 0, 45, 0, 0, 0, 52, 0, 0, 0, 43, 0, 0, 0, 50 },
      0x4444, { { 72, 76, 81 }, { 71, 74, 79 } }, 92, // keys: the offbeat eighths around the organ's 2 and 4
      0x2020, { { 64, 69, 72 }, { 62, 67, 71 } }, { 0, 57, 0, 0, 0, 0, 0, 0, 0, 55, 0, 0, 0, 0, 0, 0 } },
      // guitar: the "ka" a sixteenth after the organ's 2 and 4; the line in the free slot after the dropped one and beat 3
    // steppers: four to the floor, snare on 2 and 4, offbeat hats, a driving low-passed saw in eighths; the shaker
    // on every sixteenth but the offbeat hats'
    // organ: the skank on every offbeat eighth, the bubble in double time on the sixteenths between
    { { 0x1111, 0x1010, 0x4444, 0xBBBB, 0x0000, 0 }, SC_WAVE_SAW, { B(33), R, B(33), R, B(36), R, B(36), R, B(31), R, B(31), R, B(28), R, S(31), R },
      0x4444, { { 57, 60, 64 }, { 55, 59, 62 } }, { 0, 45, 0, 45, 0, 52, 0, 52, 0, 43, 0, 43, 0, 50, 0, 50 },
      0x1010, { { 72, 76, 81 }, { 71, 74, 79 } }, 83, // keys: the backbeats 2 and 4, under the organ's offbeats;
      // 83 = 104 - 2 dB: on the guitar's chop steps, so the chop is not masked (2026-12-19 capture)
      0x2020, { { 64, 69, 72 }, { 62, 67, 71 } }, { 0, 0, 0, 57, 0, 0, 0, 0, 0, 0, 0, 55, 0, 0, 0, 0 } },
      // guitar: the "ka" a sixteenth after the keys' 2 and 4, off the kick / snare / keys stack and the organ's
      // offbeats (its shared top note no longer doubles the keys'); the line an octave over the bubble
};
#undef B
#undef S
#undef T
#undef R

void sc_groove_init(sc_groove *g, const uint32_t *pitch_tab, uint32_t rate)
{
    sc_bass_init(&g->bass, pitch_tab); sc_drums_init(&g->drums, rate); sc_skank_init(&g->organ, pitch_tab);
    sc_siren_init(&g->siren, pitch_tab, rate); sc_guitar_init(&g->guitar, pitch_tab);
    sc_ramp_set(&g->level, SC_GROOVE_LEVEL_Q15); sc_ramp_set(&g->fader, 0);
    g->t0 = g->next = 0; g->pat = SC_GROOVE_ONE_DROP; g->mode = SC_GROOVE_AUTO; g->playing = 0;
    g->rec = 0; g->rec_req = 0; g->rec_bars = g->rec_req_bars = 0;
    g->starts = g->steps = g->fills = 0;
}

void sc_groove_start(sc_groove *g, uint32_t tick)
{
    g->t0 = tick; g->next = 0; g->playing = 1; g->starts++;
    sc_ramp_to(&g->fader, SC_Q15_ONE, SC_RAMP_LEN);
}

void sc_groove_stop(sc_groove *g)
{
    if (!g->playing) return;
    g->playing = 0; sc_bass_off(&g->bass); sc_drums_choke(&g->drums); sc_skank_release(&g->organ); sc_siren_stop(&g->siren); sc_guitar_release(&g->guitar);   // all out in ~12 ms
    sc_ramp_to(&g->fader, 0, SC_GROOVE_FADE);
}

void sc_groove_silence(sc_groove *g)
{
    g->playing = 0; sc_bass_silence(&g->bass); sc_drums_silence(&g->drums); sc_skank_silence(&g->organ); sc_siren_silence(&g->siren); sc_guitar_silence(&g->guitar);
    sc_ramp_set(&g->fader, 0);
}

void sc_groove_set_pat(sc_groove *g, uint8_t pat)
{
    g->pat = pat < SC_GROOVE_PATS || (pat == SC_GROOVE_REC && g->rec) ? pat : (uint8_t)(SC_GROOVE_PATS - 1);
}

int sc_groove_rec(sc_groove *g, const sc_groove_pat *bars, uint8_t n)
{
    if (g->rec_req || !bars || !n) return 0;
    g->rec_req_bars = n;
    __asm__ volatile("" ::: "memory");        // the slot and its count before the request (the audio thread's IRQ, one core)
    g->rec_req = bars;
    return 1;
}

static void take_rec(sc_groove *g)         // audio thread: at a bar line, or the groove still
{
    const sc_groove_pat *p = g->rec_req;
    if (!p) return;
    g->rec_bars = g->rec_req_bars, g->rec = p, g->pat = SC_GROOVE_REC;
    __asm__ volatile("" ::: "memory");
    g->rec_req = 0;
}
void sc_groove_set_level(sc_groove *g, int16_t q15) { sc_ramp_to(&g->level, q15 < 0 ? 0 : q15, SC_RAMP_LEN); }

int sc_groove_quiet(const sc_groove *g) { return !g->playing && sc_bass_quiet(&g->bass) && sc_drums_quiet(&g->drums) && sc_skank_quiet(&g->organ) && sc_siren_quiet(&g->siren)
                                            && sc_guitar_quiet(&g->guitar); }

static void step(sc_groove *g, uint32_t abs)   // abs: steps since the round's step 0
{
    uint32_t s = abs % SC_GROOVE_STEPS;
    if (s == 0u) take_rec(g);
    const sc_groove_pat *p = g->pat == SC_GROOVE_REC && g->rec ? &g->rec[abs / SC_GROOVE_STEPS % g->rec_bars]
                                                                    : &pats[g->pat < SC_GROOVE_PATS ? g->pat : 0u];
    uint32_t fill = abs / SC_GROOVE_STEPS % SC_GROOVE_FILL_BARS == SC_GROOVE_FILL_BARS - 1u
                                              && s >= SC_GROOVE_FILL_STEP;
    for (uint8_t l = 0; l < SC_DRUM_LANES; l++)
        if (p->lane[l] >> s & 1u) sc_drums_hit(&g->drums, l, (l == SC_DRUM_HAT || l == SC_DRUM_SHAKER) && (s & 3u) ? 88 : 112);   // accents
    if (fill) {                                  // the phrase's last bar: a falling timbale roll on its last beat
        sc_drums_fill(&g->drums, (uint8_t)(s - SC_GROOVE_FILL_STEP), (uint8_t)(s == SC_GROOVE_FILL_STEP ? 118 : 96 + 6 * (s - SC_GROOVE_FILL_STEP)));
        if (s == SC_GROOVE_FILL_STEP) g->fills++;
    }
    uint32_t bar = abs / SC_GROOVE_STEPS;        // the siren: the last bar of every SC_GROOVE_SIREN_PHRASES-th phrase
    if (s == 0) sc_siren_release(&g->siren);
    else if (s == SC_GROOVE_SIREN_STEP && bar % (SC_GROOVE_FILL_BARS * SC_GROOVE_SIREN_PHRASES) == SC_GROOVE_FILL_BARS * SC_GROOVE_SIREN_PHRASES - 1u)
        sc_siren_fire(&g->siren, 112);
    uint8_t b = p->bass[s];
    if (b == SC_GB_REST) sc_bass_off(&g->bass);
    else if (b != SC_GB_TIE) { sc_bass_wave(&g->bass, p->wave); sc_bass_note(&g->bass, b & 0x7Fu, 100, b & SC_GB_SLIDE); }
    if (p->skank >> s & 1u) sc_skank_chord(&g->organ, p->chord[s >= SC_GROOVE_STEPS / 2u], (s & 3u) == 2u ? 96 : 110);
    if (p->bubble[s]) sc_skank_bubble(&g->organ, p->bubble[s], 100);
    if (p->keys >> s & 1u) sc_skank_keys(&g->organ, p->keys_chord[s >= SC_GROOVE_STEPS / 2u], p->keys_vel);
    if (p->gtr >> s & 1u) sc_guitar_chop(&g->guitar, p->gtr_chord[s >= SC_GROOVE_STEPS / 2u], 100);
    if (p->line[s]) sc_guitar_line(&g->guitar, p->line[s], 92);
    g->steps++;
}

void sc_groove_tick(sc_groove *g, uint32_t tick)
{
    if (!g->playing) { take_rec(g); return; }
    uint32_t due = (tick - g->t0) / SC_GROOVE_STEP_TICKS;   // steps whose tick has come
    if (due >= g->next + SC_GROOVE_STEPS) g->next = due;    // fell behind a bar or more: resync, no burst
    while (g->next <= due) step(g, g->next++);
}

void sc_groove_mix(sc_groove *g, int16_t *dry, uint32_t n, uint32_t *clips)
{
    if (sc_bass_quiet(&g->bass) && sc_drums_quiet(&g->drums) && sc_skank_quiet(&g->organ) && sc_siren_quiet(&g->siren)
        && sc_guitar_quiet(&g->guitar)) return;   // nothing sounds
    for (uint32_t i = 0; i < n; i++) g->acc[i] = 0;
    SC_FAR(sc_bass_render)(&g->bass, g->acc, n);     // the layers run from RAM (hot.h)
    SC_FAR(sc_drums_render)(&g->drums, g->acc, n);
    SC_FAR(sc_skank_render)(&g->organ, g->acc, n);
    SC_FAR(sc_siren_render)(&g->siren, g->acc, n);
    sc_guitar_render(&g->guitar, g->acc, n);
    for (uint32_t i = 0; i < n; i++) {
        int16_t gain = sc_mul_q15(sc_ramp_next(&g->level), sc_ramp_next(&g->fader));
        int32_t x = sc_clamp32(g->acc[i], -65535, 65535);   // bass -9, kick -6, snare -12, hat -20, shaker -26, block -18, timbale -14, organ -3, keys -13, siren -17, guitar -17 / -23 dBFS: < 2x
        sc_add_sat(&dry[i], (x * gain + (1 << 14)) >> 15, clips);   // 65535 * 32767 < 2^31
    }
    if (!g->playing && !sc_ramp_gain(&g->fader) && sc_ramp_done(&g->fader)) { sc_bass_silence(&g->bass); sc_drums_silence(&g->drums); sc_skank_silence(&g->organ); sc_siren_silence(&g->siren);
                                                                               sc_guitar_silence(&g->guitar); }
}
