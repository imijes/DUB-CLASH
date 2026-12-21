// SPDX-License-Identifier: MPL-2.0
#include "drums.h"
#include "hot.h"

#define NONE 0xFFu                  // a mix shift: that part is off
// per lane: peak (Q15, full velocity), decay shift (time constant 2^k samples), noise high-pass (Q15), the body's
// start / end Hz, and the mix: x = (noise_hp >> ns) + (sine >> ss)
static const int16_t  peak[SC_DRUM_LANES]  = { 16384, 8192, 3277, 1638, 4096, 6554 };  // -6 -12 -20 -26 -18 -14 dBFS
static const uint8_t  decay[SC_DRUM_LANES] = { 11, 11, 9, 8, 7, 11 };  // time constants ~46 ~46 ~12 ~6 ~3 ~46 ms
static const int16_t  hp_a[SC_DRUM_LANES]  = { 0, 6554, 19661, 14746, 0, 9830 };      // snare ~1.4k hat ~6k shaker ~4k
static const uint16_t hz0[SC_DRUM_LANES]   = { 150, 185, 0, 0, 1150, 380 };
static const uint16_t hz1[SC_DRUM_LANES]   = { 48, 185, 0, 0, 1150, 330 };
static const uint8_t  ns[SC_DRUM_LANES]    = { NONE, 1, 0, 0, NONE, 2 };
static const uint8_t  ss[SC_DRUM_LANES]    = { 0, 1, NONE, NONE, 0, 0 };
static const uint16_t fill_hz[SC_DRUM_FILL_PITCHES] = { 523, 440, 370, 311 };   // a falling roll

static uint32_t hz_inc(uint32_t hz, uint32_t rate) { return (uint32_t)(((uint64_t)hz << 32) / rate); }   // off-path

void sc_drums_init(sc_drums *k, uint32_t rate)
{
    *k = (sc_drums){ .noise = 0x1D872B41u };
    for (uint32_t l = 0; l < SC_DRUM_LANES; l++) { k->inc0[l] = hz_inc(hz0[l], rate); k->inc1[l] = hz_inc(hz1[l], rate); }
    for (uint32_t p = 0; p < SC_DRUM_FILL_PITCHES; p++) k->fill[p] = hz_inc(fill_hz[p], rate);
}

static void strike(sc_drums *k, uint8_t lane, uint8_t vel, uint32_t inc, uint32_t inc_end)
{
    sc_drum *d = &k->d[lane];
    d->phase = 0;                                           // the sine starts at its zero crossing
    d->inc = inc; d->inc_end = inc_end; d->shift = decay[lane];
    d->amp = (int32_t)((peak[lane] * (int32_t)(vel > 127u ? 127u : vel)) / 127) << 12;
    k->hits++;
}

void sc_drums_hit(sc_drums *k, uint8_t lane, uint8_t vel)
{
    if (lane >= SC_DRUM_LANES || !vel) return;
    strike(k, lane, vel, k->inc0[lane], k->inc1[lane]);
}

void sc_drums_fill(sc_drums *k, uint8_t pitch, uint8_t vel)
{
    if (!vel) return;
    uint32_t inc = k->fill[pitch < SC_DRUM_FILL_PITCHES ? pitch : SC_DRUM_FILL_PITCHES - 1u];
    strike(k, SC_DRUM_TIMBALE, vel, inc, inc - (inc >> 3));   // each falls ~2 semitones as it rings
}

void sc_drums_choke(sc_drums *k)
{
    for (uint32_t l = 0; l < SC_DRUM_LANES; l++) if (k->d[l].shift > SC_DRUM_CHOKE_SHIFT) k->d[l].shift = SC_DRUM_CHOKE_SHIFT;
}

void sc_drums_silence(sc_drums *k) { for (uint32_t l = 0; l < SC_DRUM_LANES; l++) { k->d[l].amp = 0; k->d[l].f = (sc_lp1){0}; } }

int sc_drums_quiet(const sc_drums *k)
{
    for (uint32_t l = 0; l < SC_DRUM_LANES; l++) if (k->d[l].amp) return 0;
    return 1;
}

SC_AI int16_t gain_next(sc_drum *d)
{
    int16_t g = (int16_t)(d->amp >> 12);
    d->amp -= d->amp >> d->shift;
    if (d->amp < (1 << 12)) d->amp = 0;                     // its Q15 gain is 0 already: done, nothing audible changes
    return g;
}

SC_HOT void sc_drums_render(sc_drums *k, int32_t *acc, uint32_t n)
{
    int32_t w[SC_BLOCK]; int noisy = 0;
    for (uint32_t l = 0; l < SC_DRUM_LANES; l++) if (k->d[l].amp && ns[l] != NONE) noisy = 1;
    if (noisy) {                                            // one noise sequence a block, shared by the lanes
        uint32_t s = k->noise;
        for (uint32_t i = 0; i < n; i++) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; w[i] = (int16_t)(s >> 16); }
        k->noise = s;
    }
    for (uint32_t l = 0; l < SC_DRUM_LANES; l++) {
        sc_drum *d = &k->d[l];
        for (uint32_t i = 0; i < n && d->amp; i++) {
            int32_t x = 0;
            if (ss[l] != NONE) {
                d->inc -= (d->inc - d->inc_end) >> 9;       // pitch drop, time constant ~12 ms (none if inc = end)
                x += sc_osc_sine(d->phase) >> ss[l];
                d->phase += d->inc;
            }
            if (ns[l] != NONE) x += (w[i] - sc_lp1_step(&d->f, w[i], hp_a[l])) >> ns[l];
            acc[i] += sc_mul_q15((int16_t)sc_clamp32(x, -32768, 32767), gain_next(d));
        }
    }
}
