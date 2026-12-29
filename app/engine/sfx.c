// SPDX-License-Identifier: MPL-2.0
#include "sfx.h"
#include "hot.h"
#include "osc.h"     // SC_WAVE_*: the shared oscillators

#define SAW SC_SFX_PULSE
#define SIN SC_WAVE_SINE
#define NZ SC_SFX_NOISE
#define F SC_SFX_FADE
// BUSY: the three-tone "number unobtainable" triad (950 / 1400 / 1800 Hz sines, 333 ms each, no gaps); levels match
// the reference recording's (the low tone ~2.5 dB under the others).
// AIRHORN: the sound system's air horn, modelled on a reference take (2026-12-23): "duuun du du duuuun", legato (no
// gaps), long 0.75 s, short 0.2, short 0.2, long 1.5 s, the end faded in 120 ms. Each blast starts high and drops,
// fast then slower, 415 -> ~304 Hz in ~230 ms (a short one only to ~330), then holds. Its spectrum (the take's
// harmonics 1-30, fitted within 3.6 dB on average): a narrow pulse at the pitch (6 %), a pulse an octave up (42 %,
// a hair sharp: a reed's beat) at half its level, through a resonant low-pass at 4.3 kHz (Q 1.3).
// SLAM: the DUBPLATE SLAM (SEL's NEXT trick): a 30 ms noise burst (the needle's crack), then a low thump falling
// 120 -> 50 Hz across 260 ms as it dies, with its octave (240 -> 100 Hz) mixed in for the FM-1's small speaker.
// STAMP: the title's version stamp (app.c st_*): a bass thud, a wet kick drum's: an 8 ms soft click (noise), then the
// body dropping fast 150 -> 55 Hz in 60 ms and on down to 38 Hz across 260 ms as it dies, through a dark, slightly
// resonant low-pass (1.1 kHz, Q 1.4: the wet), its octave mixed in under it for the FM-1's small speaker.
// RICOCHET: a pistol shot's ricochet, modelled on a reference take (2026-12-23): a 20 ms crack (noise), then the
// whistle: ~2 kHz for 40 ms, falling fast to 1.38 kHz, then slowly to 830 Hz across 1.7 s as it dies away (-30 dB),
// a sine with a little of its octave (the take's second harmonic). (The take's ~50 Hz thump is left out: the FM-1's
// speaker does not reach it.)
const sc_sfx_preset sc_sfx_presets[SC_SFX_COUNT] = {
    [SC_SFX_BUSY] = { 3, 0, 0, 0, 0, 0, 0, 0, { { 950, 0, 333, SIN, 217, 0, 0 }, { 1400, 0, 333, SIN, 245, 0, 0 }, { 1800, 0, 334, SIN, 255, 0, 0 } } },
    [SC_SFX_AIRHORN] = { 10, 170, 85, 15, 106, 8210, 4300, 333, {
        { 420, 412, 20, SAW, 0, 240, F },                                    // in, 20 ms
        { 412, 340, 110, SAW, 240, 0, 0 }, { 340, 304, 120, SAW, 240, 0, 0 }, { 304, 0, 500, SAW, 240, 0, 0 },   // long
        { 415, 330, 200, SAW, 240, 0, 0 },                                   // short
        { 415, 330, 200, SAW, 240, 0, 0 },                                   // short
        { 415, 340, 110, SAW, 240, 0, 0 }, { 340, 304, 120, SAW, 240, 0, 0 }, { 304, 0, 1150, SAW, 240, 0, 0 },  // long
        { 304, 300, 120, SAW, 0, 0, F } } },                                 // out, 120 ms
    [SC_SFX_RICOCHET] = { 9, 150, 105, 0, 0, 8192, 0, 0, {
        { 1, 0, 20, NZ, 255, 0, 0 },                                         // the crack
        { 2005, 0, 40, SIN, 0, 255, F }, { 2000, 1380, 40, SIN, 0, 128, F }, // the whistle: up, then falling fast
        { 1380, 1160, 100, SIN, 0, 118, F }, { 1160, 1050, 300, SIN, 0, 60, F }, { 1050, 960, 500, SIN, 0, 42, F },
        { 960, 900, 250, SIN, 0, 29, F }, { 900, 850, 300, SIN, 0, 16, F }, { 850, 830, 250, SIN, 0, 0, F } } },
    [SC_SFX_SLAM] = { 2, 160, 95, 0, 0, 8192, 0, 0, {
        { 1, 0, 30, NZ, 255, 0, 0 },                                          // the crack, at full
        { 120, 50, 260, SIN, 0, 0, F } } },                                   // the thump (and its octave), dying from it
    [SC_SFX_BLIP] = { 2, 200, 0, 128, 0, 8192, 0, 0, {                        // the countdown's 3, 2, 1: an arcade square blip (B5)
        { 988, 0, 110, SAW, 230, 0, 0 }, { 988, 0, 40, SAW, 230, 0, F } } },
    [SC_SFX_GO] = { 2, 200, 0, 128, 0, 8192, 0, 0, {                          // ...and its GO: an octave up, longer
        { 1976, 0, 380, SAW, 240, 0, 0 }, { 1976, 0, 140, SAW, 240, 0, F } } },
    [SC_SFX_STAMP] = { 3, 200, 75, 0, 0, 8192, 1100, 360, {
        { 1, 0, 8, NZ, 150, 0, 0 },                                           // the click, soft
        { 150, 55, 60, SIN, 255, 220, F },                                    // the body's fast drop
        { 55, 38, 260, SIN, 220, 0, F } } },                                  // ...and its tail, dying
    [SC_SFX_JUMP] = { 9, 220, 0, 128, 0, 0, 2600, 420, {                      // a boingy jump: a square sprung up in bounces,
        { 300, 700, 40, SAW, 0, 235, F },                                     // each smaller and higher, through a resonant
        { 700, 560, 25, SAW, 235, 0, 0 }, { 560, 900, 30, SAW, 235, 0, 0 },   // low-pass (rubbery); in from silence, out
        { 900, 760, 25, SAW, 235, 0, 0 }, { 760, 1050, 30, SAW, 235, 0, 0 },  // dying (0.28 s)
        { 1050, 930, 25, SAW, 235, 0, 0 }, { 930, 1150, 35, SAW, 0, 150, F },
        { 1150, 1050, 30, SAW, 0, 70, F }, { 1050, 1200, 40, SAW, 0, 0, F } } },
};
#undef SAW
#undef SIN
#undef NZ
#undef F

