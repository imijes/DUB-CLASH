// SPDX-License-Identifier: MPL-2.0
// Round sections: bank-backed MC callouts and stabs cued by the clash. A round start (also a pull-up's restart)
// fires the callout; inside the round each phrase downbeat (every SC_SECTION_PHRASE ticks from the round start,
// the round's first excluded) fires the stab. Both are the bank's non-loop entries: the callout the first, the stab
// the second (the first again when there is one, or when the second is the record-rewind SFX: sc_section_avoid).
// On their own one-shot player (never stealing a stamp), through a ramped level (CC 116) and a fixed -9 dB trim,
// summed into the dry block (the dub send hears them). Absent bank, no non-loop entry, a slot gone after a bank
// change, or level 0: cues counted in missing, silent. A reload or an abort stops them (ramped), a round end lets
// the last ring out, a panic silences at once. No heap, logging or waits; 32-bit only.
#ifndef SC_SECTION_H
#define SC_SECTION_H
#include <stdint.h>
#include "bank.h"
#include "voice_bus.h"
#define SC_SECTION_NONE   0xFFu
#define SC_SECTION_PHRASE (4u * 96u)   // ticks: 4 bars of 4/4 at SC_PPQN 24
#define SC_SECTION_Q15    11585        // -9 dB into dry: under the groove, a bank peak at full scale -9 dBFS
#define SC_SECTION_CALLOUT_VEL 120u
#define SC_SECTION_STAB_VEL    104u
// MIDI: CC on the one-shot track's channel, after the groove's 109..115: the section cues' level (0 off, 127 unity)
enum { SC_CC_SECTION_LEVEL = 116 };
typedef struct {
    sc_shot  shot;
    sc_ramp  level;
    uint8_t  callout, stab, on;        // on: the phrase timer runs (a round is playing)
    uint32_t next;                     // the tick of the next stab
    uint32_t callouts, stabs, missing;
} sc_section;
void sc_section_init(sc_section *s, uint32_t rate);
void sc_section_bank(sc_section *s, const sc_bank *bank);   // silences it, takes the callout / stab slots
// the slots again with idx kept off the stab (the record-rewind SFX: no REWIND every phrase): the stab falls back
// to the callout, or to none if that is idx too. SC_SECTION_NONE: no slot avoided. Not silenced; cold path.
void sc_section_avoid(sc_section *s, uint8_t idx);
void sc_section_start(sc_section *s, uint32_t tick);        // a round start: the callout, the timer from tick
void sc_section_end(sc_section *s);                         // a round end: timer off, the last cue rings out
void sc_section_stop(sc_section *s);                        // reload / abort / all-notes-off: ramped stop
void sc_section_silence(sc_section *s);                     // panic: hard stop, settings kept
void sc_section_set_level(sc_section *s, int16_t q15);      // ramped
void sc_section_tick(sc_section *s, uint32_t tick);         // audio thread, once a block: stabs due by tick
// n <= SC_BLOCK; scratch: SC_BLOCK samples the caller lends (the riddim deck's, free once it has mixed)
void sc_section_mix(sc_section *s, int16_t *scratch, int16_t *dry, uint32_t n, uint32_t *clips);
static inline int sc_section_quiet(const sc_section *s) { return sc_shot_quiet(&s->shot); }
#endif
