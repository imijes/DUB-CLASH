// SPDX-License-Identifier: MPL-2.0
#include "midi_route.h"

void sc_midi_init(sc_midi_router *r, uint8_t in_mask, uint8_t thru_mask, uint16_t chan_mask)
{
    r->in_mask = in_mask; r->thru_mask = thru_mask; r->chan_mask = chan_mask; r->filtered = 0;
    sc_evq_init(&r->in);
    for (int p = 0; p < SC_PORT_COUNT; p++) sc_evq_init(&r->out[p]);
}

int sc_midi_send(sc_midi_router *r, uint8_t port, const sc_event *e)
{
    if (port >= SC_PORT_COUNT) return 0;
    uint32_t need = e->type == SC_EV_NOTE_OFF ? 1u : SC_MIDI_NOFF_RESERVE + 1u;
    if (sc_evq_room(&r->out[port]) < need) { r->out[port].dropped++; return 0; }
    return sc_evq_push(&r->out[port], e);
}

int sc_midi_ingress(sc_midi_router *r, uint8_t port, uint32_t tick, uint8_t st, uint8_t d1, uint8_t d2)
{
    if (port >= SC_PORT_COUNT || !(r->in_mask & (1u << port))) { r->filtered++; return 0; }
    if (st < 0xF0 && !(r->chan_mask & (1u << (st & 0x0F)))) { r->filtered++; return 0; }
    const int ch = st < 0xF0;
    sc_event e = { tick, ch ? (uint8_t)(st & 0xF0) : st, ch ? (uint8_t)(st & 0x0F) : 0, port, d1, d2 };
    if (e.type == SC_EV_NOTE_ON && d2 == 0) e.type = SC_EV_NOTE_OFF;   // velocity-0 note-on
    for (uint8_t p = 0; p < SC_PORT_COUNT; p++)                         // thru never echoes to its source
        if (p != port && (r->thru_mask & (1u << p))) sc_midi_send(r, p, &e);
    return sc_evq_push(&r->in, &e);
}
