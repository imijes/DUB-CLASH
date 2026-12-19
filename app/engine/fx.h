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
#endif
