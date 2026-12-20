// SPDX-License-Identifier: MPL-2.0
// Shared anti-click gain ramp: linear, per-sample, 32-bit only. Every gain change that reaches the
// output (voice steal/release, mute, dub-send level) goes through one of these, never a jump.
#ifndef SC_RAMP_H
#define SC_RAMP_H
#include <stdint.h>
#include "fx.h"
#define SC_Q15_ONE    32767
#define SC_RAMP_LEN   64u    // samples (~1.5 ms at 44.1 kHz): declick length for steals, mutes, sends
#define SC_RAMP_SHIFT 12     // cur holds Q15 << 12: sub-LSB steps, max |cur| < 2^27

typedef struct { int32_t cur, step; int16_t target; uint16_t left; } sc_ramp;

static inline void sc_ramp_set(sc_ramp *r, int16_t g) { r->cur = (int32_t)g << SC_RAMP_SHIFT; r->step = 0; r->target = g; r->left = 0; }
static inline void sc_ramp_to(sc_ramp *r, int16_t g, uint16_t len)
{
    if (!len) { sc_ramp_set(r, g); return; }
    r->target = g; r->left = len;
    r->step = (((int32_t)g << SC_RAMP_SHIFT) - r->cur) / (int32_t)len;
}
static inline int16_t sc_ramp_next(sc_ramp *r)
{
    if (r->left && --r->left) r->cur += r->step;
    else r->cur = (int32_t)r->target << SC_RAMP_SHIFT;   // land exactly on target
    return (int16_t)(r->cur >> SC_RAMP_SHIFT);
}
static inline int16_t sc_ramp_gain(const sc_ramp *r) { return (int16_t)(r->cur >> SC_RAMP_SHIFT); }
static inline int     sc_ramp_done(const sc_ramp *r) { return !r->left; }
// x[i] *= ramp, in place (the one shared gain loop)
static inline void sc_ramp_apply(sc_ramp *r, int16_t *x, uint32_t n) { for (uint32_t i = 0; i < n; i++) x[i] = sc_mul_q15(x[i], sc_ramp_next(r)); }
// The app's MASTER knob (Q12, 0..4096) glided across one block of n samples, in place (app_render)
static inline void sc_ramp_master(sc_ramp *r, int16_t *x, uint32_t n, uint32_t master_q12)
{
    sc_ramp_to(r, (int16_t)sc_clamp32((int32_t)master_q12 * 8, 0, SC_Q15_ONE), (uint16_t)n);
    sc_ramp_apply(r, x, n);
}
#endif
