// SPDX-License-Identifier: MPL-2.0
// The clock source, picked for you (SC_EV_BPM SC_BPM_CMD_AUTO; off by default, CC 117 turns it off: a hand pick wins):
//  1st AUDIO: the BT / USB BPM locked (bpm.h): the internal clock follows the lock at bar lines (0.5 BPM hysteresis).
//     A rewind, pull-up or judging freezes it in place; a loss (no stream, USB route off, no CPU2, live MIDI alone)
//     is ridden out for SC_CLKA_DROP_S, then the lock is dropped (the next stream locks afresh).
//  2nd MIDI: external MIDI clock AND external notes both arriving (clock within 0.5 s, a note within 2 s): the clock
//     follows that port (clocksrc.h). Clock alone (a box left running, no one playing) is ignored.
//  3rd INT: the internal clock at its own (tap / manual) tempo; leaving MIDI, it carries the measured tempo on.
// Also the telemetry for beat scoring: the clock's beat in the bar and tick in the beat, and how far the audio's onsets
// sit from the nearest clock beat. CPU0, render context; no heap, locks, logging or store writes.
#ifndef SC_CLKAUTO_H
#define SC_CLKAUTO_H
#include <stdint.h>
#include "clocksrc.h"
#include "bpm.h"
enum { SC_CLKA_INT = 0, SC_CLKA_MIDI, SC_CLKA_AUDIO };   // the active source (tier)
#define SC_CLKA_DROP_S   2u     // a loss of the audio lock ridden out, seconds
#define SC_CLKA_CLK_MS   500u   // MIDI clock counts as arriving within this
#define SC_CLKA_NOTE_S   2u     // external notes count as arriving within this
typedef struct {
    uint8_t  on, tier, clk_port, edge;   // edge: a bar line crossed in the last block
    uint8_t  beat, tick_in_beat;         // the clock: beat in the bar (0: beat 1), tick in the beat (0..23)
    int16_t  onset_off_x16;              // the audio onsets' offset from the nearest clock beat (EMA, 1/16 tick; + late)
    uint32_t clk_idle, note_idle, drop;  // samples since MIDI clock / an external note; the audio lock's loss so far
    uint32_t bar, switches, demotes, onsets;
    uint32_t onset_tick;                 // the last strong onset's clock tick (the NPC's beat lock: app.c beat_phase)
} sc_clkauto;
void sc_clkauto_init(sc_clkauto *a);
static inline void sc_clkauto_clock_seen(sc_clkauto *a, uint8_t port) { a->clk_idle = 0; a->clk_port = port; }
static inline void sc_clkauto_note_seen(sc_clkauto *a) { a->note_idle = 0; }
void sc_clkauto_set(sc_clkauto *a, sc_clocksrc *s, sc_clock *c, int on);
void sc_clkauto_onset(sc_clkauto *a, uint32_t tick);   // a strong onset fed this block
// once a block, after the events and the BPM feed (b may be NULL): the tier, a source switch, the bar edge
void sc_clkauto_block(sc_clkauto *a, sc_clocksrc *s, sc_clock *c, sc_bpm *b, uint32_t n);
// CC 40 BPM SYNC (clash track's channel): 0..31 off (DISPLAY, AUTO off), 32..63 ARM, 64..95 FOLLOW, 96..127 AUTO
#define SC_CC_BPM_SYNC 40
#define SC_CC_BPM_SAY  41   // a debug aid, off by default: >= 64, the screen says the BPM / clock when they move (app.c)
static inline int sc_clkauto_follow(const sc_clkauto *a) { return a->on && a->tier == SC_CLKA_AUDIO; }
#endif
