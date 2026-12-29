// SPDX-License-Identifier: MPL-2.0
// The dub siren (LFO's; CC 18 its trigger), built as the hardware ones are: an audio oscillator on one of three base
// pitches (TUNE), its pitch swung by an LFO at one of three rates, or, in the fourth RATE position (MANUAL), by a
// manual envelope the two MANUAL MODULATION switches drive (OCT- / OCT+), and one of four tones (MODE, A-D on a panel):
//   A SINE 1  the classic tone, fat and smooth: a sine with a sine an octave under it; a sine LFO, up to an octave up
//   B SINE 2  rawer and meaner, thinner with bite: the sine driven into a soft clip; a square LFO, an octave up and back
//   C TEST    THE BEEP: a plain sine at the base pitch, keyed on and off by a square LFO
//   D SQUARE  high-low: a triangle's pitch switched a fifth up and back by a square LFO
// The lickshot modes (E-H, the 90s sound system's specials) fire a shot each LFO cycle (RATE its repeat, TEMPO SYNC
// it on the grid; a shot longer than the cycle squeezed into 95 % of it), each a short table of breakpoints (time,
// pitch as a ratio of TUNE's, tone and noise levels), its pitch and levels worked out every SC_SIREN_CTRL samples:
//   E LASER   the laser gun: a square zapped down from two octaves over the pitch to one under, ~180 ms
//   F GUN     the machine gun: a burst of shots at 16 a second (a noise crack, a body falling an octave), ~400 ms
//   G HORN    the synth air horn: a narrow pulse and one an octave up (a hair sharp), dark, each blast falling
//             ~5 semitones onto the pitch (as sfx.c's AIRHORN), ~1 s
//   H RICO    the pistol ricochet: a crack, then the whistle from 4 x the pitch falling away (as sfx.c's RICOCHET), ~1.8 s
//   I CLASSIC the original LFO siren: a sine falling an octave in 1 s from the pitch, under a triangle wobble
//             (+-3 semitones) at the RATE
// MANUAL (E-I): a fire plays one shot; an OCT+ press another (E: OCT- a rising zap); F held: rapid fire; G holds its
// blast while the trigger does (OCT+ a re-blast); I: OCT+ falls again from the top.
// FINE (ALGO): TUNE's pitch moved in quarter semitones, -21 .. +20 (about -5 .. +5 semitones).
// MANUAL (the LFO stopped): A and D take both switches (UP held: up, an octave for A, a fifth for D; DOWN held: down,
// an octave under / a fifth under; neither: back to the base pitch; A glides, D steps), B and C take UP alone (held:
// the octave up / the beep on). The trigger holds the tone as long as it's on (no time limit: a latched LFO); a release
// rings out in SC_SIREN_RELEASE. A level ramp (CC 19) sits after it. Peak <= -17 dBFS. A tone change while it sounds
// passes through silence (~2 ms each way: no click). No heap or logging; 32-bit only (the LFO steps worked out at init).
#ifndef SC_SIREN_H
#define SC_SIREN_H
#include <stdint.h>
#include "ramp.h"
#include "osc.h"
#include "clock.h"
#define SC_SIREN_PEAK    4600     // -17 dBFS
#define SC_SIREN_ATTACK  256u     // samples (~6 ms)
#define SC_SIREN_RELEASE 2048u    // samples (~46 ms)
enum { SC_SIREN_IDLE, SC_SIREN_ON, SC_SIREN_REL };
enum { SC_SIREN_LOW, SC_SIREN_MID, SC_SIREN_HIGH, SC_SIREN_TUNES };                    // TUNE
enum { SC_SIREN_SINE1, SC_SIREN_SINE2, SC_SIREN_TEST, SC_SIREN_SQUARE,                // MODE: A-D, the sirens;
       SC_SIREN_LASER, SC_SIREN_GUN, SC_SIREN_HORN, SC_SIREN_RICO, SC_SIREN_CLASSIC,     // E-I;
       SC_SIREN_JUMP, SC_SIREN_MODES };   // J: no siren tone: its trigger fires the sfx engine's JUMP (engine.c)
