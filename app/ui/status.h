// SPDX-License-Identifier: MPL-2.0
// SOUNDCLASH status text for the screen (and the host checks): channels/follow, clash state, clash counters.
// Text only, built from the engine's and router's state: no assets, no stdio, no heap. Main loop only (reads
// a few bytes the audio interrupt writes: a stale value just redraws next frame).
#ifndef SC_UI_STATUS_H
#define SC_UI_STATUS_H
#include <stdint.h>
#include "../engine/clash.h"
#include "../engine/clock.h"
#include "../engine/evq.h"
#include "../engine/riddim.h"
#include "../midi/midi_route.h"
#define SC_STATUS_LEN 28   // a line's buffer: the longest, "DUB R255 S255 SOUNDA EXCL", is 25 + NUL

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
// "CH * 10" (saw voices, one-shots), then " F6D" while a follow channel plays a track (S saw, D drums/one-shots)
static inline void sc_status_channels(char *o, const sc_midi_router *r)
{
    o = sc_st_put(o, "CH ");
    o = sc_st_chan(o, r->track_chan[SC_TRACK_SYNTH]); o = sc_st_put(o, " ");
    o = sc_st_chan(o, r->track_chan[SC_TRACK_SHOT]);
    if (r->auto_chan < 16u) { o = sc_st_put(o, " F"); o = sc_st_chan(o, r->auto_chan); sc_st_put(o, r->active == SC_TRACK_SHOT ? "D" : "S"); }
}
// "CLASH -" idle; "R1A ARM" / "R1A PLAY" / "R1A RELD" / "R1A JUDG" (round, side); "DONE 2-1" (wins A-B)
static inline void sc_status_clash(char *o, const sc_clash *c)
{
    static const char *const ST[] = { "-", "ARM", "PLAY", "RELD", "JUDG", "DONE" };
    if (c->state == SC_CLASH_IDLE) { sc_st_put(o, "CLASH -"); return; }
    if (c->state == SC_CLASH_DONE) { o = sc_st_put(o, "DONE "); o = sc_st_num(o, c->wins[0]); o = sc_st_put(o, "-"); sc_st_num(o, c->wins[1]); return; }
    o = sc_st_put(o, "R"); o = sc_st_num(o, c->round + 1u); o = sc_st_put(o, c->side ? "B " : "A ");
    sc_st_put(o, c->state < sizeof ST / sizeof ST[0] ? ST[c->state] : "?");
}
// "RL1 ST2 0-1": this round's reloads and stamps, the score so far (blank while idle)
static inline void sc_status_counts(char *o, const sc_clash *c)
{
    *o = 0;
    if (c->state == SC_CLASH_IDLE) return;
    o = sc_st_put(o, "RL"); o = sc_st_num(o, c->reloads); o = sc_st_put(o, " ST"); o = sc_st_num(o, c->stamps);
    o = sc_st_put(o, " "); o = sc_st_num(o, c->wins[0]); o = sc_st_put(o, "-"); sc_st_num(o, c->wins[1]);
}
// one number that changes when any line would: the frame loop redraws on a change
static inline uint32_t sc_status_sig(const sc_midi_router *r, const sc_clash *c)
{
    return (uint32_t)r->track_chan[0] ^ (uint32_t)r->track_chan[1] << 8 ^ (uint32_t)r->auto_chan << 16 ^ (uint32_t)r->active << 24
         ^ ((uint32_t)c->state | (uint32_t)c->round << 3 | (uint32_t)c->side << 11 | (uint32_t)c->reloads << 12
            | (uint32_t)c->stamps << 16 | (uint32_t)c->wins[0] << 20 | (uint32_t)c->wins[1] << 25) * 2654435761u;
}
/* ---- the clash page (SEQ): a HUD over the clash state, and the buttons' commands ---- */
#define SC_HUD_BAR (4u * SC_PPQN)   // a 4/4 bar in engine ticks
// the page's actions (app.c binds buttons to them); each one is an SC_EV_CLASH command for the keys queue
enum { SC_HUD_START, SC_HUD_RELOAD, SC_HUD_STAMP, SC_HUD_WIN_A, SC_HUD_WIN_B, SC_HUD_DRAW, SC_HUD_ABORT,
       SC_HUD_REPULL,   // v2: the stream's next track (SC_CLASH_REPULL), between volleys; the engine gates it
       SC_HUD_ACTIONS };
