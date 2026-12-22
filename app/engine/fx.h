// SPDX-License-Identifier: MPL-2.0
// Shared fixed-point helpers: 32-bit only (no 64-bit multiplies in hot paths), no state, no heap.
#ifndef SC_FX_H
#define SC_FX_H
#include <stdint.h>
// SC_AI: always inline. RAM code (hot.h SC_HOT) may not call an out-of-line copy in XIP, so every helper here is
// inlined wherever it is used.
#define SC_AI static inline __attribute__((always_inline))

SC_AI int32_t sc_clamp32(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }
SC_AI int16_t sc_sat16(int32_t v) { return (int16_t)sc_clamp32(v, -32768, 32767); }
// Q15 x Q15 -> Q15, rounded; operands are 16-bit so the product fits 32 bits.
SC_AI int16_t sc_mul_q15(int16_t a, int16_t b) { return sc_sat16(((int32_t)a * b + (1 << 14)) >> 15); }
SC_AI uint32_t sc_is_pow2(uint32_t n) { return n && !(n & (n - 1)); }

// One-pole low-pass, y += a (x - y), a in Q15 (32767 open, smaller darker). The rounding remainder is carried, so
// there is no dead band and a constant input settles exactly (no DC offset). |x - y| * a + err must fit 32 bits:
// |x - y| < 2^16 for any a, wider inputs only with a small a (the bus DC blocker: |x| < 2^20 at a = 32).
typedef struct { int32_t y, err; } sc_lp1;
SC_AI int32_t sc_lp1_step(sc_lp1 *f, int32_t x, int32_t a)
{
    int32_t acc = (x - f->y) * a + f->err, q = acc >> 15;
    f->err = acc - (q << 15); f->y += q;
    return f->y;
}
// First-order allpass (Q12 coefficient c, |c| < 1): y = c (x - y1) + x1. Inputs within +-2^17: no overflow.
typedef struct { int32_t x1, y1; } sc_ap1;
SC_AI int32_t sc_ap1_step(sc_ap1 *s, int32_t x, int32_t c)
{
    const int32_t y = s->x1 + ((c * (x - s->y1)) >> 12);
    s->x1 = x; s->y1 = y;
    return y;
}
// DC blocker: x minus a ~7 Hz low-pass of it (a = 32 at 44.1 kHz), the previous state so a step passes whole at
// first. A constant input settles to exactly 0 (the low-pass has no dead band).
#define SC_DC_A 32
SC_AI int32_t sc_dc_block(sc_lp1 *f, int32_t x) { int32_t y = x - f->y; sc_lp1_step(f, x, SC_DC_A); return y; }

// Saturating add into an int16 block sample, counting the samples it clipped (the dry-block clip counter).
SC_AI void sc_add_sat(int16_t *d, int32_t x, uint32_t *clips)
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
SC_AI int16_t sc_softclip(int32_t x, uint32_t *soft, uint32_t *clips)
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

// 32 x Q15 -> 32, rounded, in two 32-bit multiplies (no 64-bit product): x = hi 2^15 + lo, x c / 2^15 =
// hi c + lo c / 2^15. |x| < 2^31 and |c| < 2^15 keep both products inside 32 bits.
SC_AI int32_t sc_mul32_q15(int32_t x, int32_t c) { return (x >> 15) * c + (((x & 0x7FFF) * c + (1 << 14)) >> 15); }