#define SC_SIREN_FINE_MIN (-21)
#define SC_SIREN_FINE_MAX 20
#define SC_SIREN_CTRL 16u         // samples: a lickshot's control step
enum { SC_SIREN_SLOW, SC_SIREN_MEDIUM, SC_SIREN_FAST, SC_SIREN_MANUAL, SC_SIREN_RATES }; // LFO RATE
#define SC_SIREN_LFOS    3u       // the LFO's rates (MANUAL stops it)
// TEMPO SYNC (SELECT on the SIREN bank; CC 110's low half of each quarter off, high half on): the LFO RATE's SLOW,
// MEDIUM and FAST become one cycle a 1/4, 1/8 and 1/16 note at the clock's tempo, the phase locked to the clock (a fire
// lands on the grid; drift pulled in a block at a time). MANUAL still stops the LFO
#define SC_SIREN_SYNC_TICKS {24u, 12u, 6u}   // a cycle, clock ticks (SC_PPQN a beat): 1/4, 1/8, 1/16
#define SC_SIREN_MAN_DOWN 1u      // the manual switches held (sc_siren_manual): OCT-, OCT+
#define SC_SIREN_MAN_UP   2u
#define SC_SIREN_NOTES   {67u, 74u, 81u}    // TUNE: G4 392 Hz, D5 587 Hz, A5 880 Hz
#define SC_SIREN_HZ100   {60u, 200u, 700u}  // the LFO: 0.6, 2 and 7 Hz
SC_AI int sc_siren_shot(uint32_t mode) { return mode >= SC_SIREN_LASER && mode <= SC_SIREN_RICO; }   // E-H
SC_AI int sc_siren_square_lfo(uint32_t mode) { return mode != SC_SIREN_SINE1 && mode != SC_SIREN_CLASSIC; }
SC_AI int sc_siren_both_switches(uint32_t mode) { return mode == SC_SIREN_SINE1 || mode == SC_SIREN_SQUARE || mode == SC_SIREN_LASER; }   // A, D, E
// CC 108 (TUNE with FINE): 42 values a TUNE, FINE + 21 within it; CC 109 (MODE): 14 values a mode (J: 126-127, the rest)
SC_AI uint32_t sc_siren_tune_cc(uint32_t t, int32_t f) { return t * 42u + (uint32_t)(f + 21); }
SC_AI uint32_t sc_siren_mode_cc(uint32_t m) { return m * 14u + 7u > 127u ? 127u : m * 14u + 7u; }
typedef struct {
    uint32_t phase, sub, lfo, base;    // base: TUNE's phase increment
    uint32_t lfo_inc[SC_SIREN_LFOS], inc;   // inc: the LFO's step now (RATE's, or TEMPO SYNC's)
    int32_t  mod, gate;                // Q23 (Q15 << 8): the manual envelope (-1 .. 1); the tone's key (0 .. 1)
    int32_t  st_glide, st_back;        // the manual envelope's steps a sample (Q23): SINE 1's glide, its way back
    sc_ramp  env, level;               // level: CC 19 (ramped); default unity
    uint8_t  stage, tune, mode, rate, man, next;   // next: the tone asked for (taken through silence)
    uint8_t  sync, relock;             // TEMPO SYNC on; relock: snap the phase at the next sc_siren_sync
    int8_t   fine;                     // FINE: quarter semitones
    uint8_t  shot, inv;                // a lickshot playing (0: done, silent till the next); inv: E's rising zap
    uint8_t  kc;                       // samples left in the control step
    uint8_t  press;                    // a manual switch pressed since the last control step (SC_SIREN_MAN_*)
    uint32_t sq, sms;                  // the shot's time: ms Q16; its step a sample (squeezed into the cycle)
    uint32_t ms_q16;                   // 1 ms a sample, Q16 (65536000 / rate)
    uint32_t k_inc; int32_t d_inc;     // the lickshot's pitch now and its step a sample (across a control step)
    int32_t  k_tone, d_tone, k_nz, d_nz;   // ...its tone's and noise's levels (Q15 << 8), the same
    uint32_t noise; int32_t lp;        // the noise's state; G's one-pole low-pass
    uint32_t fq, fstep;                // I's fall: 0 .. 2^16 (the pitch .. an octave under), its step a sample
    uint32_t hits;
    const uint32_t *tab;
} sc_siren;
void sc_siren_init(sc_siren *s, const uint32_t *tab, uint32_t rate);   // MID, SINE 1, MEDIUM
void sc_siren_fire(sc_siren *s, uint8_t vel);    // the trigger on: from the level now (a re-fire cannot click)
void sc_siren_release(sc_siren *s);              // the trigger off: SC_SIREN_RELEASE (the manual switches let go)
void sc_siren_stop(sc_siren *s);                 // a stop (all notes off, a clash's end): out in SC_RAMP_LEN x 4
void sc_siren_silence(sc_siren *s);              // panic: off at gain 0, now
void sc_siren_set_level(sc_siren *s, int16_t q15);
void sc_siren_set_tune(sc_siren *s, uint32_t t);   // out of range: ignored
void sc_siren_set_mode(sc_siren *s, uint32_t m);
void sc_siren_set_rate(sc_siren *s, uint32_t r);
void sc_siren_set_fine(sc_siren *s, int32_t f);   // quarter semitones, clamped to SC_SIREN_FINE_MIN .. MAX
void sc_siren_manual(sc_siren *s, uint32_t sw, int on);   // a manual switch (SC_SIREN_MAN_*) held or let go
void sc_siren_set_sync(sc_siren *s, int on);     // TEMPO SYNC on / off
void sc_siren_sync(sc_siren *s, const sc_clock *c);   // once a block, before the render: synced, the LFO's step and
                                                      // phase from the clock (its tick and remainder); off: nothing
int  sc_siren_quiet(const sc_siren *s);
void sc_siren_render(sc_siren *s, int32_t *acc, uint32_t n);   // adds into acc (32-bit)
#endif
