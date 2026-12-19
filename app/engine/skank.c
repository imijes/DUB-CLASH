// SPDX-License-Identifier: MPL-2.0
#include "skank.h"

void sc_skank_init(sc_skank *k, const uint32_t *tab)
{
    *k = (sc_skank){ .tab = tab };
    k->cut[SC_SKANK_LANE] = SC_SKANK_LP; k->cut[SC_BUBBLE_LANE] = SC_BUBBLE_LP;
    for (uint32_t t = 0; t < SC_SKANK_TONES; t++) sc_ramp_set(&k->tone[t].env, 0);
    sc_ramp_set(&k->level, SC_Q15_ONE);
}

static void strike(sc_skank *k, sc_organ_tone *t, uint8_t note, uint8_t vel, int16_t peak, uint16_t decay)
{
    if (!note || note > 127u || !vel) return;
    t->inc = sc_pitch_inc(k->tab, note);             // phase kept: a re-strike at a new pitch cannot click
    t->peak = (int16_t)(((int32_t)vel * peak) / 127); t->decay = decay;
    sc_ramp_to(&t->env, t->peak, SC_SKANK_ATTACK);   // from the level now
    t->stage = SC_TONE_ATK;
}

void sc_skank_chord(sc_skank *k, const uint8_t *notes, uint8_t vel)
{
    for (uint32_t i = 0; i < SC_SKANK_NOTES; i++) strike(k, &k->tone[i], notes[i], vel, SC_SKANK_PEAK, SC_SKANK_DECAY);
    if (vel) k->hits[SC_SKANK_LANE]++;
}

void sc_skank_bubble(sc_skank *k, uint8_t note, uint8_t vel)
{
    strike(k, &k->tone[SC_SKANK_NOTES], note, vel, SC_BUBBLE_PEAK, SC_BUBBLE_DECAY);
    if (note && note <= 127u && vel) k->hits[SC_BUBBLE_LANE]++;
}

void sc_skank_set_level(sc_skank *k, int16_t q15) { sc_ramp_to(&k->level, q15 < 0 ? 0 : q15, SC_RAMP_LEN); }

void sc_skank_release(sc_skank *k)
{
    for (uint32_t t = 0; t < SC_SKANK_TONES; t++)
        if (k->tone[t].stage != SC_TONE_IDLE) { sc_ramp_to(&k->tone[t].env, 0, 4u * SC_RAMP_LEN); k->tone[t].stage = SC_TONE_DEC; }
}

void sc_skank_silence(sc_skank *k)
{
    for (uint32_t t = 0; t < SC_SKANK_TONES; t++) { sc_ramp_set(&k->tone[t].env, 0); k->tone[t].stage = SC_TONE_IDLE; }
    k->f[0] = k->f[1] = (sc_lp1){0};
}

int sc_skank_quiet(const sc_skank *k)
{
    for (uint32_t t = 0; t < SC_SKANK_TONES; t++) if (k->tone[t].stage != SC_TONE_IDLE) return 0;
    return !k->f[0].y && !k->f[1].y;             // and the low-passes settled (exactly 0: no dead band)
}

static int32_t tone_next(sc_organ_tone *t)   // 8' + 4'/2, |x| <= 49152; x env(<= 5200) fits 32 bits
{
    if (t->stage == SC_TONE_IDLE) return 0;
    int32_t x = sc_osc_sine(t->phase) + (sc_osc_sine(t->phase << 1) >> 1);
    int32_t y = (x * sc_ramp_next(&t->env)) >> 15;
    t->phase += t->inc;
    if (sc_ramp_done(&t->env)) {
        if (t->stage == SC_TONE_ATK) { sc_ramp_to(&t->env, 0, t->decay); t->stage = SC_TONE_DEC; }
        else t->stage = SC_TONE_IDLE;            // decayed to 0
    }
    return y;
}

void sc_skank_render(sc_skank *k, int32_t *acc, uint32_t n)
{
    if (sc_skank_quiet(k)) return;               // nothing sounds, filters settled: no math
    for (uint32_t i = 0; i < n; i++) {
        int32_t c = 0;                           // chord <= 3 x 3900: inside the low-pass's 2^16 range
        for (uint32_t t = 0; t < SC_SKANK_NOTES; t++) c += tone_next(&k->tone[t]);
        int32_t s = sc_lp1_step(&k->f[SC_SKANK_LANE], c, k->cut[SC_SKANK_LANE])
                  + sc_lp1_step(&k->f[SC_BUBBLE_LANE], tone_next(&k->tone[SC_SKANK_NOTES]), k->cut[SC_BUBBLE_LANE]);
        acc[i] += (s * sc_ramp_next(&k->level)) >> 15;   // |s| < 2^15
    }
}
