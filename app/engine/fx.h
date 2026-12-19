// SPDX-License-Identifier: MPL-2.0
// Shared fixed-point helpers: 32-bit only (no 64-bit multiplies in hot paths), no state, no heap.
#ifndef SC_FX_H
#define SC_FX_H
#include <stdint.h>

static inline int32_t sc_clamp32(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline int16_t sc_sat16(int32_t v) { return (int16_t)sc_clamp32(v, -32768, 32767); }
// Q15 x Q15 -> Q15, rounded; operands are 16-bit so the product fits 32 bits.
static inline int16_t sc_mul_q15(int16_t a, int16_t b) { return sc_sat16(((int32_t)a * b + (1 << 14)) >> 15); }
static inline uint32_t sc_is_pow2(uint32_t n) { return n && !(n & (n - 1)); }

// One-pole low-pass, y += a (x - y), a in Q15 (32767 open, smaller darker). The rounding remainder is carried, so
// there is no dead band and a constant input settles exactly (no DC offset). |x - y| * a + err must fit 32 bits:
// |x - y| < 2^16 for any a, wider inputs only with a small a (the bus DC blocker: |x| < 2^20 at a = 32).
typedef struct { int32_t y, err; } sc_lp1;
static inline int32_t sc_lp1_step(sc_lp1 *f, int32_t x, int32_t a)
{
    int32_t acc = (x - f->y) * a + f->err, q = acc >> 15;
    f->err = acc - (q << 15); f->y += q;
    return f->y;
}
// DC blocker: x minus a ~7 Hz low-pass of it (a = 32 at 44.1 kHz), the previous state so a step passes whole at
// first. A constant input settles to exactly 0 (the low-pass has no dead band).
#define SC_DC_A 32
static inline int32_t sc_dc_block(sc_lp1 *f, int32_t x) { int32_t y = x - f->y; sc_lp1_step(f, x, SC_DC_A); return y; }

// Saturating add into an int16 block sample, counting the samples it clipped (the dry-block clip counter).
static inline void sc_add_sat(int16_t *d, int32_t x, uint32_t *clips)
{
    int32_t v = *d + x;
    if (v > 32767 || v < -32768) { (*clips)++; v = v > 0 ? 32767 : -32768; }
    *d = (int16_t)v;
}

// Cubic soft clip: linear up to SC_SOFT_KNEE (-1.6 dBFS), then y = T + d - d^3 / (3 W^2) over d = |x| - T < W, whose
// slope falls from 1 to 0 and lands on full scale at d = W (+0.7 dBFS in). Past that: hard full scale, counted in
// *clips; inside the knee counted in *soft. 32-bit only: d < 2^13, every product < 2^27.
#define SC_SOFT_W    8192
#define SC_SOFT_KNEE (32767 - (2 * SC_SOFT_W) / 3)
static inline int16_t sc_softclip(int32_t x, uint32_t *soft, uint32_t *clips)
{
    int32_t a = x < 0 ? -x : x;
    if (a <= SC_SOFT_KNEE) return (int16_t)x;
    int32_t d = a - SC_SOFT_KNEE;
    if (d >= SC_SOFT_W) { (*clips)++; return x < 0 ? -32768 : 32767; }
    int32_t c = (d * ((d * d) >> 13)) >> 13;                 // d^3 / W^2
    int32_t y = SC_SOFT_KNEE + d - ((c * 10923) >> 15);      // - c / 3
    if (y > 32767) y = 32767;
    (*soft)++;
    return (int16_t)(x < 0 ? -y : y);
}
#endif
