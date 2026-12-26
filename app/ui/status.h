// SPDX-License-Identifier: MPL-2.0
// DUB CLASH status text for the screen (and the host checks): channels/follow, clash state, clash counters.
// Text only, built from the engine's and router's state: no assets, no stdio, no heap. Main loop only (reads
// a few bytes the audio interrupt writes: a stale value just redraws next frame).
#ifndef SC_UI_STATUS_H
#define SC_UI_STATUS_H
#include <stdint.h>
#include "../engine/clash.h"
#include "../engine/clock.h"
#include "../engine/evq.h"
#include "../midi/midi_route.h"
#define SC_STATUS_LEN 28   // a line's buffer: the longest, "CH 16 16 F16D", is 13 + NUL (room kept)

static inline char *sc_st_put(char *o, const char *s) { while (*s) *o++ = *s++; *o = 0; return o; }
static inline char *sc_st_num(char *o, uint32_t v)   // unsigned, up to 3 digits (counters are small)
{
    if (v > 999u) v = 999u;
    if (v >= 100u) *o++ = (char)('0' + v / 100u);
    if (v >= 10u) *o++ = (char)('0' + v / 10u % 10u);
    *o++ = (char)('0' + v % 10u); *o = 0;
    return o;
}
// a channel as the screen shows it: 1..16, "*" omni, "-" off
static inline char *sc_st_chan(char *o, uint8_t c)
{
    if (c == SC_CHAN_OMNI) return sc_st_put(o, "*");
    if (c >= 16u) return sc_st_put(o, "-");
    return sc_st_num(o, c + 1u);
}
// "CH * 10" (saw voices, the clash CCs), then " F6D" while a follow channel plays a track (S saw, D the clash track)
static inline void sc_status_channels(char *o, const sc_midi_router *r)
{
    o = sc_st_put(o, "CH ");
    o = sc_st_chan(o, r->track_chan[SC_TRACK_SYNTH]); o = sc_st_put(o, " ");
    o = sc_st_chan(o, r->track_chan[SC_TRACK_CLASH]);
    if (r->auto_chan < 16u) { o = sc_st_put(o, " F"); o = sc_st_chan(o, r->auto_chan); sc_st_put(o, r->active == SC_TRACK_CLASH ? "D" : "S"); }
}
// "CLASH -" idle; "R1A ARM" / "R1A PLAY" / "R1A RELD" / "R1A JUDG" (round, side); "DONE 2-1" (wins A-B)
static inline void sc_status_clash(char *o, const sc_clash *c)
{
    static const char *const ST[] = { "-", "ARM", "PLAY", "RELD", "JUDG", "DONE", "CONT" };
    if (c->state == SC_CLASH_IDLE) { sc_st_put(o, "CLASH -"); return; }
    if (c->state == SC_CLASH_DONE) { o = sc_st_put(o, "DONE "); o = sc_st_num(o, c->wins[0]); o = sc_st_put(o, "-"); sc_st_num(o, c->wins[1]); return; }
    o = sc_st_put(o, "R"); o = sc_st_num(o, c->round + 1u); o = sc_st_put(o, c->side ? "B " : "A ");
    sc_st_put(o, c->state < sizeof ST / sizeof ST[0] ? ST[c->state] : "?");
}
// "RL1 0-1": this round's reloads, the score so far (blank while idle)
static inline void sc_status_counts(char *o, const sc_clash *c)
{
    *o = 0;
    if (c->state == SC_CLASH_IDLE) return;
    o = sc_st_put(o, "RL"); o = sc_st_num(o, c->reloads); o = sc_st_put(o, " "); o = sc_st_num(o, c->wins[0]); o = sc_st_put(o, "-"); sc_st_num(o, c->wins[1]);
}
// one number that changes when any line would: the frame loop redraws on a change
static inline uint32_t sc_status_sig(const sc_midi_router *r, const sc_clash *c)
{
    return (uint32_t)r->track_chan[0] ^ (uint32_t)r->track_chan[1] << 8 ^ (uint32_t)r->auto_chan << 16 ^ (uint32_t)r->active << 24
         ^ ((uint32_t)c->state | (uint32_t)c->round << 3 | (uint32_t)c->side << 11 | (uint32_t)c->reloads << 12
            | (uint32_t)c->wins[0] << 20 | (uint32_t)c->wins[1] << 25) * 2654435761u;
}
/* ---- the clash page (SEQ): a HUD over the clash state, and the buttons' commands ---- */
#define SC_HUD_BAR (4u * SC_PPQN)   // a 4/4 bar in engine ticks
// the page's actions (app.c binds buttons to them); each one is an SC_EV_CLASH command for the keys queue
enum { SC_HUD_START, SC_HUD_RELOAD, SC_HUD_WIN_A, SC_HUD_WIN_B, SC_HUD_DRAW, SC_HUD_ABORT,
       SC_HUD_REPULL,   // v2: the stream's next track (SC_CLASH_REPULL), between volleys; the engine gates it
       SC_HUD_ACTIONS };
