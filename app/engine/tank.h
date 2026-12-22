// SPDX-License-Identifier: MPL-2.0
// The RE-201's three-spring tank (Bass Something 2's bs2_se.c, MPL-2.0, ported 1:1; CREDITS.md), one engine for two
// instances: the Space Echo's own (beside its tape, echo.h) and the reverb's SPRING type (reverb.h, on its lines).
// Each spring a loop of 832 / 849 / 870 samples at half rate (37.7 .. 39.5 ms), heard first at 7 / 12 / 16 ms and then
// each time round; two stretched all-passes in each loop and a chain of twelve before smear every pass into the
// spring's chirp (Valimaki, Parker and Abel 2010), a one-pole in each loop its damping and a 400 Hz low cut, band
// passes in and out (500 Hz .. 2 kHz, measured). Run at half the rate: a pair's average in, straight lines between its
// outputs. Its voicing (dispersion, round-trip gain, output tone) per instance; levels in int16 units.
#ifndef SC_TANK_H
#define SC_TANK_H
#include <stdint.h>
#include "fmath.h"

#define SC_TANK_FS      22050.0f  // its own rate: all it says is under 2 kHz, so half
#define SC_TANK_SPRINGS 3u
#define SC_TANK_LEN     880u      // a spring's loop at most (half-rate samples)
#define SC_TANK_FLOATS  (SC_TANK_SPRINGS * SC_TANK_LEN)   // its lines (10,560 B)
#define SC_TANK_AP      12u       // the stretched all-passes before the springs
#define SC_TANK_A       0.6f      // their coefficient (and the loops'), as modelled
#define SC_TANK_G       1.059f    // a round trip's gain, as modelled (0.912 at 1 kHz with the loop's filters: 2.9 s)
#define SC_TANK_DAMP    0.5775f   // the loops' damping, a one-pole's step (3 kHz)
#define SC_TANK_LOW_HZ  400.0f    // and their low cut
#define SC_TANK_TONE_HZ 1600.0f   // the output band's top, as modelled
#define SC_TANK_GAIN    1.9f      // full level (REVERB VOLUME 127's)
#define SC_TANK_IDLE    176400u   // asleep 4 s after its input stops (its tail out)

typedef struct {
    float   *l;                   // its lines (SC_TANK_FLOATS; 0: none)
    float    a, g;                // dispersion, round-trip gain
    float    ap[SC_TANK_AP], lap[SC_TANK_SPRINGS][2], damp[SC_TANK_SPRINGS], low[SC_TANK_SPRINGS], lowx[SC_TANK_SPRINGS];
    float    x0, y0;              // the pair: its first input, the last output
    sc_bq    hp, lp, ohp, olp;    // the band passes in and out
    uint32_t w, odd;
} sc_tank;

void  sc_tank_init(sc_tank *t, float *lines);                   // as modelled; states and lines cleared
void  sc_tank_voice(sc_tank *t, float a, float g, float tone_hz);   // the voicing (between FX jobs)
void  sc_tank_clear(sc_tank *t);                                // states and lines to 0 (RAM code)
float sc_tank_next(sc_tank *t, float x);                        // a sample in, a sample out (RAM code)
#endif
