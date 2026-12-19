// SPDX-License-Identifier: MPL-2.0
// Minimal polyphonic test voice (saw) on the shared ramp: attack/release/steal are all declicked.
// Headroom: each voice peaks at 1/SC_VOICES of full scale, so a full chord cannot clip the bus.
#ifndef SC_SYNTH_H
#define SC_SYNTH_H
#include <stdint.h>
#include "ramp.h"
#include "evq.h"
#define SC_VOICES 4u
#define SC_VOICE_HEADROOM_SHIFT 2   // log2(SC_VOICES)
_Static_assert((1u << SC_VOICE_HEADROOM_SHIFT) == SC_VOICES, "voice headroom must match SC_VOICES");

typedef struct {
    uint32_t phase, inc, age;
    uint8_t  note, chan, active, pending;   // pending: retrigger once the steal ramp lands on 0
    uint8_t  p_note, p_chan, p_vel;
    sc_ramp  amp;
} sc_voice;

typedef struct { sc_voice v[SC_VOICES]; uint32_t inc_tab[12], age, steals; } sc_synth;

void sc_synth_init(sc_synth *s, uint32_t rate);                   // off-path: builds the pitch table
void sc_synth_event(sc_synth *s, const sc_event *e);              // note on/off; others ignored
void sc_synth_release_all(sc_synth *s);   // every voice to its ramped release (all notes off)
void sc_synth_silence(sc_synth *s);                          // panic: every voice off at gain 0, now
int  sc_synth_quiet(const sc_synth *s);                      // 1: nothing sounding or pending
void sc_synth_render(void *ctx, int16_t *out, uint32_t n);        // sc_render_fn
#endif
