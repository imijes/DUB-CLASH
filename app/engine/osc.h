// SPDX-License-Identifier: MPL-2.0
// Shared oscillators on a 32-bit phase accumulator, Q15 out (no table, no float, 32-bit only), and the shared
// equal-tempered pitch table: the polyphonic synth, the bass and the kick all use them.
#ifndef SC_OSC_H
#define SC_OSC_H
#include <stdint.h>
#include "fx.h"

// Saw -1..1: (int16)(p >> 16), so its one jump (+1 -> -1) is at p = 2^31.
SC_AI int32_t sc_osc_saw(uint32_t p) { return (int16_t)(p >> 16); }
SC_AI int32_t sc_osc_tri(uint32_t p)
{
    int32_t x = sc_osc_saw(p), a = x < 0 ? -x : x;          // 0..32768
    return 2 * a - 32768;                                    // -1..1, continuous
}
// sin(pi x) ~= 4x(1-|x|), then refined: < 0.1 % error
SC_AI int32_t sc_osc_sine(uint32_t p)
{
    int32_t x = sc_osc_saw(p), a = x < 0 ? -x : x;
    int32_t y = (x * (32768 - a)) >> 13;                     // |x(32768-a)| <= 2^28
    int32_t ay = y < 0 ? -y : y;
    return y + ((((y * ay) >> 15) - y) * 7373 >> 15);        // + 0.225 (y|y| - y)
}
// PolyBLEP saw: the naive saw with its jump smoothed by a two-sample polynomial residual (written from the textbook
// form, (1 - t)^2 either side of the jump). inc < 2^31. One 32-bit divide, only on the two samples at the jump.
SC_AI int32_t sc_osc_saw_blep(uint32_t p, uint32_t inc)
{
    int32_t x = sc_osc_saw(p);
    uint32_t q = p + 0x80000000u, d = (inc >> 15) | 1u, r = 0u - q;   // q: phase since the jump, r: to the next
    if (q < inc) { int32_t u = 32768 - (int32_t)(q / d); if (u < 0) u = 0; x += (u * u) >> 15; }
    else if (r < inc) { int32_t u = 32768 - (int32_t)(r / d); if (u < 0) u = 0; x -= (u * u) >> 15; }
    return x;
}

enum { SC_WAVE_SINE = 0, SC_WAVE_TRI = 1, SC_WAVE_SAW = 2 };   // the shared oscillators (sfx.c's steps)

// Pitch: tab holds MIDI notes 120..131 as phase increments; a lower octave shifts right. Off-path init.
void sc_pitch_tab(uint32_t tab[12], uint32_t rate);
SC_AI uint32_t sc_pitch_inc(const uint32_t tab[12], uint8_t note) { return tab[note % 12] >> (10 - note / 12); }
#endif