static inline sc_event sc_hud_event(uint8_t act)
{
    static const uint8_t CMD[SC_HUD_ACTIONS] = { SC_CLASH_START, SC_CLASH_CMD_RELOAD, SC_CLASH_STAMP,
                                                 SC_CLASH_VERDICT, SC_CLASH_VERDICT, SC_CLASH_VERDICT, SC_CLASH_ABORT,
                                                 SC_CLASH_REPULL };
    static const uint8_t ARG[SC_HUD_ACTIONS] = { 0, 0, 0, 0, 1, 2, 0, 0 };
    sc_event e = { 0, SC_EV_CLASH, 0, 0, 0, 0, SC_TRACK_SHOT };
    if (act < SC_HUD_ACTIONS) { e.d1 = CMD[act]; e.d2 = ARG[act]; }
    return e;   // an unknown action: d1 0, refused (and counted) by the clash
}
// the actions the clash would take now (bit per SC_HUD_*): the page lights their buttons. A guide, not a gate:
// the clash decides at the command's tick (a stamp may still cool down, or find no slot)
static inline uint32_t sc_hud_allowed(const sc_clash *c)
{
    switch (c->state) {
    case SC_CLASH_IDLE: return 1u << SC_HUD_START;
    case SC_CLASH_DONE: return 1u << SC_HUD_START | 1u << SC_HUD_ABORT | 1u << SC_HUD_REPULL;
    case SC_CLASH_PLAYING:
        return (c->reloads < c->cfg.max_reloads ? 1u << SC_HUD_RELOAD : 0u)
             | (c->stamps < c->cfg.max_stamps ? 1u << SC_HUD_STAMP : 0u) | 1u << SC_HUD_ABORT;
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
// "ROUND 1/4  SIDE A"; "READY" idle; "FINAL 2-1 D1" done (wins A-B, draws)
// a side by its callsign: "SIDE A" for a one-letter (or empty) tag, else the tag itself ("KILLAS")
static inline char *sc_hud_side(char *o, const sc_clash_cfg *cfg, uint8_t side)
{
    const char *t = cfg->tag[side & 1u];
    if (t[0] && t[1]) return sc_st_put(o, t);
    o = sc_st_put(o, "SIDE "); return sc_st_put(o, t[0] ? t : side & 1u ? "B" : "A");
}
static inline void sc_hud_title(char *o, const sc_clash *c)
{
    if (c->state == SC_CLASH_IDLE) {        // "READY"; with a callsign set, who clashes: "KILLAS VS JAH"
        const char (*t)[SC_CLASH_TAG] = c->cfg.tag;
        if ((!t[0][0] || !t[0][1]) && (!t[1][0] || !t[1][1])) { sc_st_put(o, "READY"); return; }
        o = sc_st_put(o, t[0][0] ? t[0] : "A"); o = sc_st_put(o, " VS "); sc_st_put(o, t[1][0] ? t[1] : "B");
        return;
    }
    if (c->state == SC_CLASH_DONE) {
        o = sc_st_put(o, "FINAL "); o = sc_st_num(o, c->wins[0]); o = sc_st_put(o, "-"); o = sc_st_num(o, c->wins[1]);
        if (c->draws) { o = sc_st_put(o, " D"); sc_st_num(o, c->draws); }
        return;
    }
    o = sc_st_put(o, "ROUND "); o = sc_st_num(o, c->round + 1u); o = sc_st_put(o, "/"); o = sc_st_num(o, c->cfg.rounds);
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
    default:              sc_st_put(o, "IDLE"); return;
    }
}
// "RLD 1/3 STP 2/4" (longest "RLD 255/255 STP 255/255", 23)
static inline void sc_hud_limits(char *o, const sc_clash *c)
{
    o = sc_st_put(o, "RLD "); o = sc_st_num(o, c->reloads); o = sc_st_put(o, "/"); o = sc_st_num(o, c->cfg.max_reloads);
    o = sc_st_put(o, " STP "); o = sc_st_num(o, c->stamps); o = sc_st_put(o, "/"); sc_st_num(o, c->cfg.max_stamps);
}
// "SLOT 0 V127 OK" / "SLOT 0 V127 EMPTY" (not in the bank: stamps refused)
static inline void sc_hud_slot(char *o, const sc_clash *c, int slot_ok)
{
    o = sc_st_put(o, "SLOT "); o = sc_st_num(o, c->cfg.stamp_idx); o = sc_st_put(o, " V"); o = sc_st_num(o, c->cfg.stamp_vel);
    sc_st_put(o, slot_ok ? " OK" : " EMPTY");
}
// "REFUSED 3 NO SLOT 1" (counters capped at 999 shown); blank when nothing was refused
static inline void sc_hud_refusals(char *o, const sc_clash *c)
{
    *o = 0;
    if (!c->rejected) return;
    o = sc_st_put(o, "REFUSED "); o = sc_st_num(o, c->rejected);
    if (c->no_slot) { o = sc_st_put(o, " NO SLOT "); sc_st_num(o, c->no_slot); }
}
// the riddim's transport: "RID1 PLAY" / "RID1 PULL" / "RID1 FADE" / "RID1 STOP"; "RID NONE" (no loop in the bank)
static inline void sc_hud_riddim(char *o, const sc_riddim *d)
{
    static const char *const ST[] = { " STOP", " PLAY", " PULL", " FADE" };
    if (d->idx == SC_RIDDIM_NONE) { sc_st_put(o, "RID NONE"); return; }
    o = sc_st_put(o, "RID"); o = sc_st_num(o, d->idx);
    sc_st_put(o, d->state < sizeof ST / sizeof ST[0] ? ST[d->state] : " ?");
}
static inline uint32_t sc_hud_pct(int16_t q15) { return q15 <= 0 ? 0u : ((uint32_t)q15 * 100u + 16383u) >> 15; }
// its FX, as set (ramp targets, 0..100): "PRE50 LP100"; the low-pass while a pull-up has it closed: "PRE50 LP3"
static inline void sc_hud_fx(char *o, const sc_riddim *d)
{
    o = sc_st_put(o, "PRE"); o = sc_st_num(o, sc_hud_pct(d->pre.target));
    o = sc_st_put(o, " LP"); sc_st_num(o, sc_hud_pct(d->lp.target));
}
// repeat riddims and hype penalties (A-B): "RPT 1 PEN 0-1"; blank before any repeat
static inline void sc_hud_repeat(char *o, const sc_clash *c)
{
    *o = 0;
    if (!c->repeats) return;
    o = sc_st_put(o, "RPT "); o = sc_st_num(o, c->repeats); o = sc_st_put(o, " PEN ");
    o = sc_st_num(o, c->pen[0]); o = sc_st_put(o, "-"); sc_st_num(o, c->pen[1]);
}
// the last Exclusive Dubplate Stamp: "DUB R1 S0 A EXCL" (riddim, slot, callsign; EXCL: the other sound has not
// stamped that slot); "R-" with no riddim; blank before the clash's first stamp. o + 4 is the line without "DUB "
static inline void sc_hud_dub(char *o, const sc_clash *c)
{
    *o = 0;
    if (!c->ndub) return;
    o = sc_st_put(o, "DUB R");
    o = c->dub.riddim == SC_CLASH_NO_RIDDIM ? sc_st_put(o, "-") : sc_st_num(o, c->dub.riddim);
    o = sc_st_put(o, " S"); o = sc_st_num(o, c->dub.slot); o = sc_st_put(o, " ");
    o = sc_st_put(o, c->cfg.tag[c->dub.side & 1u]);
    if (c->dub.excl) sc_st_put(o, " EXCL");
}
// the screen reader's dub callout, in full words (no reader-side expansion needed): a "DUB KILLAS EXCLUSIVE",
// b "RIDDIM 3 SLOT 5" ("RIDDIM NONE" without one); both blank before the clash's first stamp
static inline void sc_say_dub(char *a, char *b, const sc_clash *c)
{
    *a = *b = 0;
    if (!c->ndub) return;
    a = sc_st_put(a, "DUB "); a = sc_st_put(a, c->cfg.tag[c->dub.side & 1u]);
    if (c->dub.excl) sc_st_put(a, " EXCLUSIVE");
    b = sc_st_put(b, "RIDDIM ");
    b = c->dub.riddim == SC_CLASH_NO_RIDDIM ? sc_st_put(b, "NONE") : sc_st_num(b, c->dub.riddim);
    b = sc_st_put(b, " SLOT "); sc_st_num(b, c->dub.slot);
}
static inline uint32_t sc_hud_riddim_sig(const sc_riddim *d)
{
    return ((uint32_t)d->idx | (uint32_t)d->state << 8 | sc_hud_pct(d->pre.target) << 12 | sc_hud_pct(d->lp.target) << 20)
         * 2654435761u;
}
// the page's redraw signature: the status signature, the bar (or beat while armed), the refusals
static inline uint32_t sc_hud_tag_sig(const sc_clash_cfg *cfg)   // the callsigns, for the redraw signature
{
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < SC_CLASH_SIDES * SC_CLASH_TAG; i++) h = (h ^ (uint8_t)cfg->tag[i / SC_CLASH_TAG][i % SC_CLASH_TAG]) * 16777619u;
    return h;
}
static inline uint32_t sc_hud_sig(const sc_midi_router *r, const sc_clash *c, uint32_t tick)
{
    uint32_t den, at = sc_hud_progress(c, tick, &den);
    return sc_status_sig(r, c) ^ (at / (c->state == SC_CLASH_PLAYING ? SC_HUD_BAR : SC_PPQN)) * 40503u
         ^ (c->rejected << 16 | (c->no_slot & 0xFFFFu)) * 2246822519u ^ c->draws * 3266489917u
         ^ ((uint32_t)c->repeats | (uint32_t)c->pen[0] << 8 | (uint32_t)c->pen[1] << 16) * 668265263u ^ c->ndub * 374761393u
         ^ ((uint32_t)c->cfg.riddim | (uint32_t)c->cfg.stamp_idx << 8) * 2654435761u ^ sc_hud_tag_sig(&c->cfg);
}
#endif
