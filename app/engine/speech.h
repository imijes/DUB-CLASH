// SPDX-License-Identifier: MPL-2.0
// Speech callouts: a TMS5220-style LPC voice (energy, pitch, ten reflection coefficients) speaking baked clips.
// Written for DUB CLASH (no Speak37 code or data); the chip's coding tables are MAME's (BSD-3-Clause, CREDITS.md).
// A clip is a bit stream of frames, MSB first: E 4 (0 silence, 15 stop), R 1 (repeat: keep the K's), P 6 (0
// unvoiced), then unless R: K1 5, K2 5, K3 4, K4 4, and when voiced K5..K7 4, K8..K10 3. A frame is SC_SPEECH_FRAME
// samples at 8 kHz (10 ms: the encoder's, .staging/speech/, not the chip's 25 ms), its values glided over
// SC_SPEECH_SUB steps (the K's and pitch jump where the voicing changes or out of silence). The 8 kHz output is
// DC-blocked, upsampled linearly, one-pole low-passed, enveloped (declick ramps in and out) and capped at
// SC_SPEECH_PEAK (-11 dBFS). No heap or logging; 32-bit only, and frames are parsed once each.
#ifndef SC_SPEECH_H
#define SC_SPEECH_H
#include <stdint.h>
#include "ramp.h"
#include "speech_cfg.h"
#define SC_SPEECH_PEAK  9200      // -11 dBFS (hw 2026-12-23: +6 dB from -17, the callouts too quiet over the riddim)
#define SC_SPEECH_GAIN  14400     // Q15 (+6 dB with the cap; 7200 before: -2 dB from 9000, real clips met the cap on 1.7% of samples): the lattice's full scale (+-32767) to the output, before the cap
#define SC_SPEECH_RATE  8000u
#define SC_SPEECH_FRAME 80u       // samples at 8 kHz: 10 ms
#define SC_SPEECH_SUB   8u        // glide steps a frame
#define SC_SPEECH_K     10u
typedef struct { const uint8_t *bits; uint16_t nbits, gain; } sc_speech_clip;   // gain: Q12 (0 or 4096 unity; the bake's level match)
typedef sc_speech_clip sc_speech_call[SC_CALL_VARIANTS];   // a callout's phrases, the baked ones first
typedef struct {
    const sc_speech_clip *c;
    uint32_t pos;                              // bit cursor
    int16_t  k[SC_SPEECH_K], kd[SC_SPEECH_K], kt[SC_SPEECH_K];   // Q15: now, glide step, target
    int16_t  b[SC_SPEECH_K];                   // the lattice's backward state
    int16_t  e, ed, et, p, pd, pt;             // energy (Q4) and pitch period (samples, Q4): now, step, target
    uint16_t pcount, lfsr;
    uint8_t  sub, left, ending;                // glide step in the frame, samples to the next, the stop frame read
    uint8_t  stopping;
    uint32_t ph, step;                         // upsampler: Q16 phase, 8 kHz / rate
    int32_t  prev, cur, dcx, dcy, lp, lpa;
    sc_ramp  env, level;
    uint8_t  vlast[SC_CALL_N];                 // each callout's last phrase said (+1; 0 none yet)
    uint32_t hits;
} sc_speech;
void sc_speech_init(sc_speech *s, uint32_t rate);
void sc_speech_say(sc_speech *s, const sc_speech_clip *c);   // null / empty: ignored; again: starts over, no click
int  sc_speech_fire(sc_speech *s, uint8_t id);  // a catalog callout (speech_cfg.h), one of its phrases: 0 if none / not baked / out of range
int  sc_speech_baked(uint8_t id);               // the callout has words in this build
uint32_t sc_speech_phrases(uint8_t id);         // ...how many phrases (0: none baked)
int  sc_speech_say_phrase(sc_speech *s, uint8_t id, uint32_t v);   // its phrase v now: 0 if there is none
#ifdef SC_SPEECH_TEST
void sc_speech_test_table(const sc_speech_call *t);   // host tests: words for the catalog (SC_CALL_N entries); 0 unbinds
#endif
void sc_speech_stop(sc_speech *s);               // out in SC_RAMP_LEN x 4
void sc_speech_silence(sc_speech *s);            // panic: off at gain 0, now
void sc_speech_set_level(sc_speech *s, int16_t q15);
int  sc_speech_quiet(const sc_speech *s);
void sc_speech_render(sc_speech *s, int32_t *acc, uint32_t n);   // adds into acc (32-bit)
#endif
