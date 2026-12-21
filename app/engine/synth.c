// SPDX-License-Identifier: MPL-2.0
#include "synth.h"
#include "hot.h"

// MIDI notes 120..131 in mHz; lower octaves shift the phase increment right.
static const uint32_t top_mhz[12] = { 8372018, 8869844, 9397273, 9956063, 10548082, 11175303,
                                      11839822, 12543854, 13289750, 14080000, 14917240, 15804266 };

// (uint32_t)((num << 32) / den), exact, in 32-bit restoring division: no __udivdi3 (the own Bluetooth stack's
// builds link no JieLi library to supply it). The quotient's high word num / den falls off, as the cast drops it.
static uint32_t div_shl32(uint32_t num, uint32_t den)
{
    uint32_t r = num % den, q = 0;
    for (uint32_t b = 0; b < 32; b++) {
        uint32_t carry = r >> 31;
        r <<= 1;
        q <<= 1;
        if (carry || r >= den) { r -= den; q |= 1u; }
    }
    return q;
}

void sc_pitch_tab(uint32_t tab[12], uint32_t rate)
{
    for (uint32_t i = 0; i < 12; i++) tab[i] = div_shl32(top_mhz[i], rate * 1000u);
}

void sc_synth_init(sc_synth *s, uint32_t rate)
{
    sc_pitch_tab(s->inc_tab, rate);
    for (uint32_t i = 0; i < SC_VOICES; i++) { s->v[i] = (sc_voice){0}; sc_ramp_set(&s->v[i].amp, 0); }
    s->age = s->steals = 0;
    s->wave = s->from = s->want = SC_WAVE_SAW; s->xfading = 0;   // app.c sends its WAVE at boot
    sc_ramp_set(&s->xf, 0);
}

SC_HOT static void xf_begin(sc_synth *s)
{
    if (s->want == s->wave) return;
    s->from = s->wave; s->wave = s->want; s->xfading = 1;
    sc_ramp_set(&s->xf, 0); sc_ramp_to(&s->xf, SC_Q15_ONE, SC_RAMP_LEN);
}

uint8_t sc_synth_set_wave(sc_synth *s, uint8_t wave)
{
    s->want = wave < SC_WAVE_COUNT ? wave : (uint8_t)(SC_WAVE_COUNT - 1);
    if (!s->xfading) SC_FAR(xf_begin)(s);             // else: taken up when the running crossfade lands
    return s->want;
}

// One sample of wave w at phase p, already at voice headroom (|x| <= 32768 >> SC_VOICE_HEADROOM_SHIFT).
SC_AI int32_t osc(uint8_t w, uint32_t p)
{
    int32_t x = w == SC_WAVE_TRI ? sc_osc_tri(p) : w == SC_WAVE_SINE ? sc_osc_sine(p) : sc_osc_saw(p);
    return sc_clamp32(x, -32768, 32767) >> SC_VOICE_HEADROOM_SHIFT;
}

SC_HOT static void trigger(sc_synth *s, sc_voice *v, uint8_t note, uint8_t chan, uint8_t vel)
{
    v->note = note; v->chan = chan; v->active = 1; v->pending = 0; v->age = ++s->age;
    v->phase = 0; v->inc = sc_pitch_inc(s->inc_tab, note);
    sc_ramp_to(&v->amp, (int16_t)(vel << 8), SC_RAMP_LEN);   // attack from 0: no click
}

