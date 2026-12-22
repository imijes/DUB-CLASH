// SPDX-License-Identifier: MPL-2.0
// Clash state skeleton: rounds between two sounds, reload (rewind/pull-up) cues and dub-stamp triggers.
// Deterministic: state depends only on the commands and the engine clock ticks they arrive at, so a
// recorded command list replays to the same digest. Fixed size, no heap, no logging; plain data, so it
// can be staged in RAM and committed at a safe boundary later. No UI or assets yet.
#ifndef SC_CLASH_H
#define SC_CLASH_H
#include <stdint.h>
enum { SC_CLASH_IDLE, SC_CLASH_ARMED, SC_CLASH_PLAYING, SC_CLASH_RELOAD, SC_CLASH_JUDGE, SC_CLASH_DONE };
// commands (SC_EV_CLASH d1; d2 is the verdict's winner: 0 or 1, 2 a draw)
enum { SC_CLASH_START = 1, SC_CLASH_CMD_RELOAD, SC_CLASH_STAMP, SC_CLASH_VERDICT, SC_CLASH_ABORT,
       // selection (the engine applies them against its bank; d2 the index): the riddim only between rounds
       // (IDLE, JUDGE, DONE: a round's plates name the riddim it started on), the stamp slot any time
       SC_CLASH_SEL_RIDDIM, SC_CLASH_SEL_SLOT,
       // v2: ask the Bluetooth source for its next track now (handoff.h): between volleys only, never mid-volley,
       // in a reload or a fade (refused, counted); the engine handles it, sc_clash_cmd refuses it
       SC_CLASH_REPULL,
       // v2 slice 3 (scrub.h): the source's previous track (a tap), and a REWIND hold of d2 beats (0: 2, max 8),
       // counted on the active clock; between volleys only, never in a reload; the engine handles them
       SC_CLASH_BACK, SC_CLASH_REWIND };
