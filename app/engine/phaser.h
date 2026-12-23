// SPDX-License-Identifier: MPL-2.0
// Stage C: the phaser, a bus insert after the sweep. Six first-order allpasses (fx.h sc_ap1, one shared coefficient
// swept by a triangle LFO, ~200 Hz .. 2 kHz), tapped after stage 4 or 6 (a ramped crossfade between the two taps,
// so a stage change never clicks), mixed 50/50 with the input at full depth (the notches). CC 95 depth (0: bypassed,
// bit-exact), CC 94 rate (0.05 .. 6.4 Hz), CC 93 stages (< 64: 4, else 6). No heap or logging; 32-bit only.
#ifndef SC_PHASER_H
#define SC_PHASER_H
#include <stdint.h>
#include "fx.h"
#include "ramp.h"
#define SC_PHASER_STAGES 6u
#define SC_PHASER_C_LO  (-3981)    // Q12 allpass coefficient at ~200 Hz (44.1 kHz)
#define SC_PHASER_C_HI  (-3068)    // ... at ~2 kHz
enum { SC_CC_PHASER_STAGES = 93, SC_CC_PHASER_RATE = 94, SC_CC_PHASER_DEPTH = 95, SC_CC_PHASER_FB = 52 };   // 52: FEEDBACK 0 .. 0.75
typedef struct {
    sc_ap1   ap[SC_PHASER_STAGES];
    uint32_t lfo, lfo_inc, base;   // base: the LFO increment for 0.05 Hz at this rate
    sc_ramp  depth, tap;           // depth Q15; tap: 0 the 4-stage tap .. Q15 one the 6-stage tap
    int32_t  fb, fy;               // feedback Q15 (0: none, as before), the last wet fed back
    uint8_t  six, on;              // six: the 6-stage tap asked; on: ran last block (states live)
    uint32_t blocks;               // blocks processed (not bypassed)
} sc_phaser;
void sc_phaser_init(sc_phaser *p, uint32_t rate);
void sc_phaser_set_depth(sc_phaser *p, uint8_t v);
void sc_phaser_set_rate(sc_phaser *p, uint8_t v);
void sc_phaser_set_stages(sc_phaser *p, uint8_t v);
void sc_phaser_set_fb(sc_phaser *p, uint8_t v);
void sc_phaser_panic(sc_phaser *p);   // depth to 0 now, states cleared
int  sc_phaser_cc(sc_phaser *p, uint8_t cc, uint8_t v);   // 1 if it was one of its CCs
void sc_phaser_process(sc_phaser *p, int32_t *acc, uint32_t n);   // in place on the bus sum
#endif