void sc_sfx_init(sc_sfx *s, uint32_t rate)
{
    *s = (sc_sfx){ .rate = rate, .per_hz = rate ? 0xFFFFFFFFu / rate : 0, .noise = 0x9E3779B9u };
    sc_ramp_set(&s->env, 0); sc_ramp_set(&s->level, SC_Q15_ONE);
}

#define lvl_q15(l) ((int16_t)((int32_t)(l) * SC_SFX_PEAK / 255))   /* (a macro: start_step is RAM code, no far call) */
SC_HOT static void start_step(sc_sfx *s)   // the step s->step begins: its increments, length and level, worked out once
{
    const sc_sfx_step *t = &s->p->s[s->step];
    s->left = (uint32_t)t->ms * (s->rate / 1000u) + (uint32_t)t->ms * (s->rate % 1000u) / 1000u;
    if (!s->left) s->left = 1;
    s->dinc = 0;
    if (t->hz) {                         // the phase carries on: no jump
        s->inc = s->per_hz * t->hz; s->wave = t->wave;
        if (t->to_hz) s->dinc = ((int32_t)(s->per_hz * t->to_hz) - (int32_t)s->inc) / (int32_t)s->left;
    }
    if (t->flags & SC_SFX_FADE) sc_ramp_to(&s->env, lvl_q15(t->to_lvl), (uint16_t)(s->left > 65535u ? 65535u : s->left));
    else sc_ramp_to(&s->env, t->hz ? lvl_q15(t->lvl) : 0, SC_RAMP_LEN);
}

void sc_sfx_fire(sc_sfx *s, uint8_t id)
{
    if (!id || id >= SC_SFX_COUNT || !sc_sfx_presets[id].n || !s->rate) return;
    s->p = &sc_sfx_presets[id]; s->step = 0; s->stopping = 0; s->hits++;
    s->f14 = (int32_t)((uint32_t)s->p->fc * 102944u / s->rate);   // 2 pi fc / rate (small-angle: 1.5 % sharp at 4.3 kHz)
    s->d14 = s->p->q8 ? (int32_t)(4194304u / s->p->q8) : 16384;   // 1/Q: 2^22 / q8 = 2^14 * 256 / q8
    SC_FAR(start_step)(s);   // cold XIP to RAM code
}
void sc_sfx_sample(sc_sfx *s, const int8_t *pcm, uint32_t len, uint32_t hz)
{
    if (!pcm || len < 2u || !s->rate) return;
    s->smp = pcm; s->sfmt = 0; s->slen = len; s->spos = 0; s->sstop = 0; s->shots++;
    s->sinc = (uint32_t)(((uint64_t)hz << 16) / s->rate);
    sc_ramp_set(&s->senv, 0); sc_ramp_to(&s->senv, SC_SFX_PEAK, SC_RAMP_LEN);   // (in: no click)
}
void sc_sfx_sample_adpcm(sc_sfx *s, const uint8_t *z, uint32_t len, uint32_t hz)
{
    if (!z || len < 2u || !s->rate) return;
    s->smp = z; s->sfmt = 1; s->slen = len; s->spos = 0; s->sstop = 0; s->shots++;
    s->sdec.pred = 0, s->sdec.idx = 0;
    s->sa = sc_adpcm_step(&s->sdec, sc_adpcm_code(z, 0)), s->sb = sc_adpcm_step(&s->sdec, sc_adpcm_code(z, 1)), s->sdk = 1;
    s->sinc = (uint32_t)(((uint64_t)hz << 16) / s->rate);
    sc_ramp_set(&s->senv, 0); sc_ramp_to(&s->senv, SC_SFX_PEAK, SC_RAMP_LEN);   // (in: no click)
}
void sc_sfx_stop(sc_sfx *s)
{
    if (s->p) { sc_ramp_to(&s->env, 0, 4u * SC_RAMP_LEN); s->stopping = 1; }
    if (s->smp) { sc_ramp_to(&s->senv, 0, 4u * SC_RAMP_LEN); s->sstop = 1; }
}
void sc_sfx_silence(sc_sfx *s) { sc_ramp_set(&s->env, 0); s->p = 0; s->stopping = 0; sc_ramp_set(&s->senv, 0); s->smp = 0; s->sstop = 0; }
void sc_sfx_set_level(sc_sfx *s, int16_t q15) { sc_ramp_to(&s->level, q15 < 0 ? 0 : q15, SC_RAMP_LEN); }
int  sc_sfx_quiet(const sc_sfx *s) { return !s->p && !s->smp; }

