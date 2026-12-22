// SPDX-License-Identifier: MPL-2.0
// The groove: the bass and the dub drums played by a compact one-bar pattern (16 sixteenth steps) off the engine's
// deterministic tick clock, with the skank / bubble organ, the piano chop (skank.h), the guitar chop (guitar.h) and a dub siren (siren.h) on top, through a ramped level and a transport fader, summed into the engine's dry block (so the
// dub send hears it). The clash drives it like the riddim deck: a round start plays it from step 0, a reload pulls
// it (fade), a round end or abort fades it, a panic silences it. By default (AUTO) it plays only when the bank has
// no riddim: a round never starts silent. No heap, logging or waits; 32-bit only.
#ifndef SC_GROOVE_H
#define SC_GROOVE_H
#include <stdint.h>
#include "bass.h"
#include "drums.h"
#include "skank.h"
#include "siren.h"
#include "guitar.h"
#include "clock.h"
#include "voice_bus.h"
#define SC_GROOVE_STEP_TICKS (SC_PPQN / 4u)   // a sixteenth
#define SC_GROOVE_STEPS      16u
#define SC_GROOVE_LEVEL_Q15  23170            // default level -3 dB
#define SC_GROOVE_FADE       4096u            // samples: the pull-up / stop fade (as the riddim's)
#define SC_GROOVE_FILL_BARS  4u               // a phrase: its last bar ends in a fill
#define SC_GROOVE_FILL_STEP  12u              // the fill: a timbale on each sixteenth of the last beat, falling
#define SC_GROOVE_SIREN_PHRASES 2u            // the dub siren: once every 2 phrases (8 bars), in the last bar,
#define SC_GROOVE_SIREN_STEP 8u               // from beat 3; the next downbeat releases it
// bass steps: a note (2..127) retriggers, SC_GB_SLIDE | note glides legato into it, TIE holds, REST releases
enum { SC_GB_REST = 0, SC_GB_TIE = 1, SC_GB_SLIDE = 0x80 };
// skank: a chord stab on each set bit, chord[0] in the bar's first half, chord[1] in the second; bubble: an organ
// note per step (0 rests); keys: a piano stab on each set bit, keys_chord[0] / [1] by half as the skank's;
// gtr: a guitar chop on each set bit, gtr_chord[0] / [1] by half; line: the stuck line's note per step (0 rests)
typedef struct { uint16_t lane[SC_DRUM_LANES]; uint8_t wave; uint8_t bass[SC_GROOVE_STEPS];
                 uint16_t skank; uint8_t chord[2][SC_SKANK_NOTES]; uint8_t bubble[SC_GROOVE_STEPS];
                 uint16_t keys; uint8_t keys_chord[2][SC_SKANK_NOTES]; uint8_t keys_vel;
                 uint16_t gtr; uint8_t gtr_chord[2][SC_GUITAR_NOTES]; uint8_t line[SC_GROOVE_STEPS]; } sc_groove_pat;
enum { SC_GROOVE_ONE_DROP, SC_GROOVE_STEPPERS, SC_GROOVE_PATS };
#define SC_GROOVE_REC SC_GROOVE_PATS          // pat: the dub plate loaded (patrec.h), its bars in turn
enum { SC_GROOVE_AUTO, SC_GROOVE_ON };        // AUTO: only when the bank has no riddim; ON: always
// MIDI: CCs on the one-shot track's channel, after the riddim's 107/108: level, pattern (v >> 6), mode (v >= 64: ON),
// the organ's level inside the groove (0 off, 127 unity), the keys' level, the siren's, the guitar's (the same)
enum { SC_CC_GROOVE_LEVEL = 109, SC_CC_GROOVE_PAT = 110, SC_CC_GROOVE_MODE = 111, SC_CC_GROOVE_ORGAN = 112,
       SC_CC_GROOVE_KEYS = 113, SC_CC_GROOVE_SIREN = 114,
       SC_CC_GROOVE_GUITAR = 115 };
typedef struct {
    sc_bass  bass;
    sc_drums drums;
    sc_skank organ;
    sc_siren siren;
    sc_guitar guitar;
    sc_ramp  level, fader;
    uint32_t t0, next;            // the tick step 0 fell on; the next step number due
    uint8_t  pat, mode, playing;  // playing: steps fire (the fader may still be fading after a stop)
    uint8_t  rec_bars;          // the plate's bars (0: none)
    const sc_groove_pat *rec;     // its bars (a RAM slot the main loop fills: patrec.h), the audio thread's
    const sc_groove_pat *volatile rec_req;   // the main loop's: a filled slot to take at the next bar line
    volatile uint8_t rec_req_bars;           // (set before rec_req; the audio thread clears rec_req)
    uint32_t starts, steps, fills;
    int32_t  acc[SC_BLOCK];
} sc_groove;
void sc_groove_init(sc_groove *g, const uint32_t *pitch_tab, uint32_t rate);
void sc_groove_start(sc_groove *g, uint32_t tick);  // from step 0 at tick (declicked)
// a live bass note (the BASS track): the fader opens ramped (steps still off), so the stopped groove's mix keeps it
static inline void sc_groove_live_bass(sc_groove *g, uint8_t note, uint8_t vel) { sc_ramp_to(&g->fader, SC_Q15_ONE, SC_RAMP_LEN); sc_bass_note(&g->bass, note, vel, 0); }
void sc_groove_stop(sc_groove *g);                  // steps stop, bass released, fader to 0
void sc_groove_silence(sc_groove *g);               // panic: hard stop, settings kept
void sc_groove_set_pat(sc_groove *g, uint8_t pat);  // clamped (SC_GROOVE_REC with a plate in); at the next step
// main loop: hand the audio thread a filled plate slot (bars 1..8), taken at the next bar line (at once when the
// groove is still) and selected; 0 while an earlier one is still waiting (the slot it named is not to be touched)
int  sc_groove_rec(sc_groove *g, const sc_groove_pat *bars, uint8_t n);
void sc_groove_set_level(sc_groove *g, int16_t q15);   // ramped
int  sc_groove_quiet(const sc_groove *g);
void sc_groove_tick(sc_groove *g, uint32_t tick);   // audio thread, once a block: fires the steps due by tick
void sc_groove_mix(sc_groove *g, int16_t *dry, uint32_t n, uint32_t *clips);   // n <= SC_BLOCK
#endif
