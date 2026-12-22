// SPDX-License-Identifier: MPL-2.0
// The float FX's maths (echo.c, reverb.c, ported from Bass Something 2: CREDITS.md): fm1-base's fastmath.h (no
// libm), every helper forced inline (RAM code may call only RAM code), and the biquad both use (transposed direct
// form II, RBJ's cookbook designs). Single precision only, f-suffixed literals (tests/run_tests.sh checks).
#ifndef SC_FMATH_H
#define SC_FMATH_H
#include <stdint.h>
#define FM_AI static inline __attribute__((always_inline))
FM_AI float fm_fabsf(float x);
FM_AI float fm_minf(float a, float b);
FM_AI float fm_maxf(float a, float b);
FM_AI float fm_clampf(float x, float lo, float hi);
FM_AI float fm_floorf(float x);
FM_AI float fm_exp2_nf(int32_t n, float f);
FM_AI float fm_exp2f(float x);
FM_AI float fm_expf(float x);
FM_AI float fm_db2lin(float db);
FM_AI float fm_tanhf(float x);
FM_AI float fm_sin_pi(float x);
FM_AI float fm_wrap_pi(float x);
FM_AI float fm_sinf(float x);
FM_AI float fm_cosf(float x);
FM_AI float fm_sqrtf(float x);
FM_AI float fm_flush(float x);
#include "fastmath.h"

typedef struct { float b0, b1, b2, a1, a2, s1, s2; } sc_bq;
FM_AI float sc_bq_tick(sc_bq *q, float x)
{
    const float y = q->b0 * x + q->s1;
    q->s1 = q->b1 * x - q->a1 * y + q->s2;
    q->s2 = q->b2 * x - q->a2 * y;
    return y;
}
FM_AI void sc_bq_flush(sc_bq *q) { q->s1 = fm_flush(q->s1); q->s2 = fm_flush(q->s2); }   // no denormals as tails die
enum { SC_BQ_LP, SC_BQ_BP, SC_BQ_LSHELF, SC_BQ_HSHELF, SC_BQ_HP };   // the BP 0 dB at its peak; shelves g dB, slope 1
void sc_bq_set(sc_bq *q, int kind, float hz, float qf, float g, float rate);   // echo.c (RAM code: the tape's ticks)

// a send's band-pass, at the input of the Space Echo and of the reverb (their PRESET its Q, ALGO its centre): Q 0 off
// (the send full-range, as before), 1..127 Q 0.5 .. 8 (a 0 dB peak); the centre 100 Hz .. 8 kHz; in and out cross-faded
// over 10 ms. Set between FX jobs (sc_sbp_set, echo.c), run per sample (sc_sbp_tick)
typedef struct { sc_bq q; float mix, to; uint8_t f, r; } sc_sbp;
FM_AI float sc_sbp_hz(uint8_t v) { return 100.0f * fm_exp2f((float)(v & 127u) * (6.321928f / 127.0f)); }
FM_AI float sc_sbp_q(uint8_t v) { return 0.5f * fm_exp2f(((float)(v & 127u) - 1.0f) * (4.0f / 126.0f)); }
void sc_sbp_set(sc_sbp *b, uint8_t f, uint8_t r);
FM_AI float sc_sbp_tick(sc_sbp *b, float x)
{
    if (b->mix == 0.0f && b->to == 0.0f) return x;   // off: bit for bit
    const float st = 1.0f / 441.0f;
    b->mix = b->mix < b->to ? (b->mix + st > b->to ? b->to : b->mix + st) : (b->mix - st < b->to ? b->to : b->mix - st);
    const float y = sc_bq_tick(&b->q, x);
    if (b->mix == 0.0f) b->q.s1 = b->q.s2 = 0.0f;      // faded out: its state cleared for the next time
    return x + (y - x) * b->mix;
}
FM_AI void sc_sbp_rest(sc_sbp *b) { b->q.s1 = b->q.s2 = 0.0f; }
FM_AI int16_t sc_f16(float x) { x = fm_clampf(x, -32768.0f, 32767.0f); return (int16_t)(int32_t)(x + (x < 0.0f ? -0.5f : 0.5f)); }   // rounded, saturated
#endif
