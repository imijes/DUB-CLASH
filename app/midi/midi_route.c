// SPDX-License-Identifier: MPL-2.0
#include "midi_route.h"
_Static_assert(SC_EVQ_OUT_LEN > SC_MIDI_NOFF_RESERVE, "out queues need room past the note-off reserve");
_Static_assert(SC_EVQ_OUT_COUNT == SC_PORT_COUNT, "SC_EVQ_OUT_COUNT out of date (budgets.h)");

void sc_midi_init(sc_midi_router *r, uint8_t in_mask, uint8_t thru_mask, uint16_t chan_mask)
{
    r->in_mask = in_mask; r->thru_mask = thru_mask; r->chan_mask = chan_mask; r->filtered = r->cmd_refused = 0;
    r->track_chan[SC_TRACK_SYNTH] = SC_CHAN_OMNI;
    r->track_chan[SC_TRACK_CLASH] = SC_CLASH_CHAN_DEFAULT;
    r->track_chan[SC_TRACK_BASS] = r->track_chan[SC_TRACK_FX] = SC_CHAN_OFF;   // as before: FX CCs follow the shot track
    r->auto_chan = SC_CHAN_OFF; r->active = SC_TRACK_SYNTH;
    r->live_port = SC_PORT_COUNT; r->live_stale = 0; r->live_left = 0; r->live_hold = SC_MIDI_LIVE_HOLD; r->live_refused = 0;
    for (int i = 0; i < 4; i++) r->live_held[i] = 0;
    sc_evq_init(&r->in);
    for (int p = 0; p < SC_PORT_COUNT; p++) sc_evq_out_init(&r->out[p]);
}

int sc_midi_send(sc_midi_router *r, uint8_t port, const sc_event *e)
{
    if (port >= SC_PORT_COUNT) return 0;
    uint32_t need = e->type == SC_EV_NOTE_OFF ? 1u : SC_MIDI_NOFF_RESERVE + 1u;
    if (sc_evq_out_room(&r->out[port]) < need) { r->out[port].h.dropped++; return 0; }
    return sc_evq_out_push(&r->out[port], e);
}

uint8_t sc_midi_tracks_of(const sc_midi_router *r, uint8_t chan, uint8_t type, uint8_t d1)
{
    const int fx = type == SC_EV_CC && sc_cc_fx(d1);
    if (chan == r->auto_chan) return r->active != SC_TRACK_FX || fx ? (uint8_t)(1u << r->active) : 0u;
    const uint8_t fc = r->track_chan[SC_TRACK_FX];
    if (fx && fc != SC_CHAN_OFF) return fc == chan || fc == SC_CHAN_OMNI ? (uint8_t)(1u << SC_TRACK_FX) : 0u;
    uint8_t m = 0;
    for (uint8_t t = 0; t < SC_TRACK_COUNT; t++) if (t != SC_TRACK_FX && r->track_chan[t] == chan) m |= (uint8_t)(1u << t);
    for (uint8_t t = 0; t < SC_TRACK_COUNT && !m; t++) if (t != SC_TRACK_FX && r->track_chan[t] == SC_CHAN_OMNI) m = (uint8_t)(1u << t);
    return m;
}

uint8_t sc_midi_track_of(const sc_midi_router *r, uint8_t chan)
{
    const uint8_t m = sc_midi_tracks_of(r, chan, SC_EV_NOTE_ON, 0);
    for (uint8_t t = 0; t < SC_TRACK_COUNT; t++) if (m >> t & 1u) return t;
    return SC_TRACK_NONE;
}

static void notes_off(sc_midi_router *r)   // global all-notes-off into the engine (counted if full)
{
    sc_event e = { 0, SC_EV_CC, 0, 0xFFu, SC_CC_ALL_NOTES_OFF, 0, SC_TRACK_GLOBAL };
    sc_evq_push(&r->in, &e);   // tick 0: due at once
}

int sc_midi_set_track_chan(sc_midi_router *r, uint8_t track, uint8_t chan)
{
    if (track >= SC_TRACK_COUNT || !sc_midi_chan_ok(chan, 1)) return 0;
    if (r->track_chan[track] != chan) { r->track_chan[track] = chan; notes_off(r); }
    return 1;
}

int sc_midi_set_auto(sc_midi_router *r, uint8_t chan, uint8_t active_track)
{
    if (active_track >= SC_TRACK_COUNT || !sc_midi_chan_ok(chan, 0)) return 0;
    if (r->auto_chan != chan || r->active != active_track) { r->auto_chan = chan; r->active = active_track; notes_off(r); }
    return 1;
}