static inline sc_event sc_hud_event(uint8_t act)
{
    static const uint8_t CMD[SC_HUD_ACTIONS] = { SC_CLASH_START, SC_CLASH_CMD_RELOAD,
                                                 SC_CLASH_VERDICT, SC_CLASH_VERDICT, SC_CLASH_VERDICT, SC_CLASH_ABORT,
                                                 SC_CLASH_REPULL };
    static const uint8_t ARG[SC_HUD_ACTIONS] = { 0, 0, 0, 1, 2, 0, 0 };
    sc_event e = { 0, SC_EV_CLASH, 0, 0, 0, 0, SC_TRACK_CLASH };
    if (act < SC_HUD_ACTIONS) { e.d1 = CMD[act]; e.d2 = ARG[act]; }
    return e;   // an unknown action: d1 0, refused (and counted) by the clash
}
// the actions the clash would take now (bit per SC_HUD_*): the page lights their buttons. A guide, not a gate:
// the clash decides at the command's tick
static inline uint32_t sc_hud_allowed(const sc_clash *c)
{
    switch (c->state) {
    case SC_CLASH_IDLE: return 1u << SC_HUD_START;
    case SC_CLASH_DONE: return 1u << SC_HUD_START | 1u << SC_HUD_ABORT | 1u << SC_HUD_REPULL;
    case SC_CLASH_CONT: return 1u << SC_HUD_START | 1u << SC_HUD_ABORT;   // (PLAY: CONTINUE; SEL ends it, app.c)
    case SC_CLASH_PLAYING:
        return (c->reloads < c->cfg.max_reloads ? 1u << SC_HUD_RELOAD : 0u) | 1u << SC_HUD_ABORT;
    case SC_CLASH_JUDGE: return 1u << SC_HUD_WIN_A | 1u << SC_HUD_WIN_B | 1u << SC_HUD_DRAW | 1u << SC_HUD_ABORT | 1u << SC_HUD_REPULL;
    default: return 1u << SC_HUD_ABORT;   // ARMED, RELOAD
    }
}
// progress through the current state, 0..den (bars while playing, ticks while armed or pulled up); 0 if untimed
static inline uint32_t sc_hud_progress(const sc_clash *c, uint32_t tick, uint32_t *den)
{
    uint32_t len = c->state == SC_CLASH_PLAYING ? c->cfg.round_ticks : c->state == SC_CLASH_ARMED ? c->cfg.arm_ticks
                 : c->state == SC_CLASH_RELOAD ? c->cfg.reload_ticks : 0u, in = tick - c->t0;
    *den = len;
    return !len ? 0u : in > len ? len : in;
}
// "ROUND 1  SIDE A"; "READY" idle; "FINAL 2-1 D1" done (wins A-B, draws)
static inline char *sc_hud_side(char *o, const sc_clash_cfg *cfg, uint8_t side)   // "SIDE A"
{
    (void)cfg;
    return sc_st_put(o, side & 1u ? "SIDE B" : "SIDE A");
}
static inline void sc_hud_title(char *o, const sc_clash *c)
{
    if (c->state == SC_CLASH_IDLE) { sc_st_put(o, "READY"); return; }
    if (c->state == SC_CLASH_DONE) {
        o = sc_st_put(o, "FINAL "); o = sc_st_num(o, c->wins[0]); o = sc_st_put(o, "-"); o = sc_st_num(o, c->wins[1]);
        if (c->draws) { o = sc_st_put(o, " D"); sc_st_num(o, c->draws); }
        return;
    }
    if (c->state == SC_CLASH_CONT) { sc_st_put(o, "CONTINUE?"); return; }
    o = sc_st_put(o, "ROUND "); o = sc_st_num(o, c->round + 1u);   /* (capped: cfg.max_rounds, then CONTINUE?) */
    o = sc_st_put(o, "  "); sc_hud_side(o, &c->cfg, c->side);
}
// the state's line: "ARMING", "BAR 3/16", "PULL UP", "JUDGE", "PLAY: START" ...
static inline void sc_hud_phase(char *o, const sc_clash *c, uint32_t tick)
{
    uint32_t den, at = sc_hud_progress(c, tick, &den);
    switch (c->state) {
    case SC_CLASH_PLAYING: {
        uint32_t bars = (den + SC_HUD_BAR - 1u) / SC_HUD_BAR, bar = at / SC_HUD_BAR + 1u;
        o = sc_st_put(o, "BAR "); o = sc_st_num(o, bar > bars ? bars : bar); o = sc_st_put(o, "/"); sc_st_num(o, bars);
        return; }
    case SC_CLASH_ARMED:  sc_st_put(o, "ARMING"); return;
    case SC_CLASH_RELOAD: sc_st_put(o, "PULL UP"); return;
    case SC_CLASH_JUDGE:  sc_st_put(o, "JUDGE"); return;
    case SC_CLASH_DONE:   sc_st_put(o, "CLASH OVER"); return;
    case SC_CLASH_CONT:   sc_st_put(o, "PLAY YES  SEL NO"); return;
    default:              sc_st_put(o, "IDLE"); return;
    }
}
// "RLD 1/3" (longest "RLD 255/255", 11)
static inline void sc_hud_limits(char *o, const sc_clash *c)
{
    o = sc_st_put(o, "RLD "); o = sc_st_num(o, c->reloads); o = sc_st_put(o, "/"); sc_st_num(o, c->cfg.max_reloads);
}
// "REFUSED 3" (capped at 999 shown); blank when nothing was refused
static inline void sc_hud_refusals(char *o, const sc_clash *c)
{
    *o = 0;
    if (!c->rejected) return;
    o = sc_st_put(o, "REFUSED "); sc_st_num(o, c->rejected);
}
// the page's redraw signature: the status signature, the bar (or beat while armed), the refusals
static inline uint32_t sc_hud_sig(const sc_midi_router *r, const sc_clash *c, uint32_t tick)
{
    uint32_t den, at = sc_hud_progress(c, tick, &den);
    return sc_status_sig(r, c) ^ (at / (c->state == SC_CLASH_PLAYING ? SC_HUD_BAR : SC_PPQN)) * 40503u
         ^ (c->rejected << 16) * 2246822519u ^ c->draws * 3266489917u;
}
#endif
