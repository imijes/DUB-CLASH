// SPDX-License-Identifier: MPL-2.0
// HOME-mode dub gestures (free-play training): the FX controls' CC deltas read as the four building blocks
// (TAKEAWAY, THROW, WARP, RESET), each a named move scored against the clock's beat phase (cauto's tick in the beat:
// the eighth-note grid, beats and offbeats), and three signature combos that preempt the single move that completes
// them. Main loop only (app.c home mode): fed after the fact, never on the render path; no heap, locks, logging or
// store writes; 32-bit integer only.
#ifndef SC_GESTURE_H
#define SC_GESTURE_H
#include <stdint.h>

enum { SC_GB_TAKEAWAY, SC_GB_THROW, SC_GB_WARP, SC_GB_RESET, SC_GB_N };   // the building blocks
enum { SC_GM_NONE,                                                // the moves: singles (tier 1-2), then the combos
       SC_GM_DROPOUT, SC_GM_HPF_SWEEP, SC_GM_ECHO_THROW, SC_GM_SPRING_SPLASH, SC_GM_TAPE_GLIDE, SC_GM_PHASER_SWEEP,
       SC_GM_FB_SWELL, SC_GM_SIREN_STAB, SC_GM_PULL_UP, SC_GM_SLAM_BACK, SC_GM_FREEZE_DROP,
       SC_GM_SINGLES,
       SC_GM_TUBBY = SC_GM_SINGLES, SC_GM_BLACK_ARK, SC_GM_WHEEL,   // (3 the first: their ids kept)
       SC_GM_VERSION, SC_GM_DEAD_AIR, SC_GM_TUBBY_QA, SC_GM_METRIC_FLIP, SC_GM_ARK_SWELL, SC_GM_HALF_TIME,
       SC_GM_BERLIN, SC_GM_ONE_DROP, SC_GM_CHOP_THROW, SC_GM_SIREN_CHOP, SC_GM_SATAN, SC_GM_TUBBY_DROP,
       SC_GM_N };
// CHOP THROW: the MIDS kill let go (SLAM BACK) and back on (DROP-OUT) inside SC_GEST_CHOP_WIN_MS, a vocal chop caught in
// the echo: only while its longest head is at least SC_GEST_CHOP_MS late and INTENSITY at least SC_GEST_CHOP_FB (Q14;
// 14,449: INTENSITY 80 of 127, x 0.88), as sc_gest_echo last said
#define SC_GEST_CHOP_WIN_MS 1500u
#define SC_GEST_CHOP_MS     300u
#define SC_GEST_CHOP_FB     14449u
// SIREN CHOP: the dub siren chopped while its pitch bends: SC_GEST_SCHOP_TAPS taps of its trigger (CC 18, each held at
// most SC_GEST_SCHOP_TAP_MS, each press inside SC_GEST_SCHOP_GAP_MS of the last) with a MANUAL MODULATION switch held
// (CC 111 / 112) through every one, and only a switch that bends the tone (sc_gest_siren's mask: MANUAL's LFO RATE;
// A and D both, B and C OCT+ alone). Its own detector (a stab's cooldown keeps repeats out of the combo table)
#define SC_GEST_SCHOP_TAPS   3u
#define SC_GEST_SCHOP_TAP_MS 250u
#define SC_GEST_SCHOP_GAP_MS 450u
// The Dub Clash catalog (1-46): each a named technique the landing single resolves to (gesture.c TECH / RES), from its
// primitive move (above), the control, the move before it and the beat it lands on. No detector of its own: the 4
// blocks and the 11 primitives do the reading. SC_GT_ST_*: LIVE its own control / phase signature; ALIAS resolved by
// phase and context on a shared primitive (its nuance not checked); STUB a control not exposed yet (never resolved).
#define SC_GT_N 46u
enum { SC_GT_ST_LIVE, SC_GT_ST_ALIAS, SC_GT_ST_STUB };
// metric phase masks (a landing's: the beat it is within the grace of, or the eighth's "&"): beats 1-4, then the &
enum { SC_GP_B1 = 1, SC_GP_B2 = 2, SC_GP_B3 = 4, SC_GP_B4 = 8, SC_GP_AND = 16,
       SC_GP_DOWN = SC_GP_B1 | SC_GP_B3, SC_GP_OFF = SC_GP_B2 | SC_GP_B4, SC_GP_TURN = SC_GP_B3 | SC_GP_B4,
       SC_GP_BEATS = 15 };
