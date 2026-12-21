// SPDX-License-Identifier: MPL-2.0
// The skank / bubble organ: a compact tonewheel-style voice layered with the groove. Each tone is two drawbars
// (8' fundamental + 4' octave at half level, one shared phase: no drift, no beating) on an attack/decay chop
// (shared ramp: a retrigger starts from the level now, no jump). Lane 0, the skank: a three-note chord stab, opened
// by a brighter one-pole low-pass (fx.h). Lane 1, the bubble: one low note, shorter and darker. Lane 2, the keys: a
// piano chop, a three-note stab an octave over the organ (fundamental + the octave at a quarter, a near-instant
// hammer attack, a longer ring, an open low-pass) comping between the organ's stabs. Level ramps sit after the
// filters: CC 112 the organ (lanes 0-1), CC 113 the keys. Headroom: chord <= -5 dBFS, bubble <= -9 dBFS, keys
// <= -13 dBFS (none coincide with the kick; under the soft clip with the groove). No heap or logging; 32-bit only.
#ifndef SC_SKANK_H
#define SC_SKANK_H
#include <stdint.h>
#include "ramp.h"
#include "osc.h"
#include "fx.h"
#include "chop.h"
#define SC_SKANK_NOTES   3u
#define SC_KEYS_TONE     (SC_SKANK_NOTES + 1u)   // the first keys tone
#define SC_SKANK_TONES   (2u * SC_SKANK_NOTES + 1u)   // the chord's notes, the bubble, the keys' notes
#define SC_SKANK_PEAK    4100        // per chord note at full velocity: 3 x 1.5 x 4100 = 18450 (-5 dBFS; +4 dB, Slice 6c)
#define SC_BUBBLE_PEAK   7800        // the bubble note: 1.5 x 7800 = 11700 (-9 dBFS; +3.5 dB, Slice 6c)
#define SC_KEYS_PEAK     1950        // per keys note: 3 x 1.25 x 1950 = 7312 (-13 dBFS)
#define SC_SKANK_ATTACK  96u         // samples (~2 ms): no click, still a chop
#define SC_SKANK_DECAY   3072u       // samples (~70 ms) to silence: the staccato skank
#define SC_BUBBLE_DECAY  1536u       // samples (~35 ms)
#define SC_KEYS_ATTACK   24u         // samples (~0.5 ms): the hammer, ramped (no click)
#define SC_KEYS_DECAY    6144u       // samples (~140 ms): rings past the organ's chop
#define SC_SKANK_LP      9000        // Q15 one-pole: ~2.4 kHz at 44.1 kHz
#define SC_BUBBLE_LP     4400        // ~1 kHz: rounder, under the skank
#define SC_KEYS_LP       16000       // ~5 kHz: brighter than the organ
enum { SC_SKANK_LANE, SC_BUBBLE_LANE, SC_KEYS_LANE, SC_SKANK_LANES };
typedef sc_chop_tone sc_organ_tone;   // chop.h; oct: the octave partial's shift (organ 1: half, keys 2: a quarter)
typedef struct {
    sc_organ_tone tone[SC_SKANK_TONES];
    sc_lp1   f[SC_SKANK_LANES];
    int16_t  cut[SC_SKANK_LANES];    // low-pass coefficients (Q15)
    sc_ramp  level, keys;            // CC 112 the organ, CC 113 the keys (ramped); default unity
    uint32_t hits[SC_SKANK_LANES];   // stabs / bubble notes started
    const uint32_t *tab;             // the synth's pitch table (osc.h)
} sc_skank;
void sc_skank_init(sc_skank *k, const uint32_t *tab);
void sc_skank_chord(sc_skank *k, const uint8_t *notes, uint8_t vel);   // SC_SKANK_NOTES notes (0: that one rests)
void sc_skank_bubble(sc_skank *k, uint8_t note, uint8_t vel);
void sc_skank_keys(sc_skank *k, const uint8_t *notes, uint8_t vel);    // the keys' stab: SC_SKANK_NOTES notes (0 rests)
void sc_skank_set_level(sc_skank *k, int16_t q15);                     // the organ, ramped
void sc_skank_set_keys(sc_skank *k, int16_t q15);                      // the keys, ramped
void sc_skank_release(sc_skank *k);                                    // a stop: the tones ramp out (SC_RAMP_LEN x 4)
void sc_skank_silence(sc_skank *k);                                    // panic: all tones off at gain 0, now
SC_AI int sc_skank_quiet(const sc_skank *k)   // inline: the render (RAM, hot.h) and the groove (XIP) both ask
{
    for (uint32_t t = 0; t < SC_SKANK_TONES; t++) if (k->tone[t].stage != SC_TONE_IDLE) return 0;
    for (uint32_t l = 0; l < SC_SKANK_LANES; l++) if (k->f[l].y) return 0;
    return 1;                                    // and the low-passes settled (exactly 0: no dead band)
}
void sc_skank_render(sc_skank *k, int32_t *acc, uint32_t n);           // adds into acc (32-bit), n <= SC_BLOCK
#endif
