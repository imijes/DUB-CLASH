// SPDX-License-Identifier: MPL-2.0
// The guitar chop: the groove's compact skank / stuck-line guitar. The chop: a three-note PolyBLEP-saw stab with a
// pick scratch (a deterministic noise burst) on a fast, staccato chop envelope (chop.h); the stuck line: one muted
// picked note, shorter. Both through a one-pole high-pass (the body cut: thin, out of the bass and the organ's
// way) and a one-pole low-pass (fx.h), one chain for both, then a level ramp (CC 115). Headroom: chop <= -17 dBFS, line <= -22 dBFS
// before the groove level. Gated by the groove: start, stop (choked in SC_RAMP_LEN x 4), panic (silence). No heap
// or logging; 32-bit only.
#ifndef SC_GUITAR_H
#define SC_GUITAR_H
#include <stdint.h>
#include "chop.h"
#include "osc.h"
#include "fx.h"
#define SC_GUITAR_NOTES   3u
#define SC_GUITAR_SCRATCH SC_GUITAR_NOTES          // the pick scratch's tone
#define SC_GUITAR_LINE    (SC_GUITAR_NOTES + 1u)   // the stuck line's tone
#define SC_GUITAR_TONES   (SC_GUITAR_NOTES + 2u)
#define SC_GUITAR_PEAK    2000      // per chop note: the band-passed sum of 3 x 2000 + scratch 1000 peaks <= 4600 (-17 dBFS)
#define SC_GUITAR_SCR_PEAK 1000
#define SC_LINE_PEAK      1800      // band-passed: <= 2600 (-22 dBFS), the high-pass overshoots the saw edge
#define SC_GUITAR_ATTACK  16u       // samples (~0.4 ms): the pick, ramped (no click)
#define SC_GUITAR_DECAY   1700u     // samples (~39 ms): the muted chop
#define SC_GUITAR_SCR_DECAY 320u    // samples (~7 ms)
#define SC_LINE_DECAY     2400u     // samples (~54 ms): palm-muted
#define SC_GUITAR_HP      3000      // Q15 one-pole subtracted: ~650 Hz high-pass
#define SC_GUITAR_LP      14000     // ~4 kHz
enum { SC_GTR_CHOP, SC_GTR_LINE, SC_GTR_LANES };
typedef struct {
    sc_chop_tone tone[SC_GUITAR_TONES];
    sc_lp1   hp, lp;
    sc_ramp  level;                  // CC 115 (ramped); default unity
    uint32_t rng;                    // the scratch's noise (LCG: deterministic)
    uint32_t hits[SC_GTR_LANES];
    const uint32_t *tab;
} sc_guitar;
void sc_guitar_init(sc_guitar *g, const uint32_t *tab);
void sc_guitar_chop(sc_guitar *g, const uint8_t *notes, uint8_t vel);   // SC_GUITAR_NOTES notes (0: that one rests)
void sc_guitar_line(sc_guitar *g, uint8_t note, uint8_t vel);
void sc_guitar_set_level(sc_guitar *g, int16_t q15);
void sc_guitar_release(sc_guitar *g);    // a groove stop: choked in SC_RAMP_LEN x 4
void sc_guitar_silence(sc_guitar *g);    // panic: off at gain 0, filters cleared, now
int  sc_guitar_quiet(const sc_guitar *g);
void sc_guitar_render(sc_guitar *g, int32_t *acc, uint32_t n);   // adds into acc (32-bit)
#endif