enum { SC_GT_PERFECT, SC_GT_GOOD, SC_GT_LOOSE };                  // timing tiers: x1.5, x1.0, x0.5, times the chain's

#define SC_GEST_PERFECT_TICKS 2u    // within this many ticks (24 a beat) of a beat or an offbeat: PERFECT
#define SC_GEST_GOOD_TICKS    4u    // ...this many: GOOD (the grace window); further: loose / off-grid
#define SC_GEST_COOL_MS       800u  // the same move again inside this: not scored (one motion read twice, or a mash)
#define SC_GEST_REPEAT_MAX    4u    // a move scores this often in a run (each inside SC_GEST_REST_MS of the last); the next
                                    // starts its cooldown: not scored for SC_GEST_REST_MS, then a fresh run (spam, not flow)
#define SC_GEST_REST_MS       15000u
#define SC_GEST_COMBO_COOL_MS 4000u // a combo again inside this: not a combo (its steps scored as singles)
#define SC_GEST_HIST          4u    // the moves a combo looks back over (a combo landed stays, as a step of the next)
#define SC_GEST_CHAIN_MS      5000u // a move inside this of the last one scored: the chain goes on (HITS + 1)
#define SC_GEST_MULT_MAX      12u   // the chain's multiplier in quarters: x1.0 (4) + x0.25 a hit after the first, up to x3.0
#define SC_GEST_SLOTS         29u   // the controls watched
#define SC_GEST_ROUND_MAX     3u    // CLASH (rules on): a move or combo scores at most this often a round (as the 3 pull-ups);
                                    // each repeat in the round at half the last one's points
#define SC_GEST_GRACE_MS      100u  // the phase's grace window (in ticks at the tempo, 80-120 ms at reggae tempos)
#define SC_GEST_GRACE_MIN     2u
#define SC_GEST_GRACE_MAX     6u

typedef struct { uint8_t move, block, timing, combo, chain, mult, tech, phase; uint16_t points; } sc_gest_hit;
// mult: quarters; tech: the catalog's 1-46 (0 none), the single's or the combo's last step; phase: its target beat
// hit (x1.25 on the points; only with the bar known, sc_gest_bar)
typedef struct {
    uint8_t  v, ref, armed, ref_tick, seen, ref_beat;   // the last value; the window's start, a spike / gate held, its tick
                                        // (and beat); a value seen
    uint32_t ref_t;                     // the window's start (ms)
} sc_gest_slot;
typedef struct {
    sc_gest_slot s[SC_GEST_SLOTS];
    uint8_t  hist[SC_GEST_HIST];         // the last moves (newest first) and when they landed
    uint32_t hist_t[SC_GEST_HIST];
    uint8_t  hist_cc[SC_GEST_HIST];      // ...the CC each landed on
    uint8_t  echo;                       // the echo long and intense enough for CHOP THROW (sc_gest_echo); TUBBY DROP's too
    uint8_t  td_kill, td_req;            // TUBBY DROP: the bands killed (as the kills' CCs said); a request out (taken once)
    uint32_t td_at[4];                   // ...each band's kill (ms)
    uint8_t  sman, smask;                // SIREN CHOP: the manual switches held (1 DOWN, 2 UP); those that bend (sc_gest_siren)
    uint8_t  st_on, st_mod, st_n, st_tick, st_beat;   // ...the trigger down; a bending switch held at its press; the
                                         // taps so far; the run's first press (its tick, beat)
    uint32_t st_press, st_last;          // ...this press (ms); the last tap's press
    uint32_t last_t[SC_GM_N];            // each move's last scored landing (0: never)
    uint32_t cool_t[SC_GM_N];            // ...its cooldown's start (0: none): too many repeats
    uint8_t  reps[SC_GM_N];              // ...its scored landings this run
    uint8_t  cooled;                     // a move whose cooldown just started (the app's to say, then 0)
    uint32_t cools;                      // cooldowns started
    sc_gest_hit out;                     // the hit for the screen (out.move 0: none)
    uint32_t score, hits, spam, combos;  // score: the chain's (from 0 at each new trick, combo or chain)
    uint32_t chain_t;                    // the last scored landing (the chain's)
    uint8_t  chain;                      // its HITS so far
    uint8_t  rules;                      // CLASH's rules on (HOME: free play)
    uint8_t  uses[SC_GM_N];              // ...each move's and combo's scores this round
    uint32_t refused;                    // ...moves over their cap this round (not scored, counted)
    uint8_t  beat, grace, cc;            // the bar's beat (1-4, 0 unknown: no phase), its grace (ticks); the CC landing
} sc_gest;

