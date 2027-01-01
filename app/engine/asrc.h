// SPDX-License-Identifier: MPL-2.0
// Reader-side clock-drift correction (asynchronous rate trim) for a buffered mono stream: the A2DP source's clock
// and the FM-1's audio clock never agree exactly (crystals: tens of ppm, up to ±1000 ppm tolerated here). The reader
// plays the stream at 1 + trim input samples per output sample, through a 16-tap x 32-phase windowed-sinc
// fractional-delay lowpass (asrc_fir.h: DUB CLASH's own table, 1,056 B in flash), linearly interpolated between
// phases. A low-bandwidth occupancy servo sets trim from the ring's fill once per block: a P term (full trim at
// `span` frames off target) behind a one-pole low-pass (~0.75 s at 32-sample blocks), so the loop settles in tens of
// seconds and SBC packet bursts do not wobble the pitch. DC passes bit-exactly on every phase (rows sum to 32768),
// and with trim 0 at phase 0 it costs one 16-tap dot product. 32-bit integer math only (no 64-bit multiply beside
// a load, no float). No heap, logging, waits or store writes.
#ifndef SC_ASRC_H
#define SC_ASRC_H
#include <stdint.h>
#define SC_ASRC_TAPS      16u
#define SC_ASRC_TRIM_MAX  5153960       // Q32 per output: 1200 ppm (margin over the ±1000 ppm tolerated)
#define SC_ASRC_48K       379827040u   // Q32 extra input per output, 48 kHz read at 44.1: 3900 / 44100 (a TV's stream)
#define SC_ASRC_SERVO_LP  10            // servo low-pass shift per block (2^10 blocks ~ 0.74 s at 32 samples)
typedef struct {
    int16_t  hist[2u * SC_ASRC_TAPS];   // mono history, written twice (i and i + 16): a contiguous 16-tap window
    uint32_t pos;                       // next history slot, 0..15 (the window starts here, oldest first)
    uint32_t frac;                      // Q32 phase between taps: delay 7 + frac / 2^32
    int32_t  trim;                      // Q32 rate trim per output (+: consumes faster), the servo's output
    uint32_t base;                      // Q32 extra input per output, the stream's rate over ours (0: 44.1, SC_ASRC_48K)
    int32_t  kp;                        // Q32 trim per frame of fill error: SC_ASRC_TRIM_MAX / span
    uint32_t target;                    // fill target (frames)
} sc_asrc;

void    sc_asrc_init(sc_asrc *a, uint32_t target, uint32_t span);   // span > 0: fill error giving full trim
void    sc_asrc_prime(sc_asrc *a, int16_t x);                         // history all x, phase 0 (a resumed stream)
void    sc_asrc_servo(sc_asrc *a, uint32_t fill);                     // once per block, from the reader's fill
int16_t sc_asrc_out(const sc_asrc *a);                                // the sample at the current phase
static inline void sc_asrc_push(sc_asrc *a, int16_t x)
{
    a->hist[a->pos] = x; a->hist[a->pos + SC_ASRC_TAPS] = x; a->pos = (a->pos + 1u) & (SC_ASRC_TAPS - 1u);
}
// The input samples the next output needs (0, 1 or 2) and the phase it lands on; the caller commits `*frac` once it
// has pushed them (an unmet need leaves the state untouched: the reader starves instead).
static inline uint32_t sc_asrc_need(const sc_asrc *a, uint32_t *frac)
{
    const int32_t st = (int32_t)a->base + a->trim;   // (base < 2^31: at most 48 kHz over 44.1, +9 %)
    uint32_t f = a->frac + (uint32_t)st;
    *frac = f;
    return st >= 0 ? 1u + (f < a->frac) : (f > a->frac ? 0u : 1u);
}
#endif
