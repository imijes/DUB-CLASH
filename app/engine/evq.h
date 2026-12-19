// SPDX-License-Identifier: MPL-2.0
// Bounded single-producer/single-consumer event queue: fixed storage, never blocks, counts drops.
#ifndef SC_EVQ_H
#define SC_EVQ_H
#include <stdint.h>
#include "budgets.h"

typedef struct { uint32_t tick; uint8_t type, chan, port, d1, d2; } sc_event;   // shared event struct
enum { SC_EV_NOTE_OFF = 0x80, SC_EV_NOTE_ON = 0x90, SC_EV_CC = 0xB0, SC_EV_CLOCK = 0xF8,
       SC_EV_TRIG = 0x01 };   // internal (never a MIDI status): one-shot, d1 bank index, d2 velocity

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
