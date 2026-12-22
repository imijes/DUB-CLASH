// SPDX-License-Identifier: MPL-2.0
// A dub plate: a riddim as a pattern record, made off the FM-1 (the site's dub-plate page, app/web/dubplate/:
// MIDI in, chords, voicings and an optional line worked out there) and sent over SysEx into a RAM slot, where the
// groove's own voices play it (groove.h, SC_GROOVE_REC). Nothing of the source travels: no MIDI, no names or
// terms (those stay in the page's export manifest). Pure: no heap, log or waits; the receiver (app.c) is the main
// loop's, the handoff to the audio thread a single word (sc_groove_rec).
//
// The record, version 1, little-endian (SC_PATREC_HEAD + SC_PATREC_BAR_BYTES a bar + a CRC-32):
//   0  'D' 'P' version bars(1..SC_PATREC_BARS) bpm(40..240, the page's: shown, not applied) wave keys_vel flags(0)
//   8  lane[SC_DRUM_LANES] u16 (bit i: step i), the drums, every bar alike
//   20 skank u16, keys u16, gtr u16: the organ's, the keys' and the guitar's chop steps, every bar alike
//   26 each bar: bass[16] (groove.h SC_GB_*), chord[2][3], keys_chord[2][3], gtr_chord[2][3] (a chord a half bar),
//      bubble[16], line[16] (0: none; a note 24..108)
//   .. u32 CRC-32 (IEEE, as zlib's) of all before it
// SysEx (app.c): F0 7D 53 43 50 cmd .. F7: 01 BEGIN (length, 3 x 7 bits), 02 DATA (offset, 3 x 7 bits, then the
// bytes packed 7 in 8: a byte of high bits, then up to 7), 03 END [slot] (check, load and keep it in the
// crate: slot 0..3, or none/7F the first empty, else the oldest), 04 SELECT (the plate again), 05 RECALL slot (the
// crate's record into the groove, at the next bar line or at once when still), 06 CLEAR slot (7F: all);
// each answered F0 7D 53 43 50 10 cmd status F7 (SC_PATREC_OK ..).
#ifndef SC_PATREC_H
#define SC_PATREC_H
#include <stdint.h>
#include "groove.h"
#define SC_PATREC_BARS       8u
#define SC_PATREC_HEAD       26u
#define SC_PATREC_BAR_BYTES  66u
#define SC_PATREC_MAX        (SC_PATREC_HEAD + SC_PATREC_BARS * SC_PATREC_BAR_BYTES + 4u)   // 558
#define SC_PATREC_VERSION    1u
enum { SC_PATREC_OK, SC_PATREC_E_SIZE, SC_PATREC_E_MAGIC, SC_PATREC_E_CRC, SC_PATREC_E_FIELD, SC_PATREC_E_BUSY,
       SC_PATREC_E_ORDER, SC_PATREC_E_NONE };
typedef struct { uint8_t bars, bpm; sc_groove_pat bar[SC_PATREC_BARS]; } sc_patrec;
uint32_t sc_patrec_crc(const uint8_t *p, uint32_t n);
uint32_t sc_patrec_size(uint32_t bars);                // the record's bytes for bars (0 if out of range)
// checks rec (n bytes) and decodes it into out: SC_PATREC_OK, else an error and out untouched
int sc_patrec_decode(const uint8_t *rec, uint32_t n, sc_patrec *out);
// the record for p (host tests, and the format's other half): its length, 0 if buf (cap) is too small
uint32_t sc_patrec_encode(const sc_patrec *p, uint8_t *buf, uint32_t cap);
// SysEx's 7-in-8 packing: in (n bytes) to out; the packed length
uint32_t sc_patrec_pack7(const uint8_t *in, uint32_t n, uint8_t *out);
uint32_t sc_patrec_unpack7(const uint8_t *in, uint32_t n, uint8_t *out, uint32_t cap);   // 0 if it would overrun
// The record crate (RAM, the main loop's; no heap, no store writes): received records kept whole as they were
// checked (encoded, so an 8-bar plate costs 558 B here, not the 730 B it decodes to), recalled by decoding into the
// groove's staging slot (app.c). The groove plays its own decoded copy: a slot can be overwritten or cleared any time.
#define SC_PATREC_CRATE 4u
#define SC_PATREC_ANY   0x7Fu               // put: the first empty slot, else the oldest; clear: every slot
typedef struct {
    uint32_t seq, at[SC_PATREC_CRATE];      // put order (0: empty), for the oldest
    uint16_t len[SC_PATREC_CRATE];          // 0: empty
    uint8_t  rec[SC_PATREC_CRATE][SC_PATREC_MAX];
} sc_patrec_crate;
void sc_patrec_crate_init(sc_patrec_crate *c);
// keeps rec (n bytes, already decoded once: not checked again) in slot (< SC_PATREC_CRATE or SC_PATREC_ANY):
// the slot used, -1 if n or slot is out of range
int  sc_patrec_crate_put(sc_patrec_crate *c, uint8_t slot, const uint8_t *rec, uint32_t n);
const uint8_t *sc_patrec_crate_get(const sc_patrec_crate *c, uint8_t slot, uint32_t *n);   // 0: empty or no slot
void sc_patrec_crate_clear(sc_patrec_crate *c, uint8_t slot);
uint8_t sc_patrec_crate_used(const sc_patrec_crate *c);   // bit i: slot i holds a record
#endif
