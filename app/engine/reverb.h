// SPDX-License-Identifier: MPL-2.0
// Stage B2: the reverb on the reverb send: Bass Something 2's MIX REVERB (bs2_fx.c, MPL-2.0, ported 1:1; CREDITS.md),
// parallel to the Space Echo (engine.c). One engine, its type a layout of it: two to four all-passes smear the input,
// then four delay lines fed back through a Hadamard mix, each with its walls' low pass; their sum is its sound. ROOM a
// small room (23 .. 41 ms lines); PLATE brighter, denser, two lines slowly swept; HALL longer lines (its SIZE their
// share), a wider sweep, both after a pre-delay; CHAMBER a darker room with its early reflections out too; GATED a
// dense short space held long, its tail cut by a gate each hit opens for its LENGTH. It runs at half the rate (a
// pair's average in, straight lines between its outputs). The types share one pool buffer, each laid out to fill it;
// a change of type clears it, in the FX job. Asleep (exact zeros) twice its time after its input stops. SPRING: a
// second RE-201 tank (tank.h: the engine the Space Echo's spring runs, its own instance and voicing) on the same
// lines (no pool of its own): DECAY its RT60 (0.7 .. 5 s, 2.9 s at 64), TONE its output band's top, the third its
// dispersion; asleep 4 s after its input stops.
// Levels: the room's units are BS2's sends' (int16 x 64: its pre-delay's 16 bits and its gate's threshold as there).
#ifndef SC_REVERB_H
#define SC_REVERB_H
#include <stdint.h>
#include "fmath.h"
#include "tank.h"
#include "ramp.h"

#define SC_RV_NRL     4u          // the delay lines
#define SC_RV_NAP     4u          // the all-passes smearing the hit
#define SC_RV_BUF     3302u       // floats (13,208 B): at half the rate, the longest type's rings
#define SC_RV_PRE_N   2205u       // int16 (4,410 B): the pre-delay's most, 100 ms at half the rate
#define SC_RV_POOL_BYTES (SC_RV_BUF * 4u + SC_RV_PRE_N * 2u)
#define SC_RV_RAMP    441u        // samples: 10 ms (the send)
enum { SC_RV_ROOM, SC_RV_PLATE, SC_RV_HALL, SC_RV_CHAMBER, SC_RV_GATED, SC_RV_SPRING, SC_RV_NTYPE };
_Static_assert(SC_TANK_FLOATS <= SC_RV_BUF, "SPRING's tank runs on the reverb's own lines");

// One-shot channel CCs (engine.c clash_cc): 87 send, 89 DECAY (GATED: LENGTH), 90 TONE (PLATE: DAMPING, HALL: SIZE),
// 81 TYPE (v * 6 / 128: ROOM PLATE HALL CHAMBER GATED SPRING), 82 the type's third (ROOM: INPUT TONE, PLATE and
// HALL: PRE-DELAY, CHAMBER: EARLY, GATED: DENSITY, SPRING: DRIP); 64 as modelled; 84 LEVEL (its return: 64 as modelled, 127 +6 dB),
// 12 THROW (>= 64 held: the send to unity in 10 ms, back on release), 13 KILL TAIL (>= 64: the output faded out over
// 10 ms, then the lines cleared). 86 SPACE is the engine's (it reaches the echo too).
enum { SC_CC_SPACE = 86, SC_CC_REVERB_SEND = 87, SC_CC_REVERB_DECAY = 89, SC_CC_REVERB_TONE = 90 };
enum { SC_CC_REVERB_BPQ = 61, SC_CC_REVERB_BPF = 62, SC_CC_REVERB_K4 = 63,   // K4: ROOM / CHAMBER / GATED PRE-DELAY,
       // PLATE / HALL MOD DEPTH (x1 .. x3), SPRING DWELL (the tank driven to +12 dB); 0 as modelled   // the send's band-pass (fmath.h sc_sbp): Q (0 off), centre
       SC_CC_REVERB_TYPE = 81, SC_CC_REVERB_K3 = 82, SC_CC_REVERB_LEVEL = 84, SC_CC_REVERB_THROW = 12, SC_CC_REVERB_KILL = 13 };

