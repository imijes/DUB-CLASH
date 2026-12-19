// SPDX-License-Identifier: MPL-2.0
// Shared delay line over a caller-owned pool buffer (power-of-two length, byte cap enforced at init).
// Used by the dub send and the overdub ring: one tap/write implementation, parameterized by cap.
#ifndef SC_DELAY_H
#define SC_DELAY_H
#include <stdint.h>
#include "ramp.h"
#define SC_DUB_FB_MAX 29491   // Q15 ~0.9: feedback ceiling, keeps the loop gain below 1

typedef struct { int16_t *buf; uint32_t mask, w; } sc_delay;

int sc_delay_init(sc_delay *d, int16_t *buf, uint32_t len, uint32_t cap_bytes);   // 0: bad buf/len or over cap
// delay in samples, clamped to [1, len-1]: 1 is the sample written last
static inline uint32_t sc_delay_clamp(const sc_delay *d, uint32_t t) { return t < 1 ? 1 : t > d->mask ? d->mask : t; }
static inline int16_t  sc_delay_tap(const sc_delay *d, uint32_t t) { return d->buf[(d->w - t) & d->mask]; }
static inline void     sc_delay_write(sc_delay *d, int16_t x) { d->buf[d->w++ & d->mask] = x; }

// Feedback echo: dub send (SC_DUB_SEND_BYTES) and overdub loop (SC_OVERDUB_RING_BYTES) are both this.
typedef struct { sc_delay line; uint32_t time; int16_t fb; sc_ramp send; } sc_dub;

int  sc_dub_init(sc_dub *d, int16_t *buf, uint32_t len, uint32_t cap_bytes);
void sc_dub_set_time(sc_dub *d, uint32_t samples);   // clamped to the line
void sc_dub_set_feedback(sc_dub *d, int16_t q15);    // clamped to [0, SC_DUB_FB_MAX]
void sc_dub_set_send(sc_dub *d, int16_t q15);        // ramped over SC_RAMP_LEN
void sc_dub_process(sc_dub *d, const int16_t *dry, int16_t *wet, uint32_t n);
#endif