int sc_midi_apply(sc_midi_router *r, const sc_event *e)
{
    if (e->type != SC_EV_ROUTE) return 0;
    int ok = (e->d1 & SC_ROUTE_FOLLOW) ? sc_midi_set_auto(r, e->d2, (uint8_t)(e->d1 & ~SC_ROUTE_FOLLOW))
                                       : sc_midi_set_track_chan(r, e->d1, e->d2);
    if (!ok) r->cmd_refused++;
    return 1;
}

void sc_midi_merge(sc_midi_router *r, sc_evq *from, uint32_t tick)
{
    sc_event e;
    while (sc_evq_pop(from, &e)) {
        if (sc_midi_apply(r, &e)) continue;
        e.tick = tick;
        sc_evq_push(&r->in, &e);   // full: dropped and counted
    }
}

static void live_end(sc_midi_router *r)
{
    int held = 0;
    for (int i = 0; i < 4; i++) { held |= r->live_held[i] != 0; r->live_held[i] = 0; }
    if (held) notes_off(r);   // stuck notes from the source that left: faded out
    r->live_port = SC_PORT_COUNT; r->live_stale = 0; r->live_left = 0;
}

void sc_midi_live_age(sc_midi_router *r, uint32_t n)
{
    if (!sc_midi_live(r)) return;
    if (r->live_left > n) { r->live_left -= n; return; }
    const int held = (r->live_held[0] | r->live_held[1] | r->live_held[2] | r->live_held[3]) != 0;
    if (held && ++r->live_stale < SC_MIDI_LIVE_STALE) { r->live_left = r->live_hold; return; }
    live_end(r);
}

// Source-sticky: 0 when another port is live (refused, counted). A note-on claims live (or keeps it); the live
// port's notes refresh the hold. CCs alone never claim it (clash / settings commands are not a performance).
static int live_claim(sc_midi_router *r, uint8_t port, uint8_t type, uint8_t d1)
{
    if (sc_midi_live(r) && r->live_port != port) { r->live_refused++; return 0; }
    if (type != SC_EV_NOTE_ON && (type != SC_EV_NOTE_OFF || !sc_midi_live(r))) return 1;
    r->live_port = port; r->live_left = r->live_hold; r->live_stale = 0;
    const uint32_t bit = 1u << (d1 & 31u);
    if (type == SC_EV_NOTE_ON) r->live_held[d1 >> 5 & 3u] |= bit;
    else r->live_held[d1 >> 5 & 3u] &= ~bit;
    return 1;
}

int sc_midi_ingress(sc_midi_router *r, uint8_t port, uint32_t tick, uint8_t st, uint8_t d1, uint8_t d2)
{
    if (port >= SC_PORT_COUNT || !(r->in_mask & (1u << port))) { r->filtered++; return 0; }
    if (st < 0xF0 && !(r->chan_mask & (1u << (st & 0x0F)))) { r->filtered++; return 0; }
    const int ch = st < 0xF0;
    const uint8_t hi = (uint8_t)(st & 0xF0u);
    if (ch && !live_claim(r, port, hi == SC_EV_NOTE_ON && !d2 ? SC_EV_NOTE_OFF : hi, d1)) return 0;   // velocity-0: an off
    sc_event e = { tick, ch ? (uint8_t)(st & 0xF0) : st, ch ? (uint8_t)(st & 0x0F) : 0, port, d1, d2, SC_TRACK_GLOBAL };
    if (e.type == SC_EV_NOTE_ON && d2 == 0) e.type = SC_EV_NOTE_OFF;   // velocity-0 note-on
    for (uint8_t p = 0; p < SC_PORT_COUNT; p++)                         // thru never echoes to its source
        if (p != port && (r->thru_mask & (1u << p))) sc_midi_send(r, p, &e);
    if (ch && !(e.type == SC_EV_CC && d1 >= SC_CC_MODE_FIRST)) {      // notes and CCs follow the track(s)
        const uint8_t m = sc_midi_tracks_of(r, e.chan, e.type, d1);
        if (!m) { r->filtered++; return 0; }                           // no track hears it (thru already sent)
        uint32_t n = 0;
        for (uint8_t t = 0; t < SC_TRACK_COUNT; t++) n += m >> t & 1u;
        if (n > 1u && e.type != SC_EV_NOTE_OFF && sc_evq_room(&r->in) < n) { r->in.h.dropped++; return 0; }   // a group: all or none
        int ok = 0;
        for (uint8_t t = 0; t < SC_TRACK_COUNT; t++)
            if (m >> t & 1u) { e.track = t; ok |= sc_evq_push(&r->in, &e); }
        return ok;
    }
    return sc_evq_push(&r->in, &e);
}
