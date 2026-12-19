// SPDX-License-Identifier: MPL-2.0
#include "midi_route.h"

void sc_midi_init(sc_midi_router *r, uint8_t in_mask, uint8_t thru_mask, uint16_t chan_mask)
{
    r->in_mask = in_mask; r->thru_mask = thru_mask; r->chan_mask = chan_mask; r->filtered = 0;
    r->track_chan[SC_TRACK_SYNTH] = SC_CHAN_OMNI;
    r->track_chan[SC_TRACK_SHOT] = SC_SHOT_CHAN_DEFAULT;
    r->auto_chan = SC_CHAN_OFF; r->active = SC_TRACK_SYNTH;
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

uint8_t sc_midi_track_of(const sc_midi_router *r, uint8_t chan)
{
    if (chan == r->auto_chan) return r->active;
    for (uint8_t t = 0; t < SC_TRACK_COUNT; t++) if (r->track_chan[t] == chan) return t;
    for (uint8_t t = 0; t < SC_TRACK_COUNT; t++) if (r->track_chan[t] == SC_CHAN_OMNI) return t;
    return SC_TRACK_NONE;
}

static int valid_chan(uint8_t c, int omni) { return c < 16u || c == SC_CHAN_OFF || (omni && c == SC_CHAN_OMNI); }

static void notes_off(sc_midi_router *r)   // global all-notes-off into the engine (counted if full)
{
    sc_event e = { 0, SC_EV_CC, 0, 0xFFu, SC_CC_ALL_NOTES_OFF, 0, SC_TRACK_GLOBAL };
    sc_evq_push(&r->in, &e);   // tick 0: due at once
}

int sc_midi_set_track_chan(sc_midi_router *r, uint8_t track, uint8_t chan)
{
    if (track >= SC_TRACK_COUNT || !valid_chan(chan, 1)) return 0;
    if (r->track_chan[track] != chan) { r->track_chan[track] = chan; notes_off(r); }
    return 1;
}

int sc_midi_set_auto(sc_midi_router *r, uint8_t chan, uint8_t active_track)
{
    if (active_track >= SC_TRACK_COUNT || !valid_chan(chan, 0)) return 0;
    if (r->auto_chan != chan || r->active != active_track) { r->auto_chan = chan; r->active = active_track; notes_off(r); }
    return 1;
}

int sc_midi_ingress(sc_midi_router *r, uint8_t port, uint32_t tick, uint8_t st, uint8_t d1, uint8_t d2)
{
    if (port >= SC_PORT_COUNT || !(r->in_mask & (1u << port))) { r->filtered++; return 0; }
    if (st < 0xF0 && !(r->chan_mask & (1u << (st & 0x0F)))) { r->filtered++; return 0; }
    const int ch = st < 0xF0;
    sc_event e = { tick, ch ? (uint8_t)(st & 0xF0) : st, ch ? (uint8_t)(st & 0x0F) : 0, port, d1, d2, SC_TRACK_GLOBAL };
    if (e.type == SC_EV_NOTE_ON && d2 == 0) e.type = SC_EV_NOTE_OFF;   // velocity-0 note-on
    for (uint8_t p = 0; p < SC_PORT_COUNT; p++)                         // thru never echoes to its source
        if (p != port && (r->thru_mask & (1u << p))) sc_midi_send(r, p, &e);
    if (ch && !(e.type == SC_EV_CC && d1 >= SC_CC_MODE_FIRST)) {      // notes and CCs follow the track
        e.track = sc_midi_track_of(r, e.chan);
        if (e.track == SC_TRACK_NONE) { r->filtered++; return 0; }    // no track hears it (thru already sent)
    }
    return sc_evq_push(&r->in, &e);
}
