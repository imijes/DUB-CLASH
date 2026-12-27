// SPDX-License-Identifier: MPL-2.0
// TUBBY DROP (the engine's half): the four band kills (SUB, BASS, MIDS, TOPS: each its own DROP-OUT) inside 2 s with
// the echo already long and intense, the mix stripped to the ringing tape. The gesture reads the kills (gesture.h
// SC_GEST_TDROP_WIN_MS, the long delay CHOP THROW's SC_GEST_CHOP_MS / SC_GEST_CHOP_FB) and the app asks for it
// (SC_CLASH_TUBBY); here it is gated, held and put back:
// - gated: every band killed now, the echo long and intense now (the same thresholds), no live DAW MIDI; in a clash only
//   side A's volley (PLAYING), never in a reload, once a volley (as the DUBPLATE SLAM); out of one (HOME) once per
//   SC_TUBBY_COOL_MS after the last one ended. A refusal leaves the kills as they are (plain DROP-OUTs), counted.
// - held: the echo's PUSH on (the tape's feedback past 1: the tail rings on, it doesn't die away) for SC_TUBBY_TICKS.
// - put back: the kills, the EQ levels and PUSH as the snapshot had them, the kills' from just before the strip began
//   (the mask last empty: sc_tubby_pre), never left stuck. A band opened by the player meanwhile ends it early (PUSH
//   back, the other kills the player's). A PULL-UP, a DUBPLATE SLAM, a volley or round's end, ABORT or a panic cancels
//   it: all put back at once (the slam's NEXT lands at full level). No duck of its own (the stream's ducks untouched).
// Plain integer state; the engine calls these from the render (its command and CC paths, a block's step).
#ifndef SC_TUBBY_H
#define SC_TUBBY_H
#include <stdint.h>
#include "clock.h"
#include "preamp.h"
#define SC_TUBBY_TICKS   (4u * SC_PPQN)   // the strip held a bar (4 beats on the active clock)
#define SC_TUBBY_COOL_MS 4000u            // out of a clash: the next one at least this after the last one ended
enum { SC_TUBBY_END_TAIL, SC_TUBBY_END_OPENED, SC_TUBBY_END_CANCEL, SC_TUBBY_END_N };
enum { SC_TUBBY_NO_KILLS = 1, SC_TUBBY_NO_ECHO, SC_TUBBY_GATE, SC_TUBBY_TAKEN, SC_TUBBY_ON };   // a refusal's why
typedef struct {
    uint8_t  on, vol, why;               // holding; the volley it was taken in (round + 1; 0 out of a clash); last refusal
    uint8_t  pre_held, pre_latch, pre_solo;   // the kills as they were just before the strip (the mask last empty)
    uint8_t  s_held, s_latch, s_solo, s_push; // the snapshot taken on entry (the kills' from pre_*), PUSH
    int16_t  s_lvl[SC_ISO_BANDS];        // ...the EQ levels
    uint32_t t0, cool;                   // the entry's tick; samples of the cooldown left (out of a clash)
    uint32_t fires, refused, ends[SC_TUBBY_END_N];
} sc_tubby;
// each kill CC, before the preamp takes it: the mask empty now, so this is a strip's start (its "before")
static inline void sc_tubby_pre(sc_tubby *t, const sc_preamp *p)
{
    if (p->kill) return;
    t->pre_held = p->held; t->pre_latch = p->latch; t->pre_solo = p->solo;
}
static inline void sc_tubby_snap(sc_tubby *t, const sc_preamp *p, uint8_t push)
{
    uint32_t i;
    t->s_held = t->pre_held; t->s_latch = t->pre_latch; t->s_solo = t->pre_solo; t->s_push = push;
    for (i = 0; i < SC_ISO_BANDS; i++) t->s_lvl[i] = p->lvl[i];
}
#endif
