// SPDX-License-Identifier: MPL-2.0
// The dub siren (CC 18, the stage's trick). One sine whose pitch falls an octave (a linear glide of the phase increment)
// under a triangle wobble, on a ramped envelope: fired late in a phrase, released at the next downbeat, and cut
// off after SC_SIREN_MAX samples whatever the tempo. A level ramp (CC 114) sits after it. Peak <= -17 dBFS. No heap
// or logging; 32-bit only in the render (the LFO increment is worked out once, at init).
#ifndef SC_SIREN_H
#define SC_SIREN_H
#include <stdint.h>
#include "ramp.h"
#include "osc.h"
#define SC_SIREN_NOTE    81u      // A5 (880 Hz), gliding to A4
#define SC_SIREN_PEAK    4600     // -17 dBFS
#define SC_SIREN_ATTACK  256u     // samples (~6 ms)
#define SC_SIREN_RELEASE 2048u    // samples (~46 ms): the downbeat lets it go
#define SC_SIREN_GLIDE   44100u   // samples: the octave fall (~1 s)
#define SC_SIREN_MAX     88200u   // samples: the longest it holds (~2 s), then releases on its own
#define SC_SIREN_LFO_HZ  6u
#define SC_SIREN_DEPTH   6000     // Q15 wobble depth: about +-3 semitones
enum { SC_SIREN_IDLE, SC_SIREN_ON, SC_SIREN_REL };
typedef struct {
    uint32_t phase, lfo, lfo_inc, base, left, glide;   // base: the phase increment; left: samples it may still hold
    int32_t  dstep;                                    // base's change a sample while glide > 0
    sc_ramp  env, level;                               // level: CC 114 (ramped); default unity
    uint8_t  stage;
    uint32_t hits;
    const uint32_t *tab;
} sc_siren;
void sc_siren_init(sc_siren *s, const uint32_t *tab, uint32_t rate);
void sc_siren_fire(sc_siren *s, uint8_t vel);    // from the level now (a re-fire cannot click)
void sc_siren_release(sc_siren *s);              // a downbeat: SC_SIREN_RELEASE
void sc_siren_stop(sc_siren *s);                 // a stop (all notes off, a clash's end): out in SC_RAMP_LEN x 4
void sc_siren_silence(sc_siren *s);              // panic: off at gain 0, now
void sc_siren_set_level(sc_siren *s, int16_t q15);
int  sc_siren_quiet(const sc_siren *s);
void sc_siren_render(sc_siren *s, int32_t *acc, uint32_t n);   // adds into acc (32-bit)
#endif