// cues for the engine (bitmask, taken once)
enum { SC_CUE_ROUND_START = 1u, SC_CUE_RELOAD = 2u, SC_CUE_STAMP = 4u, SC_CUE_ROUND_END = 8u };
#define SC_CLASH_BAR 96u           // a 4/4 bar in ticks (SC_PPQN 24): chained volleys start on multiples of it
#define SC_CC_CLASH_MODE 118       // >= 64: chain on (Clash mode), else off; taken only while IDLE or DONE
// MIDI: CCs on the one-shot track's channel (they follow its channel, midi_route.h); undefined CCs 102..106.
// START/RELOAD/STAMP/ABORT fire on a value >= 64 (a press); VERDICT's value is the winner (0, 1, 2 a draw).
enum { SC_CC_CLASH_START = 102, SC_CC_CLASH_RELOAD, SC_CC_CLASH_STAMP, SC_CC_CLASH_VERDICT, SC_CC_CLASH_ABORT };
// v2: CC 119 (the last undefined CC), a press (>= 64) is SC_CLASH_REPULL; the engine's handoff gate decides (handoff.h)
#define SC_CC_CLASH_REPULL 119
#define SC_CLASH_SIDES 2u
#define SC_CLASH_CREW  3u    // the rival crew (the stage's NPCs): side A wins the clash by knocking out all of them
#define SC_CLASH_LOG   8u    // last transitions, a ring
#define SC_CLASH_TAG   7u    // a sound's callsign: up to 6 chars + NUL ("A", "B" by default)
#define SC_CLASH_NO_RIDDIM 0xFFu   // no riddim in the bank: round starts are not tracked for repeats
#define SC_CLASH_MASK_WORDS 8u     // a bit per uint8_t index (riddims, stamp slots)
typedef struct {             // ticks are engine clock ticks (SC_PPQN 24: a 4/4 bar is 96)
    uint32_t arm_ticks, round_ticks, reload_ticks, stamp_cooldown;
    uint8_t  crew, max_reloads, max_stamps, stamp_idx, stamp_vel;   // crew: the rival crew's size, side A's round
                             // wins (knock-outs) that end the clash; rounds are open (ties, side B's wins: more)
    uint8_t  riddim;         // the riddim a round start plays (the engine keeps it in step with its deck)
    uint8_t  repeat_pen;     // hype penalty for a round start on a riddim already played this clash (saturates)
    uint8_t  chain;          // Clash mode: volleys (rounds) back to back on bar lines, side A's then side B's,
                             // judged after each pair (CC 118); 0: a verdict after each round (v0.2)
    char     tag[SC_CLASH_SIDES][SC_CLASH_TAG];
} sc_clash_cfg;
typedef struct { uint32_t tick; uint8_t from, to; } sc_clash_step_log;
// an Exclusive Dubplate Stamp: what the last accepted stamp played, for whom. excl: the other sound has not
// stamped that slot this clash (a plate only this sound holds)
typedef struct { uint32_t tick; uint8_t round, side, riddim, slot, excl; } sc_clash_dub;
typedef struct {
    sc_clash_cfg cfg;
    uint8_t  state, side, round, reloads, stamps, cues;
    uint32_t t0, last_stamp;           // state entry tick; last stamp's tick
    uint32_t lead;                     // chain: ticks an arm or a pull-up waits on top, to land on a bar line
    uint8_t  wins[SC_CLASH_SIDES], draws;
    uint32_t rejected;                 // commands refused (wrong state, over a limit, cooling down)
    uint32_t no_slot;                  // of those, stamps refused because the stamp slot is not in the bank
    sc_clash_step_log log[SC_CLASH_LOG];
    uint32_t nlog;
    // repeat-riddim tracking (cleared by START and reset): riddims started this clash, slots each sound stamped
    uint32_t played[SC_CLASH_MASK_WORDS], plates[SC_CLASH_SIDES][SC_CLASH_MASK_WORDS];
    uint8_t  repeats, pen[SC_CLASH_SIDES];   // repeated round starts; each sound's hype penalty (saturating)
    uint8_t  a_riddim;                       // chain: the riddim side A's volley started on (B answers it, no repeat)
    uint32_t ndub;                           // stamps accepted this clash (dub is the last; 0: none yet)
    sc_clash_dub dub;
} sc_clash;
void     sc_clash_defaults(sc_clash_cfg *cfg);   // a crew of 3, rounds of 16 bars, 1-bar arm, 1-beat reload, ...
void     sc_clash_init(sc_clash *c, const sc_clash_cfg *cfg);   // NULL: defaults
void     sc_clash_tag(sc_clash_cfg *cfg, uint8_t side, const char *s);   // callsign: 6 chars max, printable ASCII
// callsign edit (main loop only: the engine never reads tags): turn the char at pos (clamped to the tag's end, so
// pos == length appends) through end-of-tag, A..Z, 0..9; end-of-tag truncates there, never to an empty tag.
// Returns the new length
uint32_t sc_clash_tag_edit(sc_clash_cfg *cfg, uint8_t side, uint8_t pos, int delta);
int      sc_clash_can_select(const sc_clash *c);   // riddim selection allowed now: IDLE, JUDGE or DONE
int      sc_clash_refuse(sc_clash *c);             // count a refusal (the engine's own checks); returns 0
void     sc_clash_reset(sc_clash *c);            // back to IDLE, scores and cues cleared, cfg kept (panic)
int      sc_clash_cmd(sc_clash *c, uint8_t cmd, uint8_t arg, uint32_t tick);   // 0: refused (counted)
// STAMP with the caller's bank check: slot_ok 0 (empty bank, slot out of range) refuses it, counted in no_slot,
// and spends none of the round's stamps. sc_clash_cmd's STAMP is this with slot_ok 1.
int      sc_clash_stamp(sc_clash *c, int slot_ok, uint32_t tick);
void     sc_clash_step(sc_clash *c, uint32_t tick);   // timed transitions up to tick
uint8_t  sc_clash_take_cues(sc_clash *c);
// 1: sc_clash_step(c, tick) would start a fresh volley (an arm ending, or a chained boundary; not a pull-up
// restart). The engine pulls the crate's next riddim before that step, so the start plays and tracks it.
int      sc_clash_volley_due(const sc_clash *c, uint32_t tick);
uint32_t sc_clash_digest(const sc_clash *c);   // FNV-1a over the state fields, for replay checks
#endif
