// SPDX-License-Identifier: MPL-2.0
// Clash state skeleton: rounds between two sounds and reload (rewind/pull-up) cues.
// Deterministic: state depends only on the commands and the engine clock ticks they arrive at, so a
// recorded command list replays to the same digest. Fixed size, no heap, no logging; plain data, so it
// can be staged in RAM and committed at a safe boundary later. No UI or assets yet.
#ifndef SC_CLASH_H
#define SC_CLASH_H
#include <stdint.h>
// CONT: the round cap reached with the crew still standing (an arcade's CONTINUE?): CONTINUE (or START) plays on, END
// ends it (DONE, over 2), ABORT abandons it
enum { SC_CLASH_IDLE, SC_CLASH_ARMED, SC_CLASH_PLAYING, SC_CLASH_RELOAD, SC_CLASH_JUDGE, SC_CLASH_DONE, SC_CLASH_CONT };
// commands (SC_EV_CLASH d1; d2 is the verdict's winner: 0 or 1, 2 a draw)
// (3, 6 and 7 were the dub stamp and the riddim / stamp-slot picks: retired, refused if sent)
enum { SC_CLASH_START = 1, SC_CLASH_CMD_RELOAD, SC_CLASH_RSVD3, SC_CLASH_VERDICT, SC_CLASH_ABORT,
       SC_CLASH_RSVD6, SC_CLASH_RSVD7,
       // v2: ask the Bluetooth source for its next track now (handoff.h): between volleys only, never mid-volley,
       // in a reload or a fade (refused, counted); the engine handles it, sc_clash_cmd refuses it
       SC_CLASH_REPULL,
       // v2 slice 3 (scrub.h): the source's previous track (a tap), and a REWIND hold of d2 beats (0: 2, max 8),
       // counted on the active clock; between volleys only, never in a reload; the engine handles them
       SC_CLASH_BACK, SC_CLASH_REWIND,
       // the round cap (cfg.max_rounds): in CONT, play on for max_rounds more (the knock-outs kept), or end the clash
       SC_CLASH_CONTINUE, SC_CLASH_END,
       // the match setup (app.c's pop-over), d2 sc_clash_setup_arg's: the crew's size (1 V 1 .. 3 V 1) and the songs (a
       // song a pair of rounds: the cap, max_rounds, is songs * 2); volleys stay 16 bars; IDLE or DONE only, the next START's
       SC_CLASH_SETUP,
       // SEL's NEXT trick, the DUBPLATE SLAM: the slam's sfx, and in side A's volley a NEXT at once (a hard cut; once a
       // volley; never in a reload or under live MIDI); between volleys, as REPULL. The engine handles it
       SC_CLASH_SLAM,
       // the NPC swap's NEXT (2 V 1, 3 V 1): side B's round-end NEXT held (next_held) till the stage has swapped its
       // NPC; this sends it (side A's start sends it anyway). The engine handles it
       SC_CLASH_NEXT_NOW,
       // TUBBY DROP (tubby.h): the four kills in and the echo long (the gesture's read, gesture.h): the strip held a bar
       // on the ringing tape, then the kills, EQ and PUSH put back; once a volley, side A's (or HOME's). The engine's
       SC_CLASH_TUBBY,
       // the HOME <-> CLASH smoke-out (app.c smk_*): d2 1 the music ducked and the bong hit played (bong_pcm.h), 0 the music
       // back. The engine's
       SC_CLASH_SMOKE,
       // GLO GLOBAL CALLOUTS (app.c settings_t.call_mute): d2 SC_CALL_MUTE_* bits, the callouts' robot voice and / or
       // their SFX (the cue's sfx and siren presets, its THEN) muted; only the callouts: no synth voice, sample or trick
       // sound the player plays. A callout left with nothing to play is a no-op (no duck). The engine's
       SC_CLASH_CALL_MUTE,
       // GLO GLOBAL K4 CALLOUT VOLUME: d2 0..SC_CALL_VOL_MAX, the callouts' robot voice and SFX together (squared:
       // SC_CALL_VOL_MAX unity, the level as tuned; 0 none, a callout a no-op). The engine's
       SC_CLASH_CALL_VOL,
       // the title's version stamp landing (app.c st_*): the STAMP sfx (sfx.h SC_SFX_STAMP) on the one-shot voice
       // (not a callout: never muted by the callout switches)
       SC_CLASH_STAMP };
