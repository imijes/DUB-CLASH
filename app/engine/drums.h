// SPDX-License-Identifier: MPL-2.0
// Synthesized dub drums, three lanes, no samples: kick (sine with an exponential pitch drop), rim/snare (high-passed
// noise over a short sine body) and hat (bright high-passed noise). Exponential amplitude decays in Q27; a lane
// stops once its gain is under 1 LSB (no audible step). Noise is a deterministic xorshift. No heap; 32-bit only.
#ifndef SC_DRUMS_H
#define SC_DRUMS_H
#include <stdint.h>
#include "osc.h"
enum { SC_DRUM_KICK, SC_DRUM_SNARE, SC_DRUM_HAT, SC_DRUM_LANES };
typedef struct {
    uint32_t phase, inc, inc_end;   // kick / snare body: sine, its increment falling to inc_end
    int32_t  amp;                   // Q27 gain (Q15 << 12); 0: the lane is silent
    sc_lp1   f;                     // noise high-pass: noise minus its low-pass
} sc_drum;
typedef struct {
    sc_drum  d[SC_DRUM_LANES];
    uint32_t noise;                 // xorshift32 state
    uint32_t inc_kick, inc_kick_end, inc_body;
    uint32_t hits;
} sc_drums;
void sc_drums_init(sc_drums *k, uint32_t rate);   // off-path
void sc_drums_hit(sc_drums *k, uint8_t lane, uint8_t vel);   // lane >= SC_DRUM_LANES or vel 0: nothing
void sc_drums_silence(sc_drums *k);
int  sc_drums_quiet(const sc_drums *k);
void sc_drums_render(sc_drums *k, int32_t *acc, uint32_t n);   // adds into acc (32-bit), n <= SC_BLOCK
#endif
