// SPDX-License-Identifier: MPL-2.0
// The melodica: the keys' one voice (SC_VOICES of it), our own model of how a melodica works (synth.c), its sound
// tuned by ear against reference recordings (never part of the firmware). Breath is the intensity: each note's
// velocity at its start, the key's pressure (poly aftertouch) and the mod wheel (CC 1) adding to it while it sounds
// (BREATH sets how much). FILTER FREQ, Q, BREATH and LEVEL are the player's (GLO SYNTH: SC_EV_MELO); the trimmers
// (SC_MELO_T_*) are the voicing's, tuned by ear (on the synth's channel CC 44 picks one, CC 45 sets it: 64 as made).
// Headroom: a voice peaks well under 1/SC_VOICES of full scale at full breath and LEVEL 10; the bus saturates
// (saturates), never wraps. No heap or logging; float in the render (the FPU, fmath.h: no libm).
#ifndef SC_SYNTH_H
#define SC_SYNTH_H
#include <stdint.h>
#include "ramp.h"
#include "evq.h"
#include "osc.h"
#define SC_VOICES 4u
#define SC_MELO_NB 7u   // the body's filters (synth.c)

// the player's controls (SC_EV_MELO: d1 which, d2 its value), each clamped to its range
enum { SC_MELO_FREQ = 0, SC_MELO_Q = 1, SC_MELO_BREATH = 2, SC_MELO_LEVEL = 3, SC_MELO_NP = 4 };
#define SC_MELO_FREQ_N   54u      // FREQ's steps: 200 Hz x 2^(i / 8), 200 Hz .. 19 kHz
#define SC_MELO_FREQ_DEF 49u      // 14 kHz (the reference's 13.7 k)
#define SC_MELO_Q_LO     3u       // Q x 10: 0.3 .. 9.0
#define SC_MELO_Q_HI     90u
#define SC_MELO_Q_DEF    10u
#define SC_MELO_BR_HI    10u      // BREATH 0..10: how much pressure and the mod wheel add to a note's velocity
#define SC_MELO_BR_DEF   6u
#define SC_MELO_LV_HI    20u      // LEVEL 0..20 (10: as voiced)
#define SC_MELO_LV_DEF   10u
uint32_t sc_melo_freq_hz(uint32_t i);   // a FREQ step's Hz (the knob's display)
// the voicings (GLO SYNTH PRESET's): each a set of the trimmers below, the rest as made. BREATH's value carries one
// in its bits 4-6 (SC_EV_MELO SC_MELO_BREATH: breath | voicing << 4): a change sets every trimmer anew
enum { SC_MELO_V_STANDARD, SC_MELO_V_FAR_EAST, SC_MELO_V_MELLOW, SC_MELO_V_BREATHY, SC_MELO_V_REEDY, SC_MELO_V_WORN,
       SC_MELO_V_HONKY, SC_MELO_V_STACCATO, SC_MELO_NV };
#define SC_MELO_V_SHIFT 4u

// the voicing's trimmers (by ear, not kept: on the synth's channel CC 44 picks one (its index), CC 45 sets it 0..127,
// 64 as made; two CCs no other track or the FX use, so a shared channel (GROUP) moves nothing else)
enum { SC_MELO_T_BODY_F, SC_MELO_T_BODY_G, SC_MELO_T_BODY_Q, SC_MELO_T_NASAL_F, SC_MELO_T_NASAL_G, SC_MELO_T_LOW_F,
       SC_MELO_T_TOP_F, SC_MELO_T_RISE, SC_MELO_T_BLOOM, SC_MELO_T_SETTLE, SC_MELO_T_REL, SC_MELO_T_NOISE,
       SC_MELO_T_SCATTER, SC_MELO_T_BRIGHT, SC_MELO_T_VEL, SC_MELO_T_GAIN, SC_MELO_T_KEY, SC_MELO_T_BRT_F, SC_MELO_T_DUTY, SC_MELO_T_LIVE, SC_MELO_T_GAP, SC_MELO_T_SMEAR, SC_MELO_NT };
#define SC_MELO_CC_SEL 44u        // the trimmer CC 45 sets
#define SC_MELO_CC_VAL 45u

typedef struct {
    uint32_t phase, inc, age, noise;
    float    jit, jt;                                    // its waver: now, and where it heads (a chunk a step)
    float    fkey, kg;                                   // the key's limit on the breath's low-pass (Hz): the top's pure
                                                         // reeds; its level along the keys (the regulation)
    float    env, up, set, rel, m, mt, mvel, prs, amp;   // the reed's speaking, its swell, release; m the breath
    float    ic1, ic2, g, k;                             // the breath's low-pass (state variable): states, coefficients
    uint8_t  note, chan, active, pending;
    uint8_t  p_note, p_chan, p_vel;
} sc_voice;

typedef struct {
    sc_voice v[SC_VOICES]; uint32_t inc_tab[12], age, steals, rate;
    uint8_t  p[SC_MELO_NP], t[SC_MELO_NT], tsel, wheel, dirty, voice;   // voice: the voicing (SC_MELO_V_*)   // the player's controls, the trimmers (CC 44's pick), the
                                                       // mod wheel; a change
    float    fs, fc, q, breath, level;                 // ...as the render uses them (dirty: worked out at the next block)
    float    k_rise, k_up, k_set, k_rel, k_steal, k_m, noise, bloom, bright, scatter, vel_x, gain, key_n, fc_s, live, kick_a, kick_b, reed_g;
    uint32_t kick_d1, kick_d2;                         // the reed's two later puffs: offsets, of 2^32 a cycle (weights kick_a, _b)
    uint8_t  ap_on;
    float    ap_c[4], ap_x[4], ap_y[4];                // the chamber's phase smear: 4 first-order all-passes (SMEAR)
    float    body[SC_MELO_NB][7];                      // the reed chamber: its low cut, resonance, nasal peak, roll-off, ...
                                                       // (fmath.h's sc_bq each: synth.c; kept out of this header)
} sc_synth;

void sc_synth_init(sc_synth *s, uint32_t rate);                   // off-path: the pitch table, the voicing as made
void sc_synth_event(sc_synth *s, const sc_event *e);              // notes, pressure, CC 1 and the trimmers, SC_EV_MELO
void sc_synth_set(sc_synth *s, uint32_t what, uint32_t v);        // a control (SC_MELO_*), clamped
void sc_synth_release_all(sc_synth *s);   // every voice to its release (all notes off)
void sc_synth_silence(sc_synth *s);                          // panic: every voice off, now
int  sc_synth_quiet(const sc_synth *s);                      // 1: nothing sounding or pending
void sc_synth_render(void *ctx, int16_t *out, uint32_t n);        // sc_render_fn (RAM code: call sc_synth_voice first)
void sc_synth_voice(sc_synth *s);   // XIP: a changed control or trim worked out (before the render, outside the RAM code)
void sc_synth_render_voiced(sc_synth *s, int16_t *out, uint32_t n);   // XIP: both (the host tests, the tools)
#endif
