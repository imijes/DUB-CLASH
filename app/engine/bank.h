// SPDX-License-Identifier: MPL-2.0
// Read-only MC/riddim bank (tools/bake_riddims.py schema 1) and a one-shot player on the voice bus.
// The bank stays where it is (flash/ROM, never copied to the pool); the loader only validates it and
// keeps a pointer. Invalid or absent bank -> empty bank: every trigger is rejected and counted (silence).
#ifndef SC_BANK_H
#define SC_BANK_H
#include <stdint.h>
#include "budgets.h"
#include "ramp.h"
#define SC_BANK_SCHEMA   1u
#define SC_BANK_HEAD     12u      // "SCRB", u16 schema, u16 count, u32 total_bytes
#define SC_BANK_ENTRY    12u      // u32 offset, u32 frames, u16 rate_hz, u16 flags
#define SC_BANK_LOOP     1u       // flags bit0: loops until its note-off, all-notes-off, a steal or a panic
#define SC_BANK_PCM8     2u       // flags bit1: signed 8-bit frames (a byte each), played as v * 256 (half the flash)
#define SC_SHOT_NOTE0    36u      // SC_TRACK_SHOT note-ons (MIDI channel 10 by default, midi_route.h): note 36 (C1, GM kick) is bank index 0, 37 index 1, and so on
#define SC_SHOT_BUS_Q15  16384    // one-shot on the bus at -6 dB: headroom over the saw voices
enum { SC_BANK_OK, SC_BANK_ABSENT, SC_BANK_ALIGN, SC_BANK_SIZE, SC_BANK_MAGIC, SC_BANK_VERSION, SC_BANK_BAD_ENTRY };
typedef struct { const void *pcm; uint32_t frames; uint16_t rate, flags; } sc_sample;   // pcm: int16, or int8 (PCM8)
typedef struct { const uint8_t *blob; uint32_t bytes; uint16_t count; } sc_bank;
// Not on the audio path (boot). blob must be 4-byte aligned, len <= SC_MC_BANK_BYTES. On error b is empty.
int sc_bank_load(sc_bank *b, const void *blob, uint32_t len);
int sc_bank_get(const sc_bank *b, uint32_t idx, sc_sample *s);   // 0 when out of range or empty

typedef struct {
    const sc_bank *bank;
    uint32_t rate;                   // engine rate
    const void *pcm;                 // int16 frames, or int8 with pcm8
    uint32_t frames, pos, frac, step;   // step: source frames per output sample, Q16 (nearest, no interp)
    uint32_t left, tail;             // output samples left; fade-out length at the end
    sc_ramp  amp;
    uint8_t  active, pending, p_idx, p_vel;
    uint8_t  idx, loop, fading;      // playing index; it loops; fading out (steal or stop: left counts down)
    uint8_t  pcm8;                   // its frames are 8-bit (SC_BANK_PCM8)
    uint32_t played, rejected;
} sc_shot;
void sc_shot_init(sc_shot *s, uint32_t rate, const sc_bank *bank);   // bank may be NULL (fallback)
void sc_shot_trigger(sc_shot *s, uint8_t idx, uint8_t vel);         // audio thread; steals via a ramp
void sc_shot_render(void *ctx, int16_t *out, uint32_t n);          // sc_render_fn
void sc_shot_release(sc_shot *s, uint8_t idx);   // note-off: a loop of idx fades out (one-shots play on)
void sc_shot_stop(sc_shot *s);                   // ramped stop of whatever plays, pending dropped
void sc_shot_silence(sc_shot *s);
int  sc_shot_quiet(const sc_shot *s);
#endif
