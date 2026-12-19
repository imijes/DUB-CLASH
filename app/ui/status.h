// SPDX-License-Identifier: MPL-2.0
// SOUNDCLASH status text for the screen (and the host checks): channels/follow, clash state, clash counters.
// Text only, built from the engine's and router's state: no assets, no stdio, no heap. Main loop only (reads
// a few bytes the audio interrupt writes: a stale value just redraws next frame).
#ifndef SC_UI_STATUS_H
#define SC_UI_STATUS_H
#include <stdint.h>
#include "../engine/clash.h"
#include "../midi/midi_route.h"
#define SC_STATUS_LEN 24   // a line's buffer: the longest, "RL255 ST255 255-255" (byte counters), is 19 + NUL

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
#endif
