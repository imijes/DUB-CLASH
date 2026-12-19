// SPDX-License-Identifier: MPL-2.0
// Synthesized dub drums and percussion, six lanes, no samples, one table-driven lane voice: a sine body (its
// increment falling exponentially to an end) and/or high-passed noise, on an exponential amplitude decay in Q27.
// Kick (sine, pitch drop), rim/snare (noise over a short body), hat (bright noise), shaker (softer, shorter noise),
// woodblock (a high, very short sine tick) and timbale (a ringing body with some noise; tunable for the fills).
// A lane stops once its Q15 gain is 0 (no audible step). Noise is a deterministic xorshift. No heap; 32-bit.
#ifndef SC_DRUMS_H
#define SC_DRUMS_H
#include <stdint.h>
#include "osc.h"
#include "voice_bus.h"              // SC_BLOCK
enum { SC_DRUM_KICK, SC_DRUM_SNARE, SC_DRUM_HAT, SC_DRUM_SHAKER, SC_DRUM_BLOCK, SC_DRUM_TIMBALE, SC_DRUM_LANES };
#define SC_DRUM_FILL_PITCHES 4u     // timbale fill tunings, high to low
#define SC_DRUM_CHOKE_SHIFT  6u     // a choke's decay: time constant 64 samples (~1.5 ms), smooth, no click
typedef struct {
    uint32_t phase, inc, inc_end;   // the sine body: its increment, falling to inc_end
    int32_t  amp;                   // Q27 gain (Q15 << 12); 0: the lane is silent
    uint8_t  shift;                 // its decay: time constant 2^shift samples (a choke shortens it)
    sc_lp1   f;                     // noise high-pass: noise minus its low-pass
} sc_drum;
typedef struct {
    sc_drum  d[SC_DRUM_LANES];
    uint32_t noise;                 // xorshift32 state
    uint32_t inc0[SC_DRUM_LANES], inc1[SC_DRUM_LANES];   // per lane: the body's start and end increments
    uint32_t fill[SC_DRUM_FILL_PITCHES];                 // timbale start increments for the fills
    uint32_t hits;
} sc_drums;
void sc_drums_init(sc_drums *k, uint32_t rate);   // off-path
void sc_drums_hit(sc_drums *k, uint8_t lane, uint8_t vel);   // lane >= SC_DRUM_LANES or vel 0: nothing
void sc_drums_fill(sc_drums *k, uint8_t pitch, uint8_t vel); // a timbale at fill tuning pitch (clamped), vel 0: nothing
void sc_drums_choke(sc_drums *k);                            // the ringing lanes die fast (a stop), no click
void sc_drums_silence(sc_drums *k);
int  sc_drums_quiet(const sc_drums *k);
void sc_drums_render(sc_drums *k, int32_t *acc, uint32_t n);   // adds into acc (32-bit), n <= SC_BLOCK
#endif
