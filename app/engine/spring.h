// SPDX-License-Identifier: MPL-2.0
// Stage B2: the spring tank after the Space Echo. Three springs at 22.05 kHz (hb.h's half-bands in and out), each a
// loop of int16 delay (one 1024-sample pool line, 46 ms) through a dispersion chain of SC_SPRING_AP stretched
// first-order all-passes (H = (a + z^-2) / (1 + a z^-2): the group delay rises toward fs/4, so the highs arrive
// later and every trip chirps more), a damping low-pass, and the decay's loop gain (magnitude-truncated, so a silent
// loop runs down to exact zeros); the record is bounded by fx.h's tanh. Fed from its own send (the dry block through
// the spring's HPF, engine.c: parallel to the Space Echo) through the spring send and an input low cut; the three taps summed (1/3) through an output tone. Two parameter
// sets: DARK (45 / 39 / 33 ms, a = 0.70, 5 kHz damping, 2.8 kHz tone, 120 Hz low cut) and BRIGHT (32 / 28 / 25 ms,
// a = 0.55, 8 kHz, 5 kHz, 200 Hz). DECAY: RT60 0.4 .. 3.5 s (exponential over 0..127, a 17-point table per spring).
// Original work from published descriptions (CREDITS.md); 32-bit fixed point, no heap, no calls out.
// Release (JUDGE / ABORT): nothing to let go, the tail rings. Panic: send 0, the tank cleared at once (3,072 stores).
// Settling (its input 0): once every spring stays within 2 LSB for a whole line, the tank is cleared to exact zeros;
// failing that (a fixed-point limit cycle), after 5 s of no input (past 1.4 RT60 at the longest DECAY) the output
// fades out over 10 ms and the tank is cleared. Settled with no send: exact zeros, asleep. sc_spring_silent is the
// engine's quiet (a safe boundary for flash writes): no spring tail. io: the echo's return in, the spring added.
#ifndef SC_SPRING_H
#define SC_SPRING_H
#include <stdint.h>
#include "delay.h"
#include "fx.h"
#include "hb.h"
#include "ramp.h"

#define SC_SPRING_N      3u        // springs
#define SC_SPRING_LINE   1024u     // samples per spring's line (22.05 kHz, power of two)
#define SC_SPRING_LEN    (SC_SPRING_N * SC_SPRING_LINE)   // the pool buffer, int16 samples (6 KiB)
#define SC_SPRING_AP     8u        // stretched all-passes per spring
#define SC_SPRING_RAMP   441u      // samples (44.1 kHz): 10 ms (send)
#define SC_SPRING_XF     220u      // tape samples: 10 ms (a set change's fade out)
#define SC_SPRING_SMALL  2         // |sample| <= this for a whole line: settled (cleared to exact zeros)
#define SC_SPRING_SETTLE (SC_SPRING_LINE + 64u)   // tape samples of that before it settles
#define SC_SPRING_RING   110250u   // tape samples (5 s) of no input before a tail is faded and cleared regardless
enum { SC_SPRING_DARK, SC_SPRING_BRIGHT, SC_SPRING_NSET };

// One-shot channel CCs (engine.c clash_cc), after the echo's 26-31 and 85 (88 left alone: high-res velocity):
// 86 SPACE (the macro: spring send, decay, echo tone together), 87 spring send, 89 DECAY, 90 set (< 64 DARK).
enum { SC_CC_SPACE = 86, SC_CC_SPRING_SEND = 87, SC_CC_SPRING_DECAY = 89, SC_CC_SPRING_SET = 90 };

typedef struct {
    sc_delay line[SC_SPRING_N];    // the springs (22.05 kHz), one pool line each
    int16_t  apx[SC_SPRING_N][SC_SPRING_AP][2], apy[SC_SPRING_N][SC_SPRING_AP][2];   // the all-passes' x, y two back
    sc_lp1   damp[SC_SPRING_N];    // the damping low-pass in each loop
    sc_hb2   hb;                   // the half-bands in and out
    sc_ramp  send;                 // Q15, per output sample
    sc_ramp  gate;                 // Q15, per tape sample: the output's fade for a set change
    int32_t  hp_z, lp_z;           // the input low cut, the output tone (Q8 state)
    int16_t  g[SC_SPRING_N];       // the loop gains (Q15) from DECAY
    int16_t  send_set;
    uint8_t  set, pend, decay, asleep, settled, ph, flush;   // flush: tape samples faded to 0 (the filters run out)   // pend: the set to clear to (SC_SPRING_NSET: none); ph: the all-passes' phase
    uint32_t quiet, calm;          // tape samples in a row with input 0; of those, with every spring within SC_SPRING_SMALL
} sc_spring;

int  sc_spring_init(sc_spring *s, int16_t *buf, uint32_t len, uint32_t cap_bytes);   // 0: len != SC_SPRING_LEN or over the cap
// The dry block and the echo's return (io) in; the spring's return added into io (saturated). Not attached: io kept.
void sc_spring_process(sc_spring *s, const int16_t *dry, int16_t *io, uint32_t n);
void sc_spring_set_send(sc_spring *s, int16_t q15);
void sc_spring_set_decay(sc_spring *s, uint8_t v);   // 0 (0.4 s) .. 127 (3.5 s)
void sc_spring_set_set(sc_spring *s, uint8_t set);   // DARK / BRIGHT: faded out 10 ms, the tank cleared, then the new set
void sc_spring_panic(sc_spring *s);                  // send 0 now, the tank cleared, asleep
int  sc_spring_cc(sc_spring *s, uint8_t cc, uint8_t v);   // 87, 89, 90 (SPACE is the engine's: it reaches the echo too)
// The SPACE macro's map, v 0..127: the spring send 0 .. 0.78, DECAY 32 .. 127, the echo's tone 64 .. 33 (darker)
SC_AI int16_t sc_space_send(uint8_t v)  { return (int16_t)((v & 127u) * 200u); }
SC_AI uint8_t sc_space_decay(uint8_t v) { return (uint8_t)(32u + (v & 127u) * 3u / 4u); }
SC_AI uint8_t sc_space_tone(uint8_t v)  { return (uint8_t)(64u - (v & 127u) / 4u); }
SC_AI int sc_spring_idle(const sc_spring *s) { return s->asleep; }
SC_AI int sc_spring_silent(const sc_spring *s) { return !s->line[0].buf || s->asleep || s->settled; }
uint32_t sc_spring_delay(const sc_spring *s, uint32_t i);   // spring i's line delay (tape samples), for the tests
#endif