// Topology-preserving (trapezoidal) state-variable filter, 32-bit fixed point. Coefficients from g = tan(pi f / fs)
// and damping k = 1 / Q (both Q15); states and signals in whatever scale the caller keeps (the preamp: Q8 samples).
// Stable under per-block coefficient changes (the HPF's glide). sc_svf_design divides: call it per block at most.
typedef struct { int32_t g, a1, a2, km1; } sc_svf_k;    // km1 = k - 1 (Q15), so k v = v + km1 v
typedef struct { int32_t s1, s2; } sc_svf;
SC_AI void sc_svf_design(sc_svf_k *c, int32_t g_q15, int32_t k_q15)   // g < 2^15, 2^15 <= k < 2^16
{
    int32_t den = 32768 + ((g_q15 * (g_q15 + k_q15)) >> 15);
    c->g = g_q15; c->a1 = (int32_t)((1u << 30) / (uint32_t)den); c->a2 = (g_q15 * c->a1) >> 15; c->km1 = k_q15 - 32768;
}
// One step: returns the low-pass, *bp the band-pass (the high-pass and all-pass follow from them below).
SC_AI int32_t sc_svf_tick(const sc_svf_k *c, sc_svf *f, int32_t v0, int32_t *bp)
{
    int32_t v3 = v0 - f->s2;
    int32_t v1 = sc_mul32_q15(f->s1, c->a1) + sc_mul32_q15(v3, c->a2);
    int32_t v2 = f->s2 + sc_mul32_q15(v1, c->g);
    f->s1 = 2 * v1 - f->s1; f->s2 = 2 * v2 - f->s2;
    *bp = v1;
    return v2;
}
SC_AI int32_t sc_svf_kv(const sc_svf_k *c, int32_t v) { return v + (c->km1 ? sc_mul32_q15(v, c->km1) : 0); }
SC_AI int32_t sc_svf_hp(const sc_svf_k *c, int32_t v0, int32_t lp, int32_t bp) { return v0 - sc_svf_kv(c, bp) - lp; }
SC_AI int32_t sc_svf_ap(const sc_svf_k *c, sc_svf *f, int32_t v0)   // x - 2 k bp: flat magnitude
{
    int32_t bp;
    (void)sc_svf_tick(c, f, v0, &bp);
    return v0 - 2 * sc_svf_kv(c, bp);
}
// One-pole TPT high-pass: G = g / (1 + g) (Q15), one state.
SC_AI int32_t sc_tpt1_G(int32_t g_q15) { return (int32_t)(((uint32_t)g_q15 << 15) / (uint32_t)(32768 + g_q15)); }
SC_AI int32_t sc_tpt1_hp(int32_t G, int32_t *z, int32_t x)
{
    int32_t v = sc_mul32_q15(x - *z, G), lp = v + *z;
    *z = lp + v;
    return x - lp;
}

// Level meter: peak (held SC_METER_HOLD blocks, then -20 dB in ~1.7 s) and RMS (~0.37 s), fed per sample and closed
// per block; 32-bit only. Peaks up to 2^19 (the bus sum before the clip) are kept; RMS squares clamp at full scale.
// The readouts (sc_meter_peak, sc_meter_rms) are for the main loop, not the render.
#define SC_METER_HOLD 1378u     // blocks: ~1 s of 32 at 44.1 kHz
#define SC_METER_MS_A 64        // sc_lp1 coefficient over block means (|mean| < 2^25, so * 64 fits)
typedef struct { uint32_t pk, bpk, bsum; sc_lp1 ms; uint16_t hold; } sc_meter;   // pk: Q12 samples
SC_AI void sc_meter_add(sc_meter *m, int32_t x)
{
    uint32_t a = (uint32_t)(x < 0 ? -x : x), c = a > 32767u ? 32767u : a;
    if (a > m->bpk) m->bpk = a;
    m->bsum += (c * c) >> 5;
}
SC_AI void sc_meter_end(sc_meter *m, uint32_t n)
{
    if (!n) return;
    uint32_t p = (m->bpk > 0x7FFFFu ? 0x7FFFFu : m->bpk) << 12;
    if (p >= m->pk) { m->pk = p; m->hold = SC_METER_HOLD; }
    else if (m->hold) m->hold--;
    else m->pk -= m->pk >> 10;
    sc_lp1_step(&m->ms, (int32_t)(m->bsum / n), SC_METER_MS_A);
    m->bpk = m->bsum = 0;
}
SC_AI uint32_t sc_isqrt32(uint32_t v)
{
    uint32_t r = 0, b = 1u << 30;
    while (b > v) b >>= 2;
    while (b) { if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; }
    return r;
}
// Saturation: y = FS tanh(x / FS) for |x| < 4 FS (past it: the table's end, ~FS), from a 257-entry table (fx_tab.c,
// 514 B of flash) read linearly. Near 0 it is ~x (-0.03 dB at -20 dBFS); every product stays inside 32 bits.
#define SC_TANH_N 256
extern const int16_t sc_tanh_tab[SC_TANH_N + 1];
SC_AI int32_t sc_tanh16(int32_t x)
{
    int32_t a = x < 0 ? -x : x;
    if (a > 131071) a = 131071;
    int32_t i = a >> 9, f = a & 511, y = sc_tanh_tab[i] + (((sc_tanh_tab[i + 1] - sc_tanh_tab[i]) * f) >> 9);
    return x < 0 ? -y : y;
}
SC_AI uint32_t sc_meter_peak(const sc_meter *m) { return m->pk >> 12; }
SC_AI uint32_t sc_meter_rms(const sc_meter *m) { return sc_isqrt32((uint32_t)(m->ms.y < 0 ? 0 : m->ms.y) << 5); }
#endif
