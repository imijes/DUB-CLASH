// SPDX-License-Identifier: MPL-2.0
#include "siren.h"
#include "hot.h"

void sc_siren_init(sc_siren *s, const uint32_t *tab, uint32_t rate)
{
    *s = (sc_siren){ .tab = tab, .lfo_inc = rate ? 0xFFFFFFFFu / rate * SC_SIREN_LFO_HZ : 0 };
    sc_ramp_set(&s->env, 0); sc_ramp_set(&s->level, SC_Q15_ONE);
}

void sc_siren_fire(sc_siren *s, uint8_t vel)
{
    if (!vel || vel > 127u) return;
    uint32_t hi = sc_pitch_inc(s->tab, SC_SIREN_NOTE);
    s->base = hi; s->glide = SC_SIREN_GLIDE; s->dstep = -(int32_t)((hi - (hi >> 1)) / SC_SIREN_GLIDE);   // an octave down
    s->left = SC_SIREN_MAX; s->lfo = 0;          // phase kept: no jump
    sc_ramp_to(&s->env, (int16_t)((int32_t)vel * SC_SIREN_PEAK / 127), SC_SIREN_ATTACK);
    s->stage = SC_SIREN_ON; s->hits++;
}

SC_HOT static void let_go(sc_siren *s, uint16_t len)
{
    if (s->stage == SC_SIREN_IDLE) return;
    sc_ramp_to(&s->env, 0, len); s->stage = SC_SIREN_REL;
}
void sc_siren_release(sc_siren *s) { if (s->stage == SC_SIREN_ON) SC_FAR(let_go)(s, SC_SIREN_RELEASE); }
void sc_siren_stop(sc_siren *s) { SC_FAR(let_go)(s, 4u * SC_RAMP_LEN); }
void sc_siren_silence(sc_siren *s) { sc_ramp_set(&s->env, 0); s->stage = SC_SIREN_IDLE; }
void sc_siren_set_level(sc_siren *s, int16_t q15) { sc_ramp_to(&s->level, q15 < 0 ? 0 : q15, SC_RAMP_LEN); }
int  sc_siren_quiet(const sc_siren *s) { return s->stage == SC_SIREN_IDLE; }

SC_HOT void sc_siren_render(sc_siren *s, int32_t *acc, uint32_t n)
{
    if (s->stage == SC_SIREN_IDLE) return;
    for (uint32_t i = 0; i < n; i++) {
        int32_t m = (sc_osc_tri(s->lfo) * SC_SIREN_DEPTH) >> 15;           // |m| <= SC_SIREN_DEPTH
        s->lfo += s->lfo_inc;
        uint32_t inc = s->base + (uint32_t)((int32_t)(s->base >> 15) * m);  // base >> 15 < 2^12: < 2^25
        int32_t y = (sc_osc_sine(s->phase) * sc_ramp_next(&s->env)) >> 15;  // |y| <= SC_SIREN_PEAK
        s->phase += inc;
        if (s->glide) { s->base += (uint32_t)s->dstep; s->glide--; }
        acc[i] += (y * sc_ramp_next(&s->level)) >> 15;
        if (s->stage == SC_SIREN_ON && !--s->left) let_go(s, SC_SIREN_RELEASE);
        else if (s->stage == SC_SIREN_REL && sc_ramp_done(&s->env)) { s->stage = SC_SIREN_IDLE; break; }
    }
}