SC_HOT static int32_t wave_at(uint8_t w, uint32_t p, uint32_t inc, uint8_t duty)   // a pulse: +-2 at most (two saws)
{
    if (w == SC_SFX_PULSE) return sc_osc_saw_blep(p, inc) - sc_osc_saw_blep(p + ((uint32_t)duty << 24), inc);
    return w == SC_WAVE_SAW ? sc_osc_saw_blep(p, inc) : w == SC_WAVE_TRI ? sc_osc_tri(p) : sc_osc_sine(p);
}

SC_HOT static void sample_render(sc_sfx *s, int32_t *acc, uint32_t n)   // the one-shot sample (s->smp set)
{
    const uint32_t end = (s->slen - 1u) << 16;
    const int32_t lv = s->level.cur >> SC_RAMP_SHIFT;   // the bus level as it stands (the synth's loop ramps it)
    for (uint32_t i = 0; i < n; i++) {
        if (s->spos >= end) { s->smp = 0; return; }   // its last sample: out (the bake ends it quiet)
        const uint32_t k = s->spos >> 16, fr = s->spos & 0xFFFFu;
        int32_t a, b;
        if (s->sfmt) {                   // ADPCM: decoded on to the sample after the position (forward only)
            while (s->sdk < k + 1u) s->sa = s->sb, s->sb = sc_adpcm_step(&s->sdec, sc_adpcm_code(s->smp, ++s->sdk));
            a = s->sa, b = s->sb;
        } else {
            a = ((const int8_t *)s->smp)[k] << 8, b = ((const int8_t *)s->smp)[k + 1u] << 8;   // (8-bit to +-32767)
        }
        const int32_t w = a + (((b - a) * (int32_t)(fr >> 1)) >> 15);                 // interpolated
        const int32_t y = (w * sc_ramp_next(&s->senv)) >> 15;                         // |y| <= SC_SFX_PEAK
        acc[i] += (y * lv) >> 15;
        s->spos += s->sinc;
        if (s->sstop && sc_ramp_done(&s->senv)) { s->smp = 0; return; }
    }
}
SC_HOT void sc_sfx_render(sc_sfx *s, int32_t *acc, uint32_t n)
{
    if (s->smp) sample_render(s, acc, n);
    if (!s->p) return;
    for (uint32_t i = 0; i < n; i++) {
        int32_t w;
        if (s->wave == SC_SFX_NOISE) {   // xorshift32: white, full scale
            s->noise ^= s->noise << 13; s->noise ^= s->noise >> 17; s->noise ^= s->noise << 5;
            w = (int16_t)(s->noise >> 16);
        } else {
            w = wave_at(s->wave, s->phase, s->inc, s->p->duty1);
            if (s->p->ratio2) {          // the second oscillator: ratio2/4096 of the pitch, mixed (mix1 + mix2 <= 255)
                const uint32_t inc2 = (s->inc >> 12) * s->p->ratio2;
                w = (w * s->p->mix1 + wave_at(s->wave, s->phase2, inc2, s->p->duty2) * s->p->mix2) >> 8;
                s->phase2 += inc2;
            }
            if (s->wave == SC_SFX_PULSE) w >>= 1;   // (a pulse's +-2: back to one)
            if (s->p->fc) {              // the low-pass: Chamberlin's state-variable filter, Q14 (|w| < 2^16: no overflow)
                s->lp += (s->f14 * s->bp) >> 14;
                const int32_t hp = w - s->lp - ((s->d14 * s->bp) >> 14);
                s->bp += (s->f14 * hp) >> 14;
                w = s->lp;
            }
        }
        int32_t y = (w * sc_ramp_next(&s->env)) >> 15;   // |y| <= SC_SFX_PEAK
        s->phase += s->inc;
        acc[i] += (y * sc_ramp_next(&s->level)) >> 15;
        if (s->stopping) { if (sc_ramp_done(&s->env)) { s->p = 0; break; } continue; }
        s->inc = (uint32_t)((int32_t)s->inc + s->dinc);   // the pitch glide (0: held)
        if (--s->left) continue;
        if (++s->step < s->p->n) start_step(s);
        else { sc_ramp_to(&s->env, 0, SC_RAMP_LEN); s->stopping = 1; }   // the last step lands: out in SC_RAMP_LEN
    }
}
