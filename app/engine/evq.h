// SPDX-License-Identifier: MPL-2.0
// Bounded single-producer/single-consumer event queue: fixed storage, never blocks, counts drops.
#ifndef SC_EVQ_H
#define SC_EVQ_H
#include <stdint.h>
#include "budgets.h"
#include "speech_cfg.h"

typedef struct { uint32_t tick; uint8_t type, chan, port, d1, d2, track; } sc_event;   // shared event struct
#define SC_PORT_LOCAL 0xFFu   // port of the FM-1's own keys (not live MIDI: never cut by the source priority)
// track: which engine part an event is for (midi_route.c sets it from its channel table); 0 = the saw voices
// BASS: retired (v2-slim: its slot kept in the settings, always OFF); FX: the preamp / FX CCs (sc_cc_fx) on a channel of their own
enum { SC_TRACK_SYNTH = 0, SC_TRACK_CLASH = 1, SC_TRACK_BASS = 2, SC_TRACK_FX = 3, SC_TRACK_COUNT = 4,
       SC_TRACK_GLOBAL = 0xFE, SC_TRACK_NONE = 0xFF };
// the preamp / FX CCs: ECHO VOICE 48-51, phaser FEEDBACK 52, the internal level 53, reverb K4 63, the bands' EQ levels 54-57, echo FEEDBACK 8 and WOW/FLUTTER 58, the sends' band-passes 59-62 (echo Q / centre, reverb Q / centre), the external level 9, reverb THROW / KILL TAIL 12-13, sweep 14-16, vcancel 17, dub siren 18-19 + its panel 108-112, preamp 20-25, echo 26-31 + 85 + 75-80 + 83, SPACE 86,
// reverb 87-90 + 81-82 + 84, the reverb send's HPF 91, REWIND 92, phaser 93-95 (engine.c clash_cc)
static inline int sc_cc_fx(uint8_t cc) { return cc == 8u || cc == 9u || (cc >= 48u && cc <= 63u) || (cc >= 12u && cc <= 31u) || (cc >= 75u && cc <= 95u) || (cc >= 108u && cc <= 112u) || cc == 42u || (SC_SPEECH_AUDITION && cc == SC_CC_CALLOUT); }   // 42: the one-shot sfx (sfx.h); 43: callout audition (QA builds)
enum { SC_CC_ALL_SOUND_OFF = 120, SC_CC_ALL_NOTES_OFF = 123, SC_CC_MODE_FIRST = 120 };   // global (channel mode)
enum { SC_EV_NOTE_OFF = 0x80, SC_EV_NOTE_ON = 0x90, SC_EV_CC = 0xB0, SC_EV_CLOCK = 0xF8,
       SC_EV_POLY_AT = 0xA0,   // a key's pressure (d1 the note, d2 0..127): the melodica's breath
       SC_EV_CHAN_AT = 0xD0,   // the channel's pressure (d1 0..127): every held note's
       SC_EV_RSVD1 = 0x01,    // internal: retired (the one-shot trigger, v2-slim); never posted
       SC_EV_MELO = 0x02,     // internal: SC_TRACK_SYNTH, a melodica control: d1 = SC_MELO_* (synth.h), d2 its value
       SC_EV_CLASH = 0x03,    // internal: clash command, d1 = SC_CLASH_* command, d2 its argument (clash.h)
       SC_EV_ROUTE = 0x04,    // internal: channel-table command, applied by midi_route.c, never reaches the engine
       SC_EV_TEMPO = 0x05,    // internal: the tempo seam (clocksrc.h), bpm_x100 = d1 << 8 | d2; INT clock only
       SC_EV_BPM = 0x06,      // internal: audio BPM command (bpm.h), d1 = SC_BPM_CMD_*, d2 its argument
       SC_EV_CALLOUT = 0x07,  // internal: a speech callout (speech_cfg.h), d1 = SC_CALL_* (0 none), d2 1: forced (no anti-repeat)
       SC_EV_START = 0xFA, SC_EV_CONTINUE = 0xFB, SC_EV_STOP = 0xFC };   // MIDI transport (clocksrc.h)

// One ring core for every depth (a power of two); each queue type pairs a header with its own storage.
typedef struct {
    volatile uint32_t head, tail;   // head: producer writes; tail: consumer writes
    uint32_t dropped;
} sc_evq_hdr;
uint32_t sc_ring_count(const sc_evq_hdr *h);
int      sc_ring_push(sc_evq_hdr *h, sc_event *buf, uint32_t len, const sc_event *e);   // 0 when full (counted)
int      sc_ring_pop(sc_evq_hdr *h, const sc_event *buf, uint32_t len, sc_event *e);    // 0 when empty

typedef struct { sc_evq_hdr h; sc_event buf[SC_EVQ_LEN]; } sc_evq;              // keys in, MIDI in
typedef struct { sc_evq_hdr h; sc_event buf[SC_EVQ_OUT_LEN]; } sc_evq_out;      // one per MIDI out port

void     sc_evq_init(sc_evq *q);
uint32_t sc_evq_count(const sc_evq *q);
uint32_t sc_evq_room(const sc_evq *q);
int      sc_evq_push(sc_evq *q, const sc_event *e);   // 0 when full (drop counted)
int      sc_evq_pop(sc_evq *q, sc_event *e);          // 0 when empty
const sc_event *sc_evq_peek(const sc_evq *q);       // oldest event or NULL; consumer only
void     sc_evq_drop(sc_evq *q);                     // discard the peeked event
static inline void     sc_evq_out_init(sc_evq_out *q) { q->h.head = q->h.tail = q->h.dropped = 0; }
static inline uint32_t sc_evq_out_count(const sc_evq_out *q) { return sc_ring_count(&q->h); }
static inline uint32_t sc_evq_out_room(const sc_evq_out *q) { return SC_EVQ_OUT_LEN - sc_ring_count(&q->h); }
static inline int sc_evq_out_push(sc_evq_out *q, const sc_event *e) { return sc_ring_push(&q->h, q->buf, SC_EVQ_OUT_LEN, e); }
static inline int sc_evq_out_pop(sc_evq_out *q, sc_event *e) { return sc_ring_pop(&q->h, q->buf, SC_EVQ_OUT_LEN, e); }
#endif
