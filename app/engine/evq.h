// SPDX-License-Identifier: MPL-2.0
// Bounded single-producer/single-consumer event queue: fixed storage, never blocks, counts drops.
#ifndef SC_EVQ_H
#define SC_EVQ_H
#include <stdint.h>
#include "budgets.h"

typedef struct { uint32_t tick; uint8_t type, chan, port, d1, d2, track; } sc_event;   // shared event struct
// track: which engine part an event is for (midi_route.c sets it from its channel table); 0 = the saw voices
enum { SC_TRACK_SYNTH = 0, SC_TRACK_SHOT = 1, SC_TRACK_COUNT = 2, SC_TRACK_GLOBAL = 0xFE, SC_TRACK_NONE = 0xFF };
enum { SC_CC_ALL_SOUND_OFF = 120, SC_CC_ALL_NOTES_OFF = 123, SC_CC_MODE_FIRST = 120 };   // global (channel mode)
enum { SC_EV_NOTE_OFF = 0x80, SC_EV_NOTE_ON = 0x90, SC_EV_CC = 0xB0, SC_EV_CLOCK = 0xF8,
       SC_EV_TRIG = 0x01,     // internal (never a MIDI status): one-shot, d1 bank index, d2 velocity
       SC_EV_WAVE = 0x02,     // internal: SC_TRACK_SYNTH waveform, d1 = SC_WAVE_* (clamped)
       SC_EV_CLASH = 0x03,    // internal: clash command, d1 = SC_CLASH_* command, d2 its argument (clash.h)
       SC_EV_ROUTE = 0x04 };  // internal: channel-table command, applied by midi_route.c, never reaches the engine

typedef struct {
    sc_event buf[SC_EVQ_LEN];
    volatile uint32_t head, tail;   // head: producer writes; tail: consumer writes
    uint32_t dropped;
} sc_evq;

void     sc_evq_init(sc_evq *q);
uint32_t sc_evq_count(const sc_evq *q);
uint32_t sc_evq_room(const sc_evq *q);
int      sc_evq_push(sc_evq *q, const sc_event *e);   // 0 when full (drop counted)
int      sc_evq_pop(sc_evq *q, sc_event *e);          // 0 when empty
const sc_event *sc_evq_peek(const sc_evq *q);       // oldest event or NULL; consumer only
void     sc_evq_drop(sc_evq *q);                     // discard the peeked event
#endif
