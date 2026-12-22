// SPDX-License-Identifier: MPL-2.0
// MIDI ingress/routing: filters by source port, stamps engine ticks, queues inbound events and
// only queues outbound events when the port's queue has room (never blocks, counts drops).
#ifndef SC_MIDI_ROUTE_H
#define SC_MIDI_ROUTE_H
#include <stdint.h>
#include "../engine/evq.h"

#define SC_MIDI_NOFF_RESERVE 8u   // out-queue slots only note-offs may use: a full queue never strands a note
// Per-track channel table (one byte a track): 0..15 = MIDI channel 1..16, or one of these.
#define SC_CHAN_OFF   0xFFu      // the track hears nothing
#define SC_CHAN_OMNI  0xFEu      // the track hears every channel no other track claims
#define SC_SHOT_CHAN_DEFAULT 9u   // one-shots/drums on MIDI channel 10; the saw voices omni
// a track's channel (omni allowed) or the follow channel (omni not): the one check, for commands and settings
static inline int sc_midi_chan_ok(uint8_t c, int omni) { return c < 16u || c == SC_CHAN_OFF || (omni && c == SC_CHAN_OMNI); }

enum { SC_PORT_USB = 0, SC_PORT_UART = 1, SC_PORT_BLE = 2, SC_PORT_COUNT = 3 };
#define SC_MIDI_LIVE_HOLD  (4u * 44100u)   // samples: live ends 4 s after the last message with nothing held
#define SC_MIDI_LIVE_STALE 8u              // ...or after 8 such holds with notes stuck on

typedef struct {
    uint8_t  in_mask;          // bit per port accepted on ingress
    uint8_t  thru_mask;        // bit per port echoed out
    uint16_t chan_mask;        // bit per MIDI channel accepted (channel messages)
    uint8_t  track_chan[SC_TRACK_COUNT];   // notes and CCs follow the track's channel
    uint8_t  auto_chan;        // 0..15: messages on it go to the active track (follow); SC_CHAN_OFF: none
    uint8_t  active;           // the active (selected) track, for auto_chan
    uint32_t filtered;         // messages rejected by port/channel filters
    uint32_t cmd_refused;      // SC_EV_ROUTE commands with a bad track or channel
    // Live passthrough (a DAW playing in): the first port to send a note-on owns live until it goes quiet for
    // live_hold samples with no note held (or SC_MIDI_LIVE_STALE holds with notes stuck: all-notes-off). Other
    // ports' channel messages are refused meanwhile (live_refused); realtime / transport never are.
    uint8_t  live_port;        // SC_PORT_COUNT: no live source
    uint8_t  live_stale;       // holds run out with notes still held
    uint32_t live_left, live_hold;   // samples left / a hold (sc_midi_init: SC_MIDI_LIVE_HOLD)
    uint32_t live_held[4];     // notes held from the live port (bit per note number)
    uint32_t live_refused;     // channel messages from another port while one is live
    sc_evq   in;               // to the engine
    sc_evq_out out[SC_PORT_COUNT];   // SC_EVQ_OUT_LEN deep: thru and sends
} sc_midi_router;

void sc_midi_init(sc_midi_router *r, uint8_t in_mask, uint8_t thru_mask, uint16_t chan_mask);
// Resolution, one track per message: auto_chan -> active track, then a track's own channel, then the first
// OMNI track; none -> filtered. Channel-mode CCs (120..127) on any accepted channel are SC_TRACK_GLOBAL.
uint8_t sc_midi_track_of(const sc_midi_router *r, uint8_t chan);   // SC_TRACK_NONE when unrouted
// Every track a message reaches (bit per track): tracks sharing a channel are grouped (each gets a copy). FX takes
// only the FX CCs (sc_cc_fx); with FX on a channel (not OFF) those CCs reach FX alone, from its channel only.
uint8_t sc_midi_tracks_of(const sc_midi_router *r, uint8_t chan, uint8_t type, uint8_t d1);
// Ingress context, once a render: ages the live hold by n samples (ends it, see live_port).
void sc_midi_live_age(sc_midi_router *r, uint32_t n);
static inline int sc_midi_live(const sc_midi_router *r) { return r->live_port < SC_PORT_COUNT; }
// Same context as ingress (one producer for r->in). A change posts all-notes-off so nothing is stranded.
// 0 on a bad track or channel.
int  sc_midi_set_track_chan(sc_midi_router *r, uint8_t track, uint8_t chan);
int  sc_midi_set_auto(sc_midi_router *r, uint8_t chan, uint8_t active_track);
// Channel-table commands from another context (main loop, settings): post an SC_EV_ROUTE event on that
// context's own queue; sc_midi_merge, in the ingress context, applies it, so r->in keeps one producer.
#define SC_ROUTE_FOLLOW 0x80u      // d1 flag: set the follow (auto) channel; low bits are the active track
static inline sc_event sc_midi_route_cmd(uint8_t track, uint8_t chan)            // chan: 0..15, OFF, OMNI
{ sc_event e = { 0, SC_EV_ROUTE, 0, 0, track, chan, SC_TRACK_GLOBAL }; return e; }
static inline sc_event sc_midi_follow_cmd(uint8_t chan, uint8_t active_track)     // chan: 0..15 or OFF
{ sc_event e = { 0, SC_EV_ROUTE, 0, 0, (uint8_t)(SC_ROUTE_FOLLOW | active_track), chan, SC_TRACK_GLOBAL }; return e; }
int  sc_midi_apply(sc_midi_router *r, const sc_event *e);   // 1: it was a route command (applied or refused)
// Ingress context: move every event from `from` into r->in stamped `tick`, applying route commands on the way.
void sc_midi_merge(sc_midi_router *r, sc_evq *from, uint32_t tick);
// Returns 1 if accepted into r->in. port >= SC_PORT_COUNT is rejected.
int  sc_midi_ingress(sc_midi_router *r, uint8_t port, uint32_t tick, uint8_t st, uint8_t d1, uint8_t d2);
// Returns 1 if queued; 0 if no room (drop counted on that queue) or bad port. Anything but a
// note-off also needs more than SC_MIDI_NOFF_RESERVE free slots.
int  sc_midi_send(sc_midi_router *r, uint8_t port, const sc_event *e);
#endif
