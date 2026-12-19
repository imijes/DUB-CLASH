// SPDX-License-Identifier: MPL-2.0
// The shared chop envelope: a tone struck from the level now (a retrigger cannot click), a ramped attack to its
// peak, then a ramped decay to silence. The organ / keys (skank.h) and the guitar (guitar.h) use it. 32-bit, no heap.
#ifndef SC_CHOP_H
#define SC_CHOP_H
#include <stdint.h>
#include "ramp.h"
enum { SC_TONE_IDLE, SC_TONE_ATK, SC_TONE_DEC };
typedef struct { uint32_t phase, inc; sc_ramp env; int16_t peak; uint16_t decay; uint8_t stage, oct; } sc_chop_tone;   // oct: a voice's own use
static inline void sc_chop_strike(sc_chop_tone *t, uint32_t inc, uint8_t vel, int16_t peak, uint16_t attack, uint16_t decay)
{
    t->inc = inc;                                    // phase kept: a re-strike at a new pitch cannot click
    t->peak = (int16_t)(((int32_t)vel * peak) / 127); t->decay = decay;
    sc_ramp_to(&t->env, t->peak, attack);
    t->stage = SC_TONE_ATK;
}
static inline int16_t sc_chop_env(sc_chop_tone *t)   // the gain this sample; steps the stage
{
    int16_t g = sc_ramp_next(&t->env);
    if (sc_ramp_done(&t->env)) {
        if (t->stage == SC_TONE_ATK) { sc_ramp_to(&t->env, 0, t->decay); t->stage = SC_TONE_DEC; }
        else t->stage = SC_TONE_IDLE;                // decayed to 0
    }
    return g;
}
static inline void sc_chop_release(sc_chop_tone *t, uint16_t len) { if (t->stage != SC_TONE_IDLE) { sc_ramp_to(&t->env, 0, len); t->stage = SC_TONE_DEC; } }
static inline void sc_chop_silence(sc_chop_tone *t) { sc_ramp_set(&t->env, 0); t->stage = SC_TONE_IDLE; }
#endif
