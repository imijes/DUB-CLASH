// SPDX-License-Identifier: MPL-2.0
// Stage B1: the Space Echo on the dub send. One loop of int16 "tape" at 22.05 kHz (the dub send's pool line, a power
// of two: 32768 samples = 1.49 s), one record head, three playback heads. Free running at 1 : 1.91 : 2.88 of head 1
// (the measured ratios of a multi-head tape echo); synced to the tempo at 1 : 2 : 3. Head 1 runs 175 ms (slow) to
// 60 ms (fast), followed as a first-order lag of 0.33 s, so a change bends the pitch. The heads are read linearly
// and summed (1 / heads), through the tape's filters (an 85 Hz low cut, and a high cut that falls with the speed:
// 7.5 kHz fast, 2.5 kHz slow), so each repeat is darker; that sum goes back to the record head through INTENSITY
// (up to 1.1, past unity: fx.h's tanh bounds it) with the send, saturated as tape does (sc_tanh16). In and out: a
// 31-tap half-band (flat to 7.5 kHz, -52 dB past 14 kHz). Original work from published descriptions and measurements
// (CREDITS.md); 32-bit fixed point, no heap, no calls out.
// Controls: PUSH (send to unity in 10 ms, intensity to 1.05 over 150 ms; released, back), HOLD (the tape repeats
// what it holds, sample for sample: the record head copies the longest head's tap, crossfaded in 10 ms), release
// (JUDGE / ABORT: PUSH and HOLD let go, the tails ring), panic (send and intensity to 0 at once, the tape cleared a
// block at a time while the master is shut). At rest (no send, the tape silent) it outputs exact zeros and sleeps.
#ifndef SC_ECHO_H
#define SC_ECHO_H
#include <stdint.h>
#include "delay.h"
#include "fx.h"
#include "hb.h"
#include "ramp.h"

#define SC_ECHO_LAT     SC_HB_LAT // output samples from the send to a head's delay (hb.h: half-bands in and out)
#define SC_ECHO_SLOW_Q8 (3859 * 256)   // head 1 at 175 ms, tape samples (22.05 kHz) in Q8
#define SC_ECHO_FAST_Q8 (1323 * 256)   // head 1 at 60 ms
#define SC_ECHO_FB_ONE  16384     // INTENSITY is Q14: 1.0
#define SC_ECHO_FB_MAX  18022     // 1.1 (past unity: the tanh holds it)
#define SC_ECHO_FB_PUSH 17203     // 1.05
#define SC_ECHO_RAMP    441u      // samples (44.1 kHz): 10 ms (send)
#define SC_ECHO_XF      220u      // tape samples: 10 ms (HOLD's crossfade)
#define SC_ECHO_FB_GLIDE 3307u    // tape samples: 150 ms (PUSH's intensity)
#define SC_ECHO_CLEAR   32u       // tape samples cleared per output sample after a panic
enum { SC_ECHO_FREE, SC_ECHO_D16, SC_ECHO_D8, SC_ECHO_D8D, SC_ECHO_D4, SC_ECHO_D4D, SC_ECHO_D2, SC_ECHO_NSYNC };

// One-shot channel CCs (engine.c clash_cc), after the preamp's 20-25: 26 send, 27 REPEAT RATE (0 slow .. 127 fast),
// 28 INTENSITY (0 .. 1.1), 29 heads (v >> 4: bit 0 head 1, bit 1 head 2, bit 2 head 3; 0 none), 30 PUSH (>= 64
// held), 31 HOLD (>= 64 on), 85 sync (0-15 free, then 1/16 1/8 1/8. 1/4 1/4. 1/2 over the rest).
enum { SC_CC_ECHO_SEND = 26, SC_CC_ECHO_RATE, SC_CC_ECHO_FB, SC_CC_ECHO_HEADS, SC_CC_ECHO_PUSH, SC_CC_ECHO_HOLD };
#define SC_CC_ECHO_SYNC 85

typedef struct {
    sc_delay line;                 // the tape (22.05 kHz)
    sc_hb2   hb;                   // the half-bands in and out (hb.h)
    uint8_t  heads, sync, push, held, clearing, asleep;
    uint8_t  tone;                 // ECHO TONE: 64 as the speed sets the high cut; 0 darker by 8 of its 16 steps
    sc_ramp  send;                 // Q15, per output sample
    sc_ramp  fb;                   // Q14, per tape sample
    sc_ramp  hold;                 // Q15 record crossfade: 0 records, full copies
    int16_t  send_set, fb_set;     // as set (PUSH returns to them)
    sc_lp1   tau;                  // head 1's delay, Q8 tape samples (the motor's lag)
    int32_t  tau_to, d1;           // its target; head 1's delay at the last tape sample (Q8)
    int32_t  hp_z, lp_z, lpG;      // the tape's filters (Q8 state), the high cut's coefficient
    uint8_t  rate;                 // REPEAT RATE as set (CC)
    uint32_t bpm_x100;             // the tempo (sync), set by the engine before each block
    uint32_t clr, quiet;           // panic: tape samples cleared; tape samples silent in a row
} sc_echo;

int  sc_echo_init(sc_echo *e, int16_t *buf, uint32_t len, uint32_t cap_bytes);   // 0: bad line or over the cap
void sc_echo_process(sc_echo *e, const int16_t *dry, int16_t *wet, uint32_t n);  // the dry block in, the return out
void sc_echo_set_send(sc_echo *e, int16_t q15);
void sc_echo_set_rate(sc_echo *e, uint8_t v);        // 0 slow (175 ms) .. 127 fast (60 ms)
void sc_echo_set_fb(sc_echo *e, int16_t q14);        // 0 .. SC_ECHO_FB_MAX
void sc_echo_set_heads(sc_echo *e, uint8_t mask);    // bits 0-2
void sc_echo_set_sync(sc_echo *e, uint8_t div);      // SC_ECHO_FREE or a division
void sc_echo_set_tone(sc_echo *e, uint8_t v);        // 0 dark .. 64 as the speed .. 127 bright (the SPACE macro)
void sc_echo_push(sc_echo *e, int on);
void sc_echo_hold(sc_echo *e, int on);
void sc_echo_release(sc_echo *e);                    // JUDGE / ABORT: PUSH and HOLD off, the tails ring
void sc_echo_panic(sc_echo *e);                      // send and intensity 0 now, the tape cleared over the next blocks
uint32_t sc_echo_clear_samples(const sc_echo *e);    // output samples a panic's clear takes (the master's hold)
int32_t  sc_echo_head_q8(const sc_echo *e, uint32_t h, int32_t d1);   // head h's delay (Q8 tape samples) for head 1's
int  sc_echo_cc(sc_echo *e, uint8_t cc, uint8_t v);  // 1 when cc was the echo's
static inline int sc_echo_idle(const sc_echo *e) { return e->asleep; }
// Silent: asleep, or awake with a send but the whole tape zeros and nothing out (the engine's quiet: no tail rings)
static inline int sc_echo_silent(const sc_echo *e) { return e->asleep || (!e->clearing && e->quiet > e->line.mask + 64u); }
#endif
