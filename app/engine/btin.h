// SPDX-License-Identifier: MPL-2.0
// Bluetooth audio in (A2DP sink seam): a single-writer / single-reader ring of interleaved stereo int16 frames.
// The writer is the platform's stream task (pairing, stream setup and saves all stay there, never in the render);
// the reader is the engine render, which folds each frame to mono (32-bit, saturated) and adds it into the dry
// block at -6 dB nominal. An empty ring holds the last
// sample and fades it out over SC_BTIN_FADE frames (no click), then fades back in once half the ring is buffered
// again (prefill = the drift servo's fill target: the writer's jitter cushion, symmetric headroom for either clock
// running fast, and no pitch slew after a resume). The source's clock drift is corrected on this side (asrc.h): the
// mono fold is played at 1 + trim through a 16-tap fractional-delay lowpass, trim servoed to the ring's fill, so a
// 44.1 kHz stream never needs a 48 kHz path or a writer-side resampler. A panic
// (CC 120) ramps the gain to 0 and drops what is buffered; the gain reopens with the engine master after the hold.
// The caller's buffer: 2 * frames int16, frames a power of two. No heap, logging, waits or store writes.
#ifndef SC_BTIN_H
#define SC_BTIN_H
#include <stdint.h>
#include "ramp.h"
#include "asrc.h"
#include "vcancel.h"
#define SC_BTIN_Q15  16384          // nominal level -6 dB: headroom under the synth, the sfx and the FX returns
#define SC_BTIN_FADE SC_RAMP_LEN    // frames: the underrun fade-out / recovery fade-in
typedef struct {
    int16_t *buf;                   // interleaved L, R
    uint32_t mask;                  // frames - 1
    volatile uint32_t wr;           // writer only (free running), as evq.h: one 32-bit store publishes
    volatile uint32_t rd;           // reader only (free running)
    uint32_t overruns;              // writer only: frames dropped on a full ring
    sc_ramp  gain, duck, fade;      // level (panic), auto-duck ceiling, underrun fade
    int16_t  last;                  // the last mono sample read: held through an underrun fade
    uint8_t  starved;               // reader: in an underrun now
    uint32_t prefill;               // frames buffered before a starved reader resumes: frames / 2 (the servo's target)
    sc_asrc  src;                   // reader: drift correction (history, phase, trim)
    sc_vcancel vc;                  // reader: B6 vocal cancel in the mono fold (vcancel.h); off by default
    uint32_t underruns;             // reader: underrun events (not frames)
    uint32_t hush;                  // reader: samples in a row the stream read below SC_BTIN_HUSH_LSB (a paused phone's
                                    // silent frames run clean but play nothing; saturating)
} sc_btin;
#define SC_BTIN_HUSH_LSB 8          // |mono| below this: silence (about -72 dBFS)

#define SC_BTIN_HOLD_LEN 4096u   // samples (~93 ms): a drop's fade out, and the duck's way back up
#define SC_BTIN_DUCK_IN (SC_RAMP_LEN * 4u)   // ~6 ms: down into a scrub
int  sc_btin_init(sc_btin *b, int16_t *buf, uint32_t frames);    // 0 on a bad buffer (NULL, frames not pow2 >= 2)
uint32_t sc_btin_write(sc_btin *b, const int16_t *lr, uint32_t n); // writer: n frames; returns frames taken
uint32_t sc_btin_avail(const sc_btin *b);                          // frames buffered (either side; a snapshot)
// reader (the audio thread):
void sc_btin_mix(sc_btin *b, int16_t *dry, uint32_t n, uint32_t *clips);   // adds n mono samples into dry
enum { SC_BTIN_OPEN, SC_BTIN_HOLD = 2, SC_BTIN_SCRUB };
void sc_btin_duck(sc_btin *b, int on);      // per block: 0 open; 2 held silent (Clash mode's stream dropped),
                                            // faded over SC_BTIN_HOLD_LEN; 3 scrubbed (a REWIND hold, scrub.h SC_SCRUB_DUCK_Q15)
void sc_btin_rate(sc_btin *b, uint32_t hz);  // the stream's rate (44100, 48000: read down to ours by the ASRC)
void sc_btin_panic(sc_btin *b);             // gain ramps to 0, the read position jumps to the write position
void sc_btin_open(sc_btin *b);              // the engine's hold is over: gain ramps back to nominal
static inline int sc_btin_quiet(const sc_btin *b) { return sc_ramp_done(&b->fade) && !sc_ramp_gain(&b->fade); }
#endif
