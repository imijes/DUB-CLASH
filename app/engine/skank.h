// SPDX-License-Identifier: MPL-2.0
// The skank / bubble organ: a compact tonewheel-style voice layered with the groove. Each tone is two drawbars
// (8' fundamental + 4' octave at half level, one shared phase: no drift, no beating) on an attack/decay chop
// (shared ramp: a retrigger starts from the level now, no jump). Lane 0, the skank: a three-note chord stab, opened
// by a brighter one-pole low-pass (fx.h). Lane 1, the bubble: one low note, shorter and darker. A level ramp sits
// after the filters. Headroom: chord <= -9 dBFS, bubble <= -12.5 dBFS (under the soft clip with the groove). No heap or logging; 32-bit only.
#ifndef SC_SKANK_H
#define SC_SKANK_H
#include <stdint.h>
#include "ramp.h"
#include "osc.h"
#include "fx.h"
#define SC_SKANK_NOTES   3u
#define SC_SKANK_TONES   (SC_SKANK_NOTES + 1u)   // the chord's notes, then the bubble
#define SC_SKANK_PEAK    2600        // per chord note at full velocity: 3 x 1.5 x 2600 = 11700 (-9 dBFS)
#define SC_BUBBLE_PEAK   5200        // the bubble note: 1.5 x 5200 = 7800 (-12.5 dBFS)
#define SC_SKANK_ATTACK  96u         // samples (~2 ms): no click, still a chop
#define SC_SKANK_DECAY   3072u       // samples (~70 ms) to silence: the staccato skank
#define SC_BUBBLE_DECAY  1536u       // samples (~35 ms)
#define SC_SKANK_LP      9000        // Q15 one-pole: ~2.4 kHz at 44.1 kHz
#define SC_BUBBLE_LP     4400        // ~1 kHz: rounder, under the skank
enum { SC_SKANK_LANE, SC_BUBBLE_LANE, SC_SKANK_LANES };
enum { SC_TONE_IDLE, SC_TONE_ATK, SC_TONE_DEC };
typedef struct { uint32_t phase, inc; sc_ramp env; int16_t peak; uint16_t decay; uint8_t stage; } sc_organ_tone;
typedef struct {
    sc_organ_tone tone[SC_SKANK_TONES];
    sc_lp1   f[SC_SKANK_LANES];
    int16_t  cut[SC_SKANK_LANES];    // low-pass coefficients (Q15)
    sc_ramp  level;                  // CC 112 (ramped); default unity
    uint32_t hits[SC_SKANK_LANES];   // stabs / bubble notes started
    const uint32_t *tab;             // the synth's pitch table (osc.h)
} sc_skank;
void sc_skank_init(sc_skank *k, const uint32_t *tab);
void sc_skank_chord(sc_skank *k, const uint8_t *notes, uint8_t vel);   // SC_SKANK_NOTES notes (0: that one rests)
void sc_skank_bubble(sc_skank *k, uint8_t note, uint8_t vel);
void sc_skank_set_level(sc_skank *k, int16_t q15);                     // ramped
void sc_skank_release(sc_skank *k);                                    // a stop: the tones ramp out (SC_RAMP_LEN x 4)
void sc_skank_silence(sc_skank *k);                                    // panic: all tones off at gain 0, now
int  sc_skank_quiet(const sc_skank *k);
void sc_skank_render(sc_skank *k, int32_t *acc, uint32_t n);           // adds into acc (32-bit), n <= SC_BLOCK
#endif
