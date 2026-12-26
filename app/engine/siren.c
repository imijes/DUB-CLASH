// SPDX-License-Identifier: MPL-2.0
#include "siren.h"
#include "hot.h"

#define Q23 (32767 << 8)                  // the envelopes' full scale
#define FAST_LEN 64                       // samples: a stepped manual move (B, C, D), ~1.5 ms
#define GATE_LEN 88                       // samples: the key's edges (C's beeps, a tone change), ~2 ms
static const uint8_t  NOTE[SC_SIREN_TUNES] = SC_SIREN_NOTES;
static const uint16_t HZ100[SC_SIREN_LFOS] = SC_SIREN_HZ100;
static const uint8_t  SYNC_T[SC_SIREN_LFOS] = SC_SIREN_SYNC_TICKS;
static const int16_t  DEPTH[SC_SIREN_MODES] = {32767, 32767, 0, 16384};    // the swing at full LFO: an octave, a fifth
static const int16_t  DOWN[SC_SIREN_MODES]  = {-16384, 0, 0, -21845};      // MANUAL's DOWN (A, D): an octave / a fifth under

void sc_siren_init(sc_siren *s, const uint32_t *tab, uint32_t rate)
{
    *s = (sc_siren){ .tab = tab, .tune = SC_SIREN_MID, .mode = SC_SIREN_SINE1, .next = SC_SIREN_SINE1, .rate = SC_SIREN_MEDIUM };
    if (!rate) rate = 44100u;
    for (uint32_t i = 0; i < SC_SIREN_LFOS; i++) s->lfo_inc[i] = 0xFFFFFFFFu / rate * HZ100[i] / 100u;
    s->inc = s->lfo_inc[SC_SIREN_MEDIUM];
    s->st_glide = Q23 / (int32_t)(rate * 35u / 100u);   // 0.35 s end to end
    s->st_back = Q23 / (int32_t)(rate * 6u / 10u);      // 0.6 s
    s->base = sc_pitch_inc(tab, NOTE[SC_SIREN_MID]);
    sc_ramp_set(&s->env, 0); sc_ramp_set(&s->level, SC_Q15_ONE);
}

void sc_siren_fire(sc_siren *s, uint8_t vel)
{
    if (!vel || vel > 127u) return;
    if (s->stage == SC_SIREN_IDLE) {             // from silence: the LFO from its start (a square's high half, a sine's
        s->mode = s->next;                       // bottom), the key from 0 (it opens with the attack)
        s->lfo = sc_siren_square_lfo(s->mode) ? 0u : 0xC0000000u;
        s->gate = 0;
        s->relock = 1;                           // (synced: onto the clock's grid)
    }                                            // (phase kept: no jump)
    sc_ramp_to(&s->env, (int16_t)((int32_t)vel * SC_SIREN_PEAK / 127), SC_SIREN_ATTACK);
    s->stage = SC_SIREN_ON; s->hits++;
}

SC_HOT static void let_go(sc_siren *s, uint16_t len)
{
    s->man = 0;
    if (s->stage == SC_SIREN_IDLE) return;
    sc_ramp_to(&s->env, 0, len); s->stage = SC_SIREN_REL;
}
void sc_siren_release(sc_siren *s) { if (s->stage == SC_SIREN_ON) SC_FAR(let_go)(s, SC_SIREN_RELEASE); else s->man = 0; }
void sc_siren_stop(sc_siren *s) { SC_FAR(let_go)(s, 4u * SC_RAMP_LEN); }
void sc_siren_silence(sc_siren *s) { sc_ramp_set(&s->env, 0); s->stage = SC_SIREN_IDLE; s->man = 0; s->mode = s->next; }
void sc_siren_set_level(sc_siren *s, int16_t q15) { sc_ramp_to(&s->level, q15 < 0 ? 0 : q15, SC_RAMP_LEN); }
void sc_siren_set_tune(sc_siren *s, uint32_t t) { if (t < SC_SIREN_TUNES) { s->tune = (uint8_t)t; s->base = sc_pitch_inc(s->tab, NOTE[t]); } }
void sc_siren_set_mode(sc_siren *s, uint32_t m)
{
    if (m >= SC_SIREN_MODES) return;
    s->next = (uint8_t)m;
    if (s->stage == SC_SIREN_IDLE) s->mode = (uint8_t)m;   // (sounding: taken through silence, in the render)
}
void sc_siren_set_rate(sc_siren *s, uint32_t r)
{
    if (r >= SC_SIREN_RATES || r == s->rate) return;
    s->rate = (uint8_t)r; s->mod = 0;
    if (!s->sync && r < SC_SIREN_LFOS) s->inc = s->lfo_inc[r];   // (synced: the tempo's step kept)
    s->relock = 1;
}
void sc_siren_set_sync(sc_siren *s, int on)
{
    if (!on == !s->sync) return;
    s->sync = (uint8_t)(on != 0);
    if (!on && s->rate < SC_SIREN_LFOS) s->inc = s->lfo_inc[s->rate];   // off: RATE's speed back (the phase kept)
    s->relock = 1;
}
void sc_siren_sync(sc_siren *s, const sc_clock *c)
{
    if (!s->sync || s->rate >= SC_SIREN_LFOS || !c->bpm_x100 || !c->rate) return;
    const uint32_t t = SYNC_T[s->rate], q = 0xFFFFFFFFu / t;      // a tick's phase
    const float per = (float)c->rate * 6000.0f;                  // a tick in the clock's remainder units (clock.c)
    s->inc = (uint32_t)((float)q * (float)(c->bpm_x100 * SC_PPQN) / per);
    if (s->stage == SC_SIREN_IDLE) return;
    uint32_t to = (c->tick % t) * q + (uint32_t)((float)c->acc / per * (float)q);
    if (!sc_siren_square_lfo(s->mode)) to += 0xC0000000u;         // a sine's bottom on the beat (as from silence)
    const int32_t err = (int32_t)(to - s->lfo);
    if (s->relock || err > 0x20000000 || err < -0x20000000) s->lfo = to;   // a fire, a new division, or lost: snapped
    else s->lfo += (uint32_t)(err / 8);                          // else pulled in, an eighth a block
    s->relock = 0;
}
void sc_siren_manual(sc_siren *s, uint32_t sw, int on)
{
    sw &= SC_SIREN_MAN_DOWN | SC_SIREN_MAN_UP;
    s->man = (uint8_t)(on ? s->man | sw : s->man & ~sw);
}
int  sc_siren_quiet(const sc_siren *s) { return s->stage == SC_SIREN_IDLE; }