#define SC_CALL_VOL_MAX 10u
#define SC_CALL_MUTE_ROBOT 1u
#define SC_CALL_MUTE_SFX   2u
// cues for the engine (bitmask, taken once)
enum { SC_CUE_ROUND_START = 1u, SC_CUE_RELOAD = 2u, SC_CUE_ROUND_END = 8u };
#define SC_CLASH_BAR 96u           // a 4/4 bar in ticks (SC_PPQN 24): chained volleys start on multiples of it
#define SC_CC_CLASH_MODE 118       // >= 64: chain on (Clash mode), else off; taken only while IDLE or DONE
// MIDI: CCs on the clash track's channel (they follow its channel, midi_route.h); undefined CCs 102..106.
// START/RELOAD/END/ABORT fire on a value >= 64 (a press); VERDICT's value is the winner (0, 1, 2 a draw). END (104, was
// STAMP): CONTINUE?'s no (START its yes), refused at any other time
enum { SC_CC_CLASH_START = 102, SC_CC_CLASH_RELOAD, SC_CC_CLASH_END, SC_CC_CLASH_VERDICT, SC_CC_CLASH_ABORT };
// v2: CC 119 (the last undefined CC), a press (>= 64) is SC_CLASH_REPULL; the engine's handoff gate decides (handoff.h)
#define SC_CC_CLASH_REPULL 119
#define SC_CLASH_SIDES 2u
#define SC_CLASH_CREW  3u    // the rival crew (the stage's NPCs): side A wins the clash by knocking out all of them
#define SC_CLASH_SONGS_MAX 10u    // the match setup's songs: 1..10, a song a pair of rounds (side A's volley, side B's)
#define SC_CLASH_SONGS_DEF 5u
#define SC_CLASH_MAX_ROUNDS (2u * SC_CLASH_SONGS_DEF)   // the default cap (rounds shown 1..10), CONT asked after it with an NPC standing
// SC_CLASH_SETUP's d2: crew 1..SC_CLASH_CREW, songs 1..SC_CLASH_SONGS_MAX (out of range, or bits 6-7 set: refused).
// A volley is always 16 bars: longer, a song could end (and the next start) inside side B's turn
// Bit 6, MILITANT: volleys of 32 bars, and the next song at each volley's start (side B's too: a song a volley)
#define SC_CLASH_SETUP_MILITANT 0x40u
static inline uint8_t sc_clash_setup_arg(uint32_t crew, uint32_t songs)
{
    return (uint8_t)(((crew - 1u) & 3u) | ((songs - 1u) & 15u) << 2);
}
#define SC_CLASH_LOG   8u    // last transitions, a ring
typedef struct {             // ticks are engine clock ticks (SC_PPQN 24: a 4/4 bar is 96)
    uint32_t arm_ticks, round_ticks, reload_ticks;
    uint32_t call_cooldown;  // the least between two callouts (engine.c's queue)
    uint8_t  crew, max_reloads;   // crew: the rival crew's size, side A's round wins (knock-outs) that end the
                             // clash; rounds are open (ties, side B's wins: more)
    uint8_t  max_rounds;     // the cap: after this many rounds (each side's volley a round) with the crew standing,
                             // CONT (asked); 0: open
    uint8_t  next_each;      // MILITANT (setup bit 6): the next song at side B's start too, not only side A's
    uint8_t  chain;          // Clash mode: volleys (rounds) back to back on bar lines, side A's then side B's,
                             // judged after each pair (CC 118); 0: a verdict after each round (v0.2)
} sc_clash_cfg;
typedef struct { uint32_t tick; uint8_t from, to; } sc_clash_step_log;
typedef struct {
    sc_clash_cfg cfg;
    uint8_t  state, side, round, reloads, cues;
    uint32_t t0;                       // state entry tick
    uint32_t lead;                     // chain: ticks an arm or a pull-up waits on top, to land on a bar line
    uint8_t  wins[SC_CLASH_SIDES], draws;
    uint8_t  cap;                      // the round index CONT is asked at (max_rounds on, a continue's more)
    uint8_t  over;                     // how it ended: 0 (on, or abandoned), 1 won (DONE), 2 ended at the cap (DONE)
    uint32_t rejected;                 // commands refused (wrong state, over a limit)
    sc_clash_step_log log[SC_CLASH_LOG];
    uint32_t nlog;
} sc_clash;
void     sc_clash_defaults(sc_clash_cfg *cfg);   // a crew of 3, rounds of 16 bars, 1-bar arm, 1-beat reload, ...
void     sc_clash_init(sc_clash *c, const sc_clash_cfg *cfg);   // NULL: defaults
int      sc_clash_refuse(sc_clash *c);             // count a refusal (the engine's own checks); returns 0
void     sc_clash_reset(sc_clash *c);            // back to IDLE, scores and cues cleared, cfg kept (panic)
int      sc_clash_cmd(sc_clash *c, uint8_t cmd, uint8_t arg, uint32_t tick);   // 0: refused (counted)
void     sc_clash_step(sc_clash *c, uint32_t tick);   // timed transitions up to tick
uint8_t  sc_clash_take_cues(sc_clash *c);
// 1: sc_clash_step(c, tick) would start a fresh volley (an arm ending, or a chained boundary; not a pull-up
// restart).
int      sc_clash_volley_due(const sc_clash *c, uint32_t tick);
uint32_t sc_clash_digest(const sc_clash *c);   // FNV-1a over the state fields, for replay checks
#endif
