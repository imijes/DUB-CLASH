// SPDX-License-Identifier: MPL-2.0
// MIDI ingress/routing: filters by source port, stamps engine ticks, queues inbound events and
// only queues outbound events when the port's queue has room (never blocks, counts drops).
#ifndef SC_MIDI_ROUTE_H
#define SC_MIDI_ROUTE_H
#include <stdint.h>
#include "../engine/evq.h"

#define SC_MIDI_NOFF_RESERVE 8u   // out-queue slots only note-offs may use: a full queue never strands a note

enum { SC_PORT_USB = 0, SC_PORT_UART = 1, SC_PORT_BLE = 2, SC_PORT_COUNT = 3 };

typedef struct {
    uint8_t  in_mask;          // bit per port accepted on ingress
    uint8_t  thru_mask;        // bit per port echoed out
    uint16_t chan_mask;        // bit per MIDI channel accepted (channel messages)
    uint32_t filtered;         // messages rejected by port/channel filters
    sc_evq   in;               // to the engine
    sc_evq   out[SC_PORT_COUNT];
} sc_midi_router;

void sc_midi_init(sc_midi_router *r, uint8_t in_mask, uint8_t thru_mask, uint16_t chan_mask);
// Returns 1 if accepted into r->in. port >= SC_PORT_COUNT is rejected.
int  sc_midi_ingress(sc_midi_router *r, uint8_t port, uint32_t tick, uint8_t st, uint8_t d1, uint8_t d2);
// Returns 1 if queued; 0 if no room (drop counted on that queue) or bad port. Anything but a
// note-off also needs more than SC_MIDI_NOFF_RESERVE free slots.
int  sc_midi_send(sc_midi_router *r, uint8_t port, const sc_event *e);
#endif
