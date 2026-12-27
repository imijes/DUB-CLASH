// SPDX-License-Identifier: MPL-2.0
// Clash mode v2 slice 3: BACK (the source's previous track, AVRCP 0x4C, a tap) and REWIND (0x48, a hold counted in
// ticks of the active clock: INT, or the external MIDI clock via clocksrc) on the Bluetooth source.
// Two halves, apart:
// - sc_scrub, the engine's (audio thread): the gate and the request. Between volleys only (never mid-volley, never in a
//   reload, never during a fade), the source BT: handoff.h's gate with "between" as the boundary, its own counters
//   (NEXT's turn-handoff gating is untouched). One 32-bit store publishes a request (seq | kind | ticks); cancel counts
//   the events that end a hold at once (a clash ABORT, a volley START, a MIDI Stop).
// - sc_hold, the main loop's: one action per pass for the AVRCP CT (platform plat_bt_receiver_transport / _hold): the
//   press, a refresh each SC_SCRUB_REFRESH_MS (not per tick: no queue flood), and exactly one release on the target
//   tick count, a cancel, the link or the source leaving Bluetooth, or a wall-clock cap (a stopped or quiet external
//   clock freezes the ticks). After the release, the duck window runs 1 beat more (ticks, or its wall time if frozen).
// Slice 4: sc_scrub.duck is the A2DP duck window, published by the main loop and read by the render each block
// (btin.h SC_BTIN_SCRUB: the stream ramped to SC_SCRUB_DUCK_Q15). It covers the hold and, after a release on the
// tick count or the cap, 1 beat more; a cancel or the link / source gone clears it at once (ramped, no tail).
// An accepted REWIND counts a pull-up (pulls; the engine also counts one taken with no BT hold). v1's 250 ms fallback
// grace is untouched (it reads the ring, not the duck).
// Plain integer math: no heap, logging, waits or store writes.
#ifndef SC_SCRUB_H
#define SC_SCRUB_H
#include <stdint.h>
#include "clock.h"
#include "handoff.h"
enum { SC_SCRUB_NONE, SC_SCRUB_BACK, SC_SCRUB_REWIND };
#define SC_SCRUB_BEATS_DEF  2u      // a REWIND's hold when the command gives none (arg 0)
#define SC_SCRUB_BEATS_MAX  8u
#define SC_SCRUB_OPEN       127u    // a REWIND's beats: held till the player lets go (SEL's PULL-UP; sc_hold_in.let_go)
#define SC_SCRUB_OPEN_TICKS 0xFFFFu // ...its tick count: none (the let-go, or the cap)
#define SC_SCRUB_OPEN_CAP_MS 20000u // ...its wall-clock ceiling (never held for ever)
#define SC_SCRUB_REFRESH_MS 1000u   // the held press repeated well inside the TG's ~2 s hold timeout (AVRCP 1.6 4.6.1)
#define SC_SCRUB_CAP_MS     6000u   // a hold's wall-clock ceiling...
#define SC_SCRUB_CAP_PAD_MS 250u    // ...else twice its length at the clock's tempo, plus this
#define SC_SCRUB_DUCK_Q15   4096    // -18 dB: the stream while scrubbed
typedef struct {
    volatile uint32_t req;          // seq << 24 | kind << 16 | ticks (audio thread writes, main loop reads)
    volatile uint32_t cancel;       // hold-ending events (free running)
    uint32_t held[SC_HO_NREASONS];  // requests held back, by verdict ([SC_HO_OK] unused)
    uint32_t backs, rewinds, pulls; // accepted; pulls: pull-ups taken (a REWIND accepted, or alone with no BT hold)
    volatile uint8_t duck;          // the A2DP duck window (main loop writes; the render reads it each block)
    uint8_t  why;                   // the last verdict
} sc_scrub;
static inline uint32_t sc_scrub_ticks(uint32_t beats)
{
    if (beats == SC_SCRUB_OPEN) return SC_SCRUB_OPEN_TICKS;
    return (beats ? beats > SC_SCRUB_BEATS_MAX ? SC_SCRUB_BEATS_MAX : beats : SC_SCRUB_BEATS_DEF) * SC_PPQN;
}
static inline int sc_scrub_try(sc_scrub *s, uint8_t why, uint8_t kind, uint32_t beats)
{
    s->why = why;
    if (why != SC_HO_OK) { s->held[why]++; return 0; }
    const uint32_t t = kind == SC_SCRUB_REWIND ? sc_scrub_ticks(beats) : 0;
    if (kind == SC_SCRUB_REWIND) s->rewinds++, s->pulls++; else s->backs++;
    s->req = ((s->req >> 24) + 1u) << 24 | (uint32_t)kind << 16 | t;   // one 32-bit store publishes
    return 1;
}
static inline void sc_scrub_cancel(sc_scrub *s) { s->cancel = s->cancel + 1u; }