void    sc_gest_init(sc_gest *g);
uint8_t sc_gest_timing(uint8_t tick_in_beat);     // SC_GT_* for a landing at this tick of the beat
// a control's new value (an FX CC: knob, button or MIDI) at ms, the clock at tick_in_beat: 1 if a hit is now out
int     sc_gest_cc(sc_gest *g, uint8_t cc, uint8_t v, uint32_t ms, uint8_t tick_in_beat);
int     sc_gest_take(sc_gest *g, sc_gest_hit *h);  // the newest hit, once (a combo preempts an untaken single)
void    sc_gest_round(sc_gest *g, int rules);       // a new round: the uses cleared; CLASH's rules on or off (HOME)
// before sc_gest_cc: the echo's longest active head (ms, 0: none) and its INTENSITY (Q14, PUSH's included)
void    sc_gest_echo(sc_gest *g, uint32_t delay_ms, uint32_t fb_q14);
// before sc_gest_cc: the siren's manual switches that bend its pitch now (SIREN CHOP): 1 DOWN | 2 UP, 0 none (not MANUAL)
void    sc_gest_siren(sc_gest *g, uint8_t mask);
// SATAN'S SCRUB: SEL's PULL-UP held, the stream rewound SC_GEST_SATAN_MS on end (the app times it): a combo of its own
#define SC_GEST_SATAN_MS 5000u
int     sc_gest_satan(sc_gest *g, uint32_t ms, uint8_t tick);
// TUBBY DROP: SUB, BASS, MIDS and TOPS all killed (CC 20-23, each its own DROP-OUT as before), the four kills inside
// SC_GEST_TDROP_WIN_MS, with the echo already long and intense (sc_gest_echo: CHOP THROW's SC_GEST_CHOP_MS and
// SC_GEST_CHOP_FB). sc_gest_cc reads it; sc_gest_tdrop_req hands the request on once (the app asks the engine, whose
// tubby.h gates, holds and restores it); sc_gest_special lands the combo once the engine took it
#define SC_GEST_TDROP_WIN_MS 2000u
int     sc_gest_tdrop_req(sc_gest *g);
int     sc_gest_special(sc_gest *g, uint8_t move, uint32_t ms, uint8_t tick);   // a combo its own detector read (SATAN, TUBBY DROP)
const char *sc_gest_name(uint8_t move);
const char *sc_gest_tag(uint8_t move);             // the lineage tag (combos) or the block (singles)
uint8_t sc_gest_callout(uint8_t move);             // its speech callout (speech_cfg.h SC_CALL_*), 0 none; a combo's forced
uint8_t sc_gest_block(uint8_t move);
// before sc_gest_cc: the clock's beat in the bar (0: beat 1) and tempo (bpm x 100, 0: the default grace); beat 0xFF: unknown
void    sc_gest_bar(sc_gest *g, uint8_t beat, uint32_t bpm_x100);
uint8_t sc_gest_phase(uint8_t beat, uint8_t tick_in_beat, uint8_t grace);   // SC_GP_* of a landing (0: off the grid)
const char *sc_gest_tech_name(uint8_t tech);       // "" past the catalog
uint8_t sc_gest_tech_block(uint8_t tech);
uint8_t sc_gest_tech_status(uint8_t tech);         // SC_GT_ST_*
uint8_t sc_gest_tech_phase(uint8_t tech);          // its target SC_GP_* mask (0: sustained, no phase)
#endif