void sc_synth_event(sc_synth *s, const sc_event *e)
{
    if (e->type == SC_EV_NOTE_OFF || (e->type == SC_EV_NOTE_ON && !e->d2)) {
        for (uint32_t i = 0; i < SC_VOICES; i++) {
            sc_voice *v = &s->v[i];
            if (v->pending && v->p_note == e->d1 && v->p_chan == e->chan) v->pending = 0;
            else if (v->active && v->note == e->d1 && v->chan == e->chan) { v->active = 0; sc_ramp_to(&v->amp, 0, SC_RAMP_LEN); }
        }
        return;
    }
    if (e->type == SC_EV_WAVE) { sc_synth_set_wave(s, e->d1); return; }
    if (e->type != SC_EV_NOTE_ON || e->d1 > 127) return;
    sc_voice *pick = 0, *rel = 0, *old = 0;
    for (uint32_t i = 0; i < SC_VOICES; i++) {
        sc_voice *v = &s->v[i];
        if (v->pending) continue;
        if (!v->active && sc_ramp_done(&v->amp) && !sc_ramp_gain(&v->amp)) { pick = v; break; }
        if (!v->active && !rel) rel = v;
        if (v->active && (!old || v->age < old->age)) old = v;
    }
    if (pick) { SC_FAR(trigger)(s, pick, e->d1, e->chan, e->d2); return; }
    sc_voice *v = rel ? rel : old;
    if (!v) return;                                  // every voice already mid-steal: drop
    if (v->active) s->steals++;
    v->active = 0; v->pending = 1; v->p_note = e->d1; v->p_chan = e->chan; v->p_vel = e->d2;
    sc_ramp_to(&v->amp, 0, SC_RAMP_LEN);              // fade the old note out first
}

#define SC_SYNTH_CHUNK 32u   // the crossfade gain is shared by every voice: one stack row of it per chunk

SC_HOT static void render_chunk(sc_synth *s, int16_t *out, uint32_t n)
{
    int16_t g[SC_SYNTH_CHUNK];
    const int xf = s->xfading;
    for (uint32_t i = 0; i < n; i++) { out[i] = 0; if (xf) g[i] = sc_ramp_next(&s->xf); }
    for (uint32_t k = 0; k < SC_VOICES; k++) {
        sc_voice *v = &s->v[k];
        if (!v->pending && sc_ramp_done(&v->amp) && !v->amp.target && !v->amp.cur) {
            v->phase += v->inc * n;   // silent, no note waiting: it would add exactly 0 (sc_mul_q15(x, 0)); the phase runs on
            continue;
        }
        for (uint32_t i = 0; i < n; i++) {
            if (v->pending && sc_ramp_done(&v->amp)) trigger(s, v, v->p_note, v->p_chan, v->p_vel);
            int32_t x = osc(s->wave, v->phase);
            if (xf) { int32_t b = osc(s->from, v->phase); x = b + (((x - b) * g[i]) >> 15); }   // |x-b| <= 2^14
            out[i] = sc_sat16(out[i] + sc_mul_q15((int16_t)x, sc_ramp_next(&v->amp)));
            v->phase += v->inc;
        }
    }
    if (xf && sc_ramp_done(&s->xf)) { s->xfading = 0; xf_begin(s); }   // a change that waited starts now
}

SC_HOT void sc_synth_render(void *ctx, int16_t *out, uint32_t n)
{
    while (n) {
        uint32_t k = n < SC_SYNTH_CHUNK ? n : SC_SYNTH_CHUNK;
        render_chunk(ctx, out, k);
        out += k; n -= k;
    }
}

void sc_synth_release_all(sc_synth *s)
{
    for (uint32_t i = 0; i < SC_VOICES; i++) {
        sc_voice *v = &s->v[i];
        v->pending = 0;
        if (v->active) { v->active = 0; sc_ramp_to(&v->amp, 0, SC_RAMP_LEN); }
        else if (!sc_ramp_done(&v->amp)) sc_ramp_to(&v->amp, 0, SC_RAMP_LEN);   // a steal in flight
    }
}

void sc_synth_silence(sc_synth *s)
{
    for (uint32_t i = 0; i < SC_VOICES; i++) { s->v[i].active = s->v[i].pending = 0; sc_ramp_set(&s->v[i].amp, 0); }
    s->wave = s->from = s->want; s->xfading = 0; sc_ramp_set(&s->xf, 0);   // nothing sounds: take the wave now
}

int sc_synth_quiet(const sc_synth *s)
{
    for (uint32_t i = 0; i < SC_VOICES; i++)
        if (s->v[i].active || s->v[i].pending || sc_ramp_gain(&s->v[i].amp)) return 0;
    return 1;
}
