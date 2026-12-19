// SPDX-License-Identifier: MPL-2.0
#include "guitar.h"

void sc_guitar_init(sc_guitar *g, const uint32_t *tab)
{
    *g = (sc_guitar){ .tab = tab, .rng = 0x5C0FFEEu };
    for (uint32_t t = 0; t < SC_GUITAR_TONES; t++) sc_chop_silence(&g->tone[t]);
    sc_ramp_set(&g->level, SC_Q15_ONE);
}

static int pick(sc_guitar *g, sc_chop_tone *t, uint8_t note, uint8_t vel, int16_t peak, uint16_t decay)
{
    if (!note || note > 127u || !vel || vel > 127u) return 0;
    sc_chop_strike(t, sc_pitch_inc(g->tab, note), vel, peak, SC_GUITAR_ATTACK, decay);
    return 1;
}

void sc_guitar_chop(sc_guitar *g, const uint8_t *notes, uint8_t vel)
{
    int any = 0;
    for (uint32_t i = 0; i < SC_GUITAR_NOTES; i++) any |= pick(g, &g->tone[i], notes[i], vel, SC_GUITAR_PEAK, SC_GUITAR_DECAY);
    if (!any) return;
    sc_chop_strike(&g->tone[SC_GUITAR_SCRATCH], 0, vel, SC_GUITAR_SCR_PEAK, SC_GUITAR_ATTACK, SC_GUITAR_SCR_DECAY);
    g->hits[SC_GTR_CHOP]++;
}

void sc_guitar_line(sc_guitar *g, uint8_t note, uint8_t vel)
{
    if (pick(g, &g->tone[SC_GUITAR_LINE], note, vel, SC_LINE_PEAK, SC_LINE_DECAY)) g->hits[SC_GTR_LINE]++;
}

void sc_guitar_set_level(sc_guitar *g, int16_t q15) { sc_ramp_to(&g->level, q15 < 0 ? 0 : q15, SC_RAMP_LEN); }
void sc_guitar_release(sc_guitar *g) { for (uint32_t t = 0; t < SC_GUITAR_TONES; t++) sc_chop_release(&g->tone[t], 4u * SC_RAMP_LEN); }

void sc_guitar_silence(sc_guitar *g)
{
    for (uint32_t t = 0; t < SC_GUITAR_TONES; t++) sc_chop_silence(&g->tone[t]);
    g->hp = g->lp = (sc_lp1){0};
}

int sc_guitar_quiet(const sc_guitar *g)
{
    for (uint32_t t = 0; t < SC_GUITAR_TONES; t++) if (g->tone[t].stage != SC_TONE_IDLE) return 0;
    return !g->hp.y && !g->lp.y;                                    // filters settled (exactly 0: no dead band)
}

static int32_t saw_next(sc_chop_tone *t)        // |saw_blep| < 2^16 x env (<= 2000): fits 32 bits
{
    if (t->stage == SC_TONE_IDLE) return 0;
    int32_t y = (sc_osc_saw_blep(t->phase, t->inc) * sc_chop_env(t)) >> 15;
    t->phase += t->inc;
    return y;
}

void sc_guitar_render(sc_guitar *g, int32_t *acc, uint32_t n)
{
    if (sc_guitar_quiet(g)) return;
    sc_chop_tone *scr = &g->tone[SC_GUITAR_SCRATCH];
    for (uint32_t i = 0; i < n; i++) {
        int32_t c = saw_next(&g->tone[SC_GUITAR_LINE]);   // <= 3 x 2000 x 1.1 + 1000 + 1980: inside the 2^16 range
        for (uint32_t t = 0; t < SC_GUITAR_NOTES; t++) c += saw_next(&g->tone[t]);
        if (scr->stage != SC_TONE_IDLE) { g->rng = g->rng * 1664525u + 1013904223u; c += ((int32_t)(int16_t)(g->rng >> 16) * sc_chop_env(scr)) >> 15; }
        int32_t s = sc_lp1_step(&g->lp, c - sc_lp1_step(&g->hp, c, SC_GUITAR_HP), SC_GUITAR_LP);   // high-pass, then low-pass
        acc[i] += (s * sc_ramp_next(&g->level)) >> 15;   // |s| < 2^14
    }
}
