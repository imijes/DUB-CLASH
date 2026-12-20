// SPDX-License-Identifier: MPL-2.0
// The riddim deck: a baked bank loop (bank.h) on its own player, so stamps never steal it, through a ramped
// preamp and a one-pole low-pass, summed into the engine's dry block (so the dub send hears it). The clash
// drives it: a round start plays it from the top, a reload pulls it up (fade out, filter closes, then it
// restarts from the top when the round does), a round end or an abort fades it out, a panic silences it.
// No heap, logging or waits; 32-bit math only. Empty bank or no loop in it: starts are counted, silent.
#ifndef SC_RIDDIM_H
#define SC_RIDDIM_H
#include <stdint.h>
#include "bank.h"
#include "voice_bus.h"
#define SC_RIDDIM_NONE    0xFFu   // == SC_CLASH_NO_RIDDIM (clash.h)
#define SC_RIDDIM_FADE    4096u      // samples (~93 ms at 44.1 kHz): the pull-up / stop fade and filter sweep
#define SC_RIDDIM_PRE_Q15 16384      // preamp default -6 dB: headroom, summed with the saw voices into dry
#define SC_RIDDIM_LP_OPEN 32767      // low-pass coefficient (Q15): 32767 open, smaller darker
#define SC_RIDDIM_LP_PULL 1024       // where a pull-up closes it to (~220 Hz at 44.1 kHz)
#define SC_RIDDIM_LP_MIN  256
// auto-duck: while the synth groove plays (CC 111 ON over a bank riddim) the preamp is capped at the CC 107 = 32
// level (-12 dBFS gain): the groove + normalized-bank headroom. A ceiling, not a cut: CC 107 <= 32 is untouched
#define SC_RIDDIM_DUCK_Q15  8192     // == sc_riddim_cc_q15(32): asserted below
#define SC_RIDDIM_DUCK_IN   (SC_RAMP_LEN * 4u)   // ~6 ms: down before the groove's first hit is loud
#define SC_RIDDIM_DUCK_OUT  SC_RIDDIM_FADE      // ~93 ms: back up as the groove fades out
// MIDI: CCs on the one-shot track's channel, after the clash's 102..106 (clash.h): preamp level, filter cutoff
enum { SC_CC_RIDDIM_PRE = 107, SC_CC_RIDDIM_CUT = 108 };
enum { SC_RID_STOP, SC_RID_PLAY, SC_RID_PULL, SC_RID_FADE };   // PULL: faded by a reload, restarts on the cue
typedef struct {
    sc_shot  deck;
    sc_ramp  pre, fader, lp, duck;   // preamp level, transport fader, low-pass coefficient, preamp ceiling
    sc_lp1   f;                      // low-pass state (fx.h: no dead band, no DC offset)
    int16_t  cut;                    // the low-pass coefficient set by the user (CC 108), reopened to after a pull
    uint8_t  idx, state;
    uint32_t starts, pulls, missing; // started, pulled up, starts with no riddim in the bank
    int16_t  buf[SC_BLOCK];
} sc_riddim;
void sc_riddim_init(sc_riddim *r, uint32_t rate);
// boot or audio thread: silences it, takes the bank's first loop entry as the riddim (none: SC_RIDDIM_NONE)
void sc_riddim_bank(sc_riddim *r, const sc_bank *bank);
int  sc_riddim_select(sc_riddim *r, uint8_t idx);   // 0, nothing changed, if idx is not in the bank
void sc_riddim_start(sc_riddim *r);                  // from the top (declicked; a playing deck is stolen)
void sc_riddim_pull(sc_riddim *r);                   // reload: fade out, low-pass closes; waits for a start
void sc_riddim_stop(sc_riddim *r);                   // fade out to STOP
void sc_riddim_silence(sc_riddim *r);                // panic: hard stop, filter state cleared, duck open, settings kept
void sc_riddim_set_pre(sc_riddim *r, int16_t q15);   // ramped
void sc_riddim_duck(sc_riddim *r, int on);         // per block: ceiling ramps to DUCK (on) or open; idempotent
// the shared auto-duck ceiling step (the riddim's and the Bluetooth input's, btin.h): idempotent
static inline void sc_duck_set(sc_ramp *d, int on)
{
    int16_t g = on ? SC_RIDDIM_DUCK_Q15 : SC_Q15_ONE;
    if (d->target != g) sc_ramp_to(d, g, on ? SC_RIDDIM_DUCK_IN : SC_RIDDIM_DUCK_OUT);
}
void sc_riddim_set_cut(sc_riddim *r, int16_t q15);   // clamped to [SC_RIDDIM_LP_MIN, open], swept unless pulled
#define SC_RIDDIM_CC_Q15(v) ((v) >= 127u ? 32767 : (int16_t)((v) << 8))   // CC value -> Q15 level; 127 = unity
static inline int16_t sc_riddim_cc_q15(uint8_t v) { return SC_RIDDIM_CC_Q15(v); }
_Static_assert(SC_RIDDIM_DUCK_Q15 == SC_RIDDIM_CC_Q15(32u), "duck ceiling must equal CC 107 = 32");
void sc_riddim_mix(sc_riddim *r, int16_t *dry, uint32_t n, uint32_t *clips);   // n <= SC_BLOCK: adds into dry, clips counted
static inline int sc_riddim_quiet(const sc_riddim *r) { return sc_shot_quiet(&r->deck) && !r->f.y; }
#endif
