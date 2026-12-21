// SPDX-License-Identifier: MPL-2.0
// Stage B6: the L-R vocal cancel, applied where a stereo source folds to mono (the Bluetooth input, btin.c; the
// USB route, usbroute.c). Off (the default), the fold is (L + R) >> 1 as before, bit-exact and with no other work.
// On, the centre (what is the same in L and R: the lead vocal, mostly) cancels: the side (L - R) / 2 plus the mid's
// low end through a 90 Hz Butterworth low-pass (the isolator's crossover), so the kick and the bass stay. The
// change either way crossfades over SC_VC_FADE frames (10 ms); the low-pass starts clear each time it is engaged.
// A mono source (L = R) keeps only that low end while on. Header only: the two folds share it inline (SC_AI).
// Samples in 24-bit scale (int16 << 8 for the Bluetooth ring): the 90 Hz states keep sub-LSB precision. 32-bit only.
#ifndef SC_VCANCEL_H
#define SC_VCANCEL_H
#include <stdint.h>
#include "fx.h"
#include "ramp.h"

#define SC_VC_FADE    441u      // frames: 10 ms
#define SC_VC_LP_G    210       // tan(pi 90 / 44100), Q15
#define SC_VC_LP_K    46341     // 1 / Q = sqrt 2 (Butterworth), Q15
#define SC_CC_VCANCEL 17        // one-shot channel: >= 64 on, else off
typedef struct {
    sc_svf_k k;
    sc_svf   s;
    sc_ramp  mix;               // Q15: 0 the plain fold .. SC_Q15_ONE cancelled
    uint8_t  want, on;          // on: the filter is running (cancelling, or fading either way)
} sc_vcancel;

static inline void sc_vcancel_init(sc_vcancel *v)
{
    sc_svf_design(&v->k, SC_VC_LP_G, SC_VC_LP_K); v->s = (sc_svf){0, 0}; sc_ramp_set(&v->mix, 0); v->want = v->on = 0;
}
SC_AI void sc_vcancel_set(sc_vcancel *v, int on)   // fades in or out (from where it is)
{
    on = on != 0;
    if (on == v->want) return;
    v->want = (uint8_t)on;
    if (on && !v->on) { v->on = 1; v->s = (sc_svf){0, 0}; }
    sc_ramp_to(&v->mix, on ? SC_Q15_ONE : 0, SC_VC_FADE);
}
SC_AI void sc_vcancel_panic(sc_vcancel *v) { v->want = v->on = 0; sc_ramp_set(&v->mix, 0); v->s = (sc_svf){0, 0}; }
// One frame, l and r in 24-bit scale: the mono fold in the same scale
SC_AI int32_t sc_vcancel_fold(sc_vcancel *v, int32_t l, int32_t r)
{
    const int32_t mid = (l + r) >> 1;
    if (!v->on) return mid;                    // off: the plain fold, bit-exact
    int32_t bp;
    const int32_t low = sc_svf_tick(&v->k, &v->s, mid, &bp), cancel = ((l - r) >> 1) + low;
    const int32_t y = mid + sc_mul32_q15(cancel - mid, sc_ramp_next(&v->mix));
    if (!v->want && sc_ramp_done(&v->mix)) { v->on = 0; v->s = (sc_svf){0, 0}; }   // faded back: the filter rests
    return y;
}
#endif
