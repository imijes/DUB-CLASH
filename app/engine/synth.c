// SPDX-License-Identifier: MPL-2.0
#include "synth.h"

// MIDI notes 120..131 in mHz; lower octaves shift the phase increment right.
static const uint32_t top_mhz[12] = { 8372018, 8869844, 9397273, 9956063, 10548082, 11175303,
                                      11839822, 12543854, 13289750, 14080000, 14917240, 15804266 };

void sc_synth_init(sc_synth *s, uint32_t rate)
{
    for (uint32_t i = 0; i < 12; i++) s->inc_tab[i] = (uint32_t)(((uint64_t)top_mhz[i] << 32) / ((uint64_t)rate * 1000u));
    for (uint32_t i = 0; i < SC_VOICES; i++) { s->v[i] = (sc_voice){0}; sc_ramp_set(&s->v[i].amp, 0); }
    s->age = s->steals = 0;
    s->wave = s->from = s->want = SC_WAVE_SAW; s->xfading = 0;   // app.c sends its WAVE at boot
    sc_ramp_set(&s->xf, 0);
}

static void xf_begin(sc_synth *s)
{
    if (s->want == s->wave) return;
    s->from = s->wave; s->wave = s->want; s->xfading = 1;
    sc_ramp_set(&s->xf, 0); sc_ramp_to(&s->xf, SC_Q15_ONE, SC_RAMP_LEN);
}

uint8_t sc_synth_set_wave(sc_synth *s, uint8_t wave)
{
    s->want = wave < SC_WAVE_COUNT ? wave : (uint8_t)(SC_WAVE_COUNT - 1);
    if (!s->xfading) xf_begin(s);             // else: taken up when the running crossfade lands
    return s->want;
}

// One sample of wave w at phase p, already at voice headroom (|x| <= 32768 >> SC_VOICE_HEADROOM_SHIFT).
static inline int32_t osc(uint8_t w, uint32_t p)
{
    int32_t x = (int16_t)(p >> 16);                           // saw, -1..1 in Q15
    if (w == SC_WAVE_TRI) {
        int32_t a = x < 0 ? -x : x;                           // 0..32768
        x = 2 * a - 32768;                                    // -1..1, continuous
    } else if (w == SC_WAVE_SINE) {                           // sin(pi x) ~= 4x(1-|x|), then refined
        int32_t a = x < 0 ? -x : x;
        int32_t y = (x * (32768 - a)) >> 13;                  // |x(32768-a)| <= 2^28
        int32_t ay = y < 0 ? -y : y;
        x = y + ((((y * ay) >> 15) - y) * 7373 >> 15);        // + 0.225 (y|y| - y): < 0.1 % error
    }
    return sc_clamp32(x, -32768, 32767) >> SC_VOICE_HEADROOM_SHIFT;
}

static void trigger(sc_synth *s, sc_voice *v, uint8_t note, uint8_t chan, uint8_t vel)
{
    v->note = note; v->chan = chan; v->active = 1; v->pending = 0; v->age = ++s->age;
    v->phase = 0; v->inc = s->inc_tab[note % 12] >> (10 - note / 12);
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
    if (pick) { trigger(s, pick, e->d1, e->chan, e->d2); return; }
    sc_voice *v = rel ? rel : old;
    if (!v) return;                                  // every voice already mid-steal: drop
    if (v->active) s->steals++;
    v->active = 0; v->pending = 1; v->p_note = e->d1; v->p_chan = e->chan; v->p_vel = e->d2;
    sc_ramp_to(&v->amp, 0, SC_RAMP_LEN);              // fade the old note out first
}

#define SC_SYNTH_CHUNK 32u   // the crossfade gain is shared by every voice: one stack row of it per chunk

static void render_chunk(sc_synth *s, int16_t *out, uint32_t n)
{
    int16_t g[SC_SYNTH_CHUNK];
    const int xf = s->xfading;
    for (uint32_t i = 0; i < n; i++) { out[i] = 0; if (xf) g[i] = sc_ramp_next(&s->xf); }
    for (uint32_t k = 0; k < SC_VOICES; k++) {
        sc_voice *v = &s->v[k];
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

void sc_synth_render(void *ctx, int16_t *out, uint32_t n)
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
