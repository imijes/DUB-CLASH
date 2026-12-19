// SPDX-License-Identifier: MPL-2.0
// Sub/bass monosynth: one voice, sine / triangle / PolyBLEP saw (osc.h) through a one-pole low-pass (fx.h), an
// attack/decay envelope on the shared ramp (attack, decay to a held floor, ramped release) and exponential glide.
// The phase never resets, so a retrigger or a glide cannot click; a wave change waits for silence (no jump between
// waveforms mid-note). No heap; 32-bit only.
#ifndef SC_BASS_H
#define SC_BASS_H
#include <stdint.h>
#include "ramp.h"
#include "osc.h"
#include "synth.h"                  // SC_WAVE_*
#define SC_BASS_PEAK    11585       // full velocity at -9 dBFS: headroom under the drums and the riddim
#define SC_BASS_ATTACK  128u        // samples (~3 ms)
#define SC_BASS_DECAY   8192u       // samples (~190 ms) down to the floor
#define SC_BASS_FLOOR   19661       // Q15 0.6 of the peak, held until the note-off
#define SC_BASS_RELEASE 512u        // samples (~12 ms)
#define SC_BASS_GLIDE   9           // per-sample glide shift (time constant 512 samples, ~12 ms)
enum { SC_BASS_IDLE, SC_BASS_ATK, SC_BASS_DEC, SC_BASS_REL };
typedef struct {
    uint32_t phase, inc, tgt;       // tgt: the note's increment, inc glides to it
    sc_ramp  env; sc_lp1 f;
    int16_t  peak, cut;             // the note's envelope peak; the low-pass coefficient (Q15)
    uint8_t  note, stage, wave, want;   // want: the wave asked for, taken while silent
    uint32_t notes;                 // notes started (retriggers and glides)
    const uint32_t *tab;            // the synth's pitch table (osc.h)
} sc_bass;
void sc_bass_init(sc_bass *b, const uint32_t *tab);
// slide: glide to the note without a new attack if one sounds (legato); else attack (from the level now: no jump)
void sc_bass_note(sc_bass *b, uint8_t note, uint8_t vel, int slide);
void sc_bass_off(sc_bass *b);                     // ramped release
void sc_bass_wave(sc_bass *b, uint8_t wave);      // SC_WAVE_*, clamped; now if silent, else after the release
void sc_bass_silence(sc_bass *b);                 // panic: off at gain 0, now
static inline int sc_bass_quiet(const sc_bass *b) { return b->stage == SC_BASS_IDLE; }
void sc_bass_render(sc_bass *b, int32_t *acc, uint32_t n);   // adds into acc (32-bit), n <= SC_BLOCK
#endif
