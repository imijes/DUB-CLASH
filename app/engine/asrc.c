// SPDX-License-Identifier: MPL-2.0
#include "asrc.h"
#include "asrc_fir.h"
#include "fx.h"

void sc_asrc_init(sc_asrc *a, uint32_t target, uint32_t span)
{
    a->target = target; a->kp = (int32_t)(SC_ASRC_TRIM_MAX / (span ? span : 1u)); a->trim = 0; a->base = 0;
    sc_asrc_prime(a, 0);
}

void sc_asrc_prime(sc_asrc *a, int16_t x)
{
    for (uint32_t i = 0; i < 2u * SC_ASRC_TAPS; i++) a->hist[i] = x;
    a->pos = 0; a->frac = 0;
}

void sc_asrc_servo(sc_asrc *a, uint32_t fill)
{
    int32_t err = (int32_t)fill - (int32_t)a->target;          // ring frames: |err| <= 2^16 by the callers' rings
    int32_t lim = SC_ASRC_TRIM_MAX / a->kp + 1;                 // error that saturates: clamp first, no overflow
    if (err > lim) err = lim; else if (err < -lim) err = -lim;
    int32_t want = sc_clamp32(err * a->kp, -SC_ASRC_TRIM_MAX, SC_ASRC_TRIM_MAX);
    a->trim += (want - a->trim) >> SC_ASRC_SERVO_LP;            // one-pole low-pass: no packet-burst pitch wobble
}

static int16_t dot(const int16_t *x, const int16_t *h)
{
    int32_t s = 0;                                              // |s| <= 32768 * 58,696 < 2^31 (asrc_fir.h)
    for (uint32_t k = 0; k < SC_ASRC_TAPS; k++) s += (int32_t)x[k] * h[k];
    return sc_sat16((s + (1 << 14)) >> 15);
}

int16_t sc_asrc_out(const sc_asrc *a)
{
    const int16_t *x = &a->hist[a->pos];
    uint32_t p = a->frac >> 27, w = (a->frac >> 12) & 0x7FFFu; // 32 phases, Q15 between them
    int16_t y0 = dot(x, sc_asrc_fir[p]);
    if (!w) return y0;                                          // trim 0, phase 0: one dot product
    int32_t y1 = dot(x, sc_asrc_fir[p + 1u]);
    return (int16_t)(y0 + (((y1 - y0) * (int32_t)w + (1 << 14)) >> 15));   // |y1 - y0| <= 65535: fits int32
}