SC_AI int32_t slew(int32_t x, int32_t to, int32_t st) { return x < to ? (to - x < st ? to : x + st) : (x - to < st ? to : x - st); }

SC_HOT void sc_siren_render(sc_siren *s, int32_t *acc, uint32_t n)
{
    if (s->stage == SC_SIREN_IDLE) return;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t mode = s->mode;
        int32_t u;                               // Q15: the modulation now (the LFO's, or the manual envelope's)
        if (s->rate != SC_SIREN_MANUAL) {
            u = sc_siren_square_lfo(mode) ? (s->lfo < 0x80000000u ? 32767 : 0) : (sc_osc_sine(s->lfo) + 32767) >> 1;
            s->lfo += s->inc;
        } else {
            int32_t to = 0, st = s->st_back;
            if (s->man & SC_SIREN_MAN_UP) to = Q23, st = s->st_glide;
            else if ((s->man & SC_SIREN_MAN_DOWN) && sc_siren_both_switches(mode)) to = DOWN[mode] * 256, st = s->st_glide;
            if (mode != SC_SIREN_SINE1) st = Q23 / FAST_LEN;   // B, C, D: stepped
            s->mod = slew(s->mod, to, st);
            u = s->mod >> 8;
        }
        const int32_t key = s->next != mode ? 0 : mode == SC_SIREN_TEST ? (u > 16384 ? Q23 : 0) : Q23;
        s->gate = slew(s->gate, key, Q23 / GATE_LEN);
        if (!s->gate && s->next != mode) s->mode = s->next;   // the tone changed in the silence
        const uint32_t inc = s->base + (uint32_t)((int32_t)(s->base >> 15) * ((DEPTH[mode] * u) >> 15));   // < 2^28
        int32_t y;
        if (mode == SC_SIREN_SINE1) {            // the sine and its sub-octave: round and fat
            y = (sc_osc_sine(s->phase) * 22937 + sc_osc_sine(s->sub) * 9830) >> 15;
            s->sub += inc >> 1;
        } else if (mode == SC_SIREN_SINE2) {     // driven x 2.5 into a cubic soft clip: thinner, with bite
            int32_t x = sc_osc_sine(s->phase) * 5 / 2;
            x = x > 32767 ? 32767 : x < -32767 ? -32767 : x;
            y = (3 * x - ((((x * x) >> 15) * x) >> 15)) >> 1;
        } else if (mode == SC_SIREN_TEST) y = sc_osc_sine(s->phase);
        else y = sc_osc_tri(s->phase);
        s->phase += inc;
        y = (y * sc_ramp_next(&s->env)) >> 15;  // |y| <= SC_SIREN_PEAK
        y = (y * (s->gate >> 8)) >> 15;
        acc[i] += (y * sc_ramp_next(&s->level)) >> 15;
        if (s->stage == SC_SIREN_REL && sc_ramp_done(&s->env)) { s->stage = SC_SIREN_IDLE; s->mode = s->next; break; }
    }
}