typedef struct {                  // the reverb as its knobs set it (bs2_fx.c's fx_rv_t), at half the rate
    uint32_t type;
    float    rt, damp, in_k, wet, ap, size, early, mdep;
    uint32_t pre, glen;           // the pre-delay, the gate's hold (half-rate samples)
} sc_rv_cfg;
typedef struct { uint16_t at, len, i; } sc_rv_ring;
typedef struct {
    float   *buf; int16_t *pre;   // the pool's (0: detached, adds nothing)
    sc_rv_ring ring[SC_RV_NRL + SC_RV_NAP];
    sc_tank  tank;                // SPRING (its lines: buf)
    float    dwell;               // ...its input drive (K4)
    sc_sbp   bp;                  // the send's band-pass, before the room
    float    in, lp[SC_RV_NRL], g[SC_RV_NRL];   // the input's filter, the walls', each line's feedback
    sc_rv_cfg c;                  // as set
    uint32_t type;                // the type laid out (SC_RV_NTYPE: none yet)
    float    size_at, rt_at;
    uint32_t idle, idle_n;        // samples since its input; asleep past idle_n
    float    mph, x0, y0, gate, gs;   // the sweep's phase; the pair; the gate's gain and the input's slow level
    uint32_t odd, ghold, pre_i;
    sc_ramp  send;                // Q15, per sample
    sc_ramp  out;                 // Q15: KILL TAIL's fade (back to unity once the lines are cleared)
    int16_t  send_set;
    uint8_t  sel, par[4], level;  // TYPE; DECAY, TONE, the third, K4; LEVEL (CC values)
    uint8_t  thrown, killing;     // THROW held; KILL TAIL fading
} sc_reverb;

void sc_reverb_init(sc_reverb *r);
int  sc_reverb_attach(sc_reverb *r, float *buf, int16_t *pre);   // SC_RV_BUF floats, SC_RV_PRE_N int16 (pool); 0: twice
void sc_reverb_process(sc_reverb *r, const int16_t *dry, int16_t *io, uint32_t n);   // the send in, added into io
void sc_reverb_set_send(sc_reverb *r, int16_t q15);
void sc_reverb_set(sc_reverb *r, uint32_t i, uint8_t v);   // knob i (0 DECAY, 1 TONE, 2 the third), a CC value
void sc_reverb_set_type(sc_reverb *r, uint8_t type);
void sc_reverb_panic(sc_reverb *r);                       // send 0 now, the lines cleared, asleep
void sc_reverb_throw(sc_reverb *r, int on);              // THROW: the send to unity while on
void sc_reverb_kill(sc_reverb *r);                        // KILL TAIL: faded out, then cleared (the FX job)
SC_AI void sc_reverb_release(sc_reverb *r) { sc_reverb_throw(r, 0); }   // JUDGE / ABORT: THROW let go, the tail rings
int  sc_reverb_cc(sc_reverb *r, uint8_t cc, uint8_t v);   // 87, 89, 90, 81, 82, 84, 12, 13
// The SPACE macro (engine.c space_apply), s 0..127: MORE space on top of the knobs, never less. Each of the reverb send,
// DECAY and the echo's INTENSITY goes from its knob's value toward a top (a knob already past it stays); the echo's
// TREBLE darkens by s / 4 and the reverb's return eases off by up to -2.5 dB (headroom for the wash). SPACE 0: the knobs.
SC_AI int32_t sc_space_up(int32_t base, int32_t top, uint8_t s) { return base >= top ? base : base + (top - base) * (int32_t)(s & 127u) / 127; }
SC_AI uint8_t sc_space_tone(uint8_t base, uint8_t s) { return (uint8_t)(base > (s & 127u) / 4u ? base - (s & 127u) / 4u : 0u); }
SC_AI uint8_t sc_space_level(uint8_t base, uint8_t s) { return (uint8_t)((uint32_t)base * (512u - (s & 127u)) / 512u); }
SC_AI int sc_reverb_idle(const sc_reverb *r) { return !r->buf || r->idle >= r->idle_n; }
SC_AI int sc_reverb_silent(const sc_reverb *r) { return sc_reverb_idle(r); }
#endif
