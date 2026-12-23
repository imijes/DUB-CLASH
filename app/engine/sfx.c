// SPDX-License-Identifier: MPL-2.0
#include "sfx.h"
#include "hot.h"
#include "synth.h"   // SC_WAVE_*: the synth's waves

// BUSY: the three-tone "number unobtainable" triad (950 / 1400 / 1800 Hz sines, 333 ms each, no gaps); levels match
// the reference recording's (the low tone ~2.5 dB under the others).
const sc_sfx_preset sc_sfx_presets[SC_SFX_COUNT] = {
    [SC_SFX_BUSY] = { 3, { { 950, 333, SC_WAVE_SINE, 217 }, { 1400, 333, SC_WAVE_SINE, 245 }, { 1800, 334, SC_WAVE_SINE, 255 } } },
};

void sc_sfx_init(sc_sfx *s, uint32_t rate)
{
    *s = (sc_sfx){ .rate = rate, .per_hz = rate ? 0xFFFFFFFFu / rate : 0 };
    sc_ramp_set(&s->env, 0); sc_ramp_set(&s->level, SC_Q15_ONE);
}

SC_HOT static void start_step(sc_sfx *s)   // the step s->step begins: its increment, length and level, worked out once
{
    const sc_sfx_step *t = &s->p->s[s->step];
    s->left = (uint32_t)t->ms * (s->rate / 1000u) + (uint32_t)t->ms * (s->rate % 1000u) / 1000u;
    if (!s->left) s->left = 1;
    if (t->hz) { s->inc = s->per_hz * t->hz; s->wave = t->wave; }   // the phase carries on: no jump
    sc_ramp_to(&s->env, t->hz ? (int16_t)((int32_t)t->lvl * SC_SFX_PEAK / 255) : 0, SC_RAMP_LEN);
}

void sc_sfx_fire(sc_sfx *s, uint8_t id)
{
    if (!id || id >= SC_SFX_COUNT || !sc_sfx_presets[id].n || !s->rate) return;
    s->p = &sc_sfx_presets[id]; s->step = 0; s->stopping = 0; s->hits++;
    SC_FAR(start_step)(s);   // cold XIP to RAM code
}
void sc_sfx_stop(sc_sfx *s) { if (s->p) { sc_ramp_to(&s->env, 0, 4u * SC_RAMP_LEN); s->stopping = 1; } }
void sc_sfx_silence(sc_sfx *s) { sc_ramp_set(&s->env, 0); s->p = 0; s->stopping = 0; }
void sc_sfx_set_level(sc_sfx *s, int16_t q15) { sc_ramp_to(&s->level, q15 < 0 ? 0 : q15, SC_RAMP_LEN); }
int  sc_sfx_quiet(const sc_sfx *s) { return !s->p; }

SC_HOT static int32_t wave_at(uint8_t w, uint32_t p, uint32_t inc)
{
    return w == SC_WAVE_SAW ? sc_osc_saw_blep(p, inc) : w == SC_WAVE_TRI ? sc_osc_tri(p) : sc_osc_sine(p);
}

SC_HOT void sc_sfx_render(sc_sfx *s, int32_t *acc, uint32_t n)
{
    if (!s->p) return;
    for (uint32_t i = 0; i < n; i++) {
        int32_t y = (wave_at(s->wave, s->phase, s->inc) * sc_ramp_next(&s->env)) >> 15;   // |y| <= SC_SFX_PEAK
        s->phase += s->inc;
        acc[i] += (y * sc_ramp_next(&s->level)) >> 15;
        if (s->stopping) { if (sc_ramp_done(&s->env)) { s->p = 0; break; } continue; }
        if (--s->left) continue;
        if (++s->step < s->p->n) start_step(s);
        else { sc_ramp_to(&s->env, 0, SC_RAMP_LEN); s->stopping = 1; }   // the last step lands: out in SC_RAMP_LEN
    }
}
