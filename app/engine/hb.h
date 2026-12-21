// SPDX-License-Identifier: MPL-2.0
// Shared 2:1 half-band pair for the 22.05 kHz effects (the Space Echo's tape, the spring tank): one 31-tap
// half-band (Kaiser 7.0, flat to 7.5 kHz, -52 dB past 14 kHz) decimating the 44.1 kHz send and the same taps
// interpolating the 22.05 kHz return. 32-bit only, no state outside the struct. Per output sample: push the
// input; on phase 0 take h->next; on phase 1 run one effect sample on sc_hb2_down and hand it to sc_hb2_up.
#ifndef SC_HB_H
#define SC_HB_H
#include <stdint.h>
#include "fx.h"

#define SC_HB_PAIRS 8u     // odd-tap pairs from the centre out (fx_tab.c: sc_hb_tab, Q15, the centre 0.5)
#define SC_HB_LAT   31u    // output samples from the input to the return (decimate + interpolate)
extern const int16_t sc_hb_tab[SC_HB_PAIRS];

typedef struct {
    int16_t x[2 * 32];     // in: the last 31 inputs, mirrored (x[i] == x[i + 32])
    int16_t u[2 * 16];     // out: the last 16 effect samples, mirrored
    uint8_t xw, uw, phase; // write places; 0: the pair's first sample next
    int16_t next;          // the pair's second output, sent next sample
} sc_hb2;

static inline void sc_hb2_reset(sc_hb2 *h)
{
    for (uint32_t i = 0; i < 64u; i++) h->x[i] = 0;
    for (uint32_t i = 0; i < 32u; i++) h->u[i] = 0;
    h->xw = h->uw = h->phase = 0; h->next = 0;
}
static inline void sc_hb2_in(sc_hb2 *h, int16_t in)
{
    h->x[h->xw] = h->x[h->xw + 32u] = in; h->xw = (uint8_t)((h->xw + 1u) & 31u);
}
// The decimated sample (phase 1 only), rounded to the int16 scale (|y| < 2^16 before the caller's clamp).
static inline int32_t sc_hb2_down(const sc_hb2 *h)
{
    const int16_t *p = &h->x[h->xw + 1u];                 // the last 31 inputs, oldest first
    int32_t acc = 16384 * p[15];
    for (uint32_t j = 0; j < SC_HB_PAIRS; j++) acc += sc_hb_tab[j] * (p[14 - 2 * j] + p[16 + 2 * j]);
    return (acc + 16384) >> 15;
}
// One effect sample in; returns this output sample (the pair's first) and leaves the second in h->next.
static inline int16_t sc_hb2_up(sc_hb2 *h, int16_t y)
{
    h->u[h->uw] = h->u[h->uw + 16u] = y; h->uw = (uint8_t)((h->uw + 1u) & 15u);
    const int16_t *q = &h->u[h->uw];                      // the last 16 effect samples, oldest first
    int32_t acc = 0;
    for (uint32_t j = 0; j < SC_HB_PAIRS; j++) acc += sc_hb_tab[j] * (q[7 - j] + q[8 + j]);
    h->next = sc_sat16((acc + 8192) >> 14); h->phase = 0;
    return q[7];
}
#endif
