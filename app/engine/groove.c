// SPDX-License-Identifier: MPL-2.0
#include "groove.h"

#define B(n) ((uint8_t)(n))
#define S(n) ((uint8_t)(SC_GB_SLIDE | (n)))
#define T SC_GB_TIE
#define R SC_GB_REST
// Bit i of a lane is step i (0 = beat 1). A minor: A1 33, C2 36, G1 31, E1 28. Organ: Am (A3 C4 E4) then G (G3 B3
// D4); the bubble an octave over the bass, A2 45 / E3 52, G2 43 / D3 50.
static const sc_groove_pat pats[SC_GROOVE_PATS] = {
    // one drop: kick and rim together on beat 3 only, hats on the eighths, a round sine bass that skips the one
    // organ: the skank on 2 and 4, the bubble pushing the "a" of each beat
    { { 0x0100, 0x0100, 0x5555 }, SC_WAVE_SINE, { R, R, B(33), T, T, R, B(36), T, R, R, B(31), T, B(28), T, S(31), S(33) },
      0x1010, { { 57, 60, 64 }, { 55, 59, 62 } }, { 0, 0, 0, 45, 0, 0, 0, 52, 0, 0, 0, 43, 0, 0, 0, 50 } },
    // steppers: four to the floor, snare on 2 and 4, offbeat hats, a driving low-passed saw in eighths
    // organ: the skank on every offbeat eighth, the bubble in double time on the sixteenths between
    { { 0x1111, 0x1010, 0x4444 }, SC_WAVE_SAW, { B(33), R, B(33), R, B(36), R, B(36), R, B(31), R, B(31), R, B(28), R, S(31), R },
      0x4444, { { 57, 60, 64 }, { 55, 59, 62 } }, { 0, 45, 0, 45, 0, 52, 0, 52, 0, 43, 0, 43, 0, 50, 0, 50 } },
};
#undef B
#undef S
#undef T
#undef R

void sc_groove_init(sc_groove *g, const uint32_t *pitch_tab, uint32_t rate)
{
    sc_bass_init(&g->bass, pitch_tab); sc_drums_init(&g->drums, rate); sc_skank_init(&g->organ, pitch_tab);
    sc_ramp_set(&g->level, SC_GROOVE_LEVEL_Q15); sc_ramp_set(&g->fader, 0);
    g->t0 = g->next = 0; g->pat = SC_GROOVE_ONE_DROP; g->mode = SC_GROOVE_AUTO; g->playing = 0;
    g->starts = g->steps = 0;
}

void sc_groove_start(sc_groove *g, uint32_t tick)
{
    g->t0 = tick; g->next = 0; g->playing = 1; g->starts++;
    sc_ramp_to(&g->fader, SC_Q15_ONE, SC_RAMP_LEN);
}

void sc_groove_stop(sc_groove *g)
{
    if (!g->playing) return;
    g->playing = 0; sc_bass_off(&g->bass);
    sc_ramp_to(&g->fader, 0, SC_GROOVE_FADE);
}

void sc_groove_silence(sc_groove *g)
{
    g->playing = 0; sc_bass_silence(&g->bass); sc_drums_silence(&g->drums); sc_skank_silence(&g->organ); sc_ramp_set(&g->fader, 0);
}

void sc_groove_set_pat(sc_groove *g, uint8_t pat) { g->pat = pat < SC_GROOVE_PATS ? pat : (uint8_t)(SC_GROOVE_PATS - 1); }
void sc_groove_set_level(sc_groove *g, int16_t q15) { sc_ramp_to(&g->level, q15 < 0 ? 0 : q15, SC_RAMP_LEN); }

int sc_groove_quiet(const sc_groove *g) { return !g->playing && sc_bass_quiet(&g->bass) && sc_drums_quiet(&g->drums) && sc_skank_quiet(&g->organ); }

static void step(sc_groove *g, uint32_t s)
{
    const sc_groove_pat *p = &pats[g->pat];
    for (uint8_t l = 0; l < SC_DRUM_LANES; l++)
        if (p->lane[l] >> s & 1u) sc_drums_hit(&g->drums, l, l == SC_DRUM_HAT && (s & 3u) ? 88 : 112);   // accents
    uint8_t b = p->bass[s];
    if (b == SC_GB_REST) sc_bass_off(&g->bass);
    else if (b != SC_GB_TIE) { sc_bass_wave(&g->bass, p->wave); sc_bass_note(&g->bass, b & 0x7Fu, 100, b & SC_GB_SLIDE); }
    if (p->skank >> s & 1u) sc_skank_chord(&g->organ, p->chord[s >= SC_GROOVE_STEPS / 2u], (s & 3u) == 2u ? 96 : 110);
    if (p->bubble[s]) sc_skank_bubble(&g->organ, p->bubble[s], 100);
    g->steps++;
}

void sc_groove_tick(sc_groove *g, uint32_t tick)
{
    if (!g->playing) return;
    uint32_t due = (tick - g->t0) / SC_GROOVE_STEP_TICKS;   // steps whose tick has come
    if (due >= g->next + SC_GROOVE_STEPS) g->next = due;    // fell behind a bar or more: resync, no burst
    while (g->next <= due) step(g, g->next++ % SC_GROOVE_STEPS);
}

void sc_groove_mix(sc_groove *g, int16_t *dry, uint32_t n, uint32_t *clips)
{
    if (sc_bass_quiet(&g->bass) && sc_drums_quiet(&g->drums) && sc_skank_quiet(&g->organ)) return;   // nothing sounds
    for (uint32_t i = 0; i < n; i++) g->acc[i] = 0;
    sc_bass_render(&g->bass, g->acc, n);
    sc_drums_render(&g->drums, g->acc, n);
    sc_skank_render(&g->organ, g->acc, n);
    for (uint32_t i = 0; i < n; i++) {
        int16_t gain = sc_mul_q15(sc_ramp_next(&g->level), sc_ramp_next(&g->fader));
        int32_t x = sc_clamp32(g->acc[i], -65535, 65535);   // bass -9 + kick -6 + snare -12 + hat -20 + organ -13 dBFS: < 1.5x
        sc_add_sat(&dry[i], (x * gain + (1 << 14)) >> 15, clips);   // 65535 * 32767 < 2^31
    }
    if (!g->playing && !sc_ramp_gain(&g->fader) && sc_ramp_done(&g->fader)) { sc_bass_silence(&g->bass); sc_drums_silence(&g->drums); sc_skank_silence(&g->organ); }
}
