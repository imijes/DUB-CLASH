// SPDX-License-Identifier: MPL-2.0
#include "drums.h"

// per lane: peak (Q15, full velocity), decay shift (time constant 2^k samples), noise high-pass coefficient (Q15)
static const int16_t peak[SC_DRUM_LANES]  = { 16384, 8192, 3277 };   // -6, -12, -20 dBFS
static const uint8_t decay[SC_DRUM_LANES] = { 11, 11, 9 };           // ~46, ~46, ~12 ms
static const int16_t hp_a[SC_DRUM_LANES]  = { 0, 6554, 19661 };      // snare ~1.4 kHz, hat ~6 kHz

static uint32_t hz_inc(uint32_t hz, uint32_t rate) { return (uint32_t)(((uint64_t)hz << 32) / rate); }   // off-path

void sc_drums_init(sc_drums *k, uint32_t rate)
{
    *k = (sc_drums){ .noise = 0x1D872B41u };
    k->inc_kick = hz_inc(150, rate); k->inc_kick_end = hz_inc(48, rate); k->inc_body = hz_inc(185, rate);
}

void sc_drums_hit(sc_drums *k, uint8_t lane, uint8_t vel)
{
    if (lane >= SC_DRUM_LANES || !vel) return;
    sc_drum *d = &k->d[lane];
    d->phase = 0;                                           // the sine starts at its zero crossing
    d->inc = lane == SC_DRUM_KICK ? k->inc_kick : k->inc_body;
    d->inc_end = lane == SC_DRUM_KICK ? k->inc_kick_end : k->inc_body;
    d->amp = (int32_t)((peak[lane] * (int32_t)(vel > 127u ? 127u : vel)) / 127) << 12;
    k->hits++;
}

void sc_drums_silence(sc_drums *k) { for (uint32_t l = 0; l < SC_DRUM_LANES; l++) { k->d[l].amp = 0; k->d[l].f = (sc_lp1){0}; } }

int sc_drums_quiet(const sc_drums *k) { return !k->d[0].amp && !k->d[1].amp && !k->d[2].amp; }

static inline int16_t gain_next(sc_drum *d, uint8_t k)
{
    int16_t g = (int16_t)(d->amp >> 12);
    d->amp -= d->amp >> k;
    if (d->amp < (1 << k)) d->amp = 0;                      // stuck under 1 LSB of gain: done, no audible step
    return g;
}

void sc_drums_render(sc_drums *k, int32_t *acc, uint32_t n)
{
    sc_drum *kick = &k->d[SC_DRUM_KICK], *sn = &k->d[SC_DRUM_SNARE], *hat = &k->d[SC_DRUM_HAT];
    if (kick->amp) for (uint32_t i = 0; i < n && kick->amp; i++) {
        kick->inc -= (kick->inc - kick->inc_end) >> 9;      // pitch drop, time constant ~12 ms
        acc[i] += sc_mul_q15((int16_t)sc_clamp32(sc_osc_sine(kick->phase), -32768, 32767), gain_next(kick, decay[0]));
        kick->phase += kick->inc;
    }
    if (!sn->amp && !hat->amp) return;
    uint32_t s = k->noise;
    for (uint32_t i = 0; i < n; i++) {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        int32_t w = (int16_t)(s >> 16);
        if (sn->amp) {
            int32_t x = ((w - sc_lp1_step(&sn->f, w, hp_a[1])) >> 1) + (sc_osc_sine(sn->phase) >> 1);
            acc[i] += sc_mul_q15((int16_t)sc_clamp32(x, -32768, 32767), gain_next(sn, decay[1]));
            sn->phase += sn->inc;
        }
        if (hat->amp) {
            int32_t x = w - sc_lp1_step(&hat->f, w, hp_a[2]);
            acc[i] += sc_mul_q15((int16_t)sc_clamp32(x, -32768, 32767), gain_next(hat, decay[2]));
        }
    }
    k->noise = s;
}