// ---- the main loop's hold ----
enum { SC_HOLD_IDLE, SC_HOLD_ON, SC_HOLD_TAIL };
enum { SC_REL_TICKS, SC_REL_CANCEL, SC_REL_LINK, SC_REL_CAP, SC_REL_LETGO, SC_REL_NREASONS };
enum { SC_ACT_NONE, SC_ACT_BACK, SC_ACT_PRESS, SC_ACT_REFRESH, SC_ACT_RELEASE };
typedef struct {
    uint32_t ms, tick, bpm_x100;    // the main loop's time, the engine clock's tick and tempo
    uint8_t  bt;                    // the link up and Bluetooth still the source (USB audio in not taken over)
    uint8_t  let_go;                // the player's button up (an open hold's end: SC_SCRUB_OPEN)
} sc_hold_in;
typedef struct {
    uint32_t seen, seen_cancel;     // the last request / cancel taken
    uint8_t  st, why;               // SC_HOLD_*; the last release's SC_REL_*
    uint32_t ticks, t0, ms0, last_ms, cap_ms, tail_ms;
    uint32_t presses, refreshes, busy;   // busy: requests ignored (a hold running, or a cancel in the same pass)
    uint32_t rel[SC_REL_NREASONS];
} sc_hold;
static inline uint32_t sc_hold_ms(uint32_t ticks, uint32_t bpm_x100)   // ticks at the tempo, ms (ticks <= 8 beats)
{
    return ticks * 250000u / (bpm_x100 < 1000u ? 1000u : bpm_x100);     // 60000 * 100 / (bpm_x100 * SC_PPQN)
}
static inline uint8_t sc_hold_release(sc_hold *h, const sc_hold_in *in, uint8_t why)
{
    h->st = SC_HOLD_TAIL; h->why = why; h->rel[why]++;
    h->t0 = in->tick; h->ms0 = in->ms;             // the tail's start
    h->tail_ms = sc_hold_ms(SC_PPQN, in->bpm_x100);
    return SC_ACT_RELEASE;
}
// One pass: the action to take now. PRESS refused by the CT (no link, queue full): call sc_hold_refused.
static inline uint8_t sc_hold_step(sc_hold *h, uint32_t req, uint32_t cancel, const sc_hold_in *in)
{
    const int cancelled = cancel != h->seen_cancel;
    h->seen_cancel = cancel;
    if (h->st == SC_HOLD_ON) {
        if (cancelled) return sc_hold_release(h, in, SC_REL_CANCEL);
        if (!in->bt) return sc_hold_release(h, in, SC_REL_LINK);
        if (h->ticks == SC_SCRUB_OPEN_TICKS) { if (in->let_go) return sc_hold_release(h, in, SC_REL_LETGO); }   // open: till let go
        else if (in->tick - h->t0 >= h->ticks) return sc_hold_release(h, in, SC_REL_TICKS);
        if (in->ms - h->ms0 >= h->cap_ms) return sc_hold_release(h, in, SC_REL_CAP);
        if (in->ms - h->last_ms >= SC_SCRUB_REFRESH_MS) { h->last_ms = in->ms; h->refreshes++; return SC_ACT_REFRESH; }
    }
    if (h->st == SC_HOLD_TAIL && (in->tick - h->t0 >= SC_PPQN || in->ms - h->ms0 >= h->tail_ms))
        h->st = SC_HOLD_IDLE;                      // the duck window's beat is over
    if (req == h->seen) return SC_ACT_NONE;
    h->seen = req;
    if (h->st == SC_HOLD_ON || cancelled) { h->busy++; return SC_ACT_NONE; }   // never a second hold; never a stale one
    if ((req >> 16 & 0xFFu) == SC_SCRUB_BACK) return SC_ACT_BACK;
    if ((req >> 16 & 0xFFu) != SC_SCRUB_REWIND) return SC_ACT_NONE;
    h->st = SC_HOLD_ON; h->presses++;
    h->ticks = req & 0xFFFFu; h->t0 = in->tick; h->ms0 = h->last_ms = in->ms;
    if (h->ticks == SC_SCRUB_OPEN_TICKS) h->cap_ms = SC_SCRUB_OPEN_CAP_MS;
    else {
        h->cap_ms = 2u * sc_hold_ms(h->ticks, in->bpm_x100) + SC_SCRUB_CAP_PAD_MS;
        if (h->cap_ms > SC_SCRUB_CAP_MS) h->cap_ms = SC_SCRUB_CAP_MS;
    }
    return SC_ACT_PRESS;
}
static inline void sc_hold_refused(sc_hold *h) { h->st = SC_HOLD_IDLE; h->presses--; }   // nothing pressed: nothing to release
// the hold, + 1 beat after a release on its count or the cap; none after a cancel or the link / source gone
static inline int sc_hold_duck(const sc_hold *h)
{
    return h->st == SC_HOLD_ON || (h->st == SC_HOLD_TAIL && (h->why == SC_REL_TICKS || h->why == SC_REL_CAP || h->why == SC_REL_LETGO));
}
#endif
