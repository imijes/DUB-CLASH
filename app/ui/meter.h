// SPDX-License-Identifier: MPL-2.0
// Stage B3: the output meter's conventions and the CLIP readout (docs/METERS.md). Main loop only: it reads the
// counters and meters the render already keeps (voice_bus.h, preamp.h, engine.h), so the render does no new work.
// Colours: GREEN under -12 dBFS, AMBER from -12 dBFS to the soft clip's knee (-1.6 dBFS, fx.h SC_SOFT_KNEE), RED
// while samples are in the knee (the bus's soft counter moving) or for 2 s after any hard clip (the bus past the
// soft clip, the panic tail, the dry sum, the preamp's input clamp); HOLD (a colour of its own) while the echo is
// frozen and nothing is red. The echo's in-loop saturation (its tanh) is none of these and never turns it red.
// The screen reader hears "CLIP" on a hard clip, at most once per SC_CLIP_SAY_MS. No stdio, no heap, 32-bit only.
#ifndef SC_UI_METER_H
#define SC_UI_METER_H
#include <stdint.h>
#include "../engine/fx.h"

#define SC_MTR_DB_MIN    (-48)       // the bar's floor (dBFS); 0 dBFS at its end
#define SC_MTR_AMBER     8231u       // -12 dBFS: 32767 x 10^(-12 / 20)
#define SC_MTR_KNEE      ((uint32_t)SC_SOFT_KNEE)   // -1.6 dBFS
#define SC_CLIP_LATCH_MS 2000u       // red held after a hard clip
#define SC_CLIP_SAY_MS   5000u       // "CLIP" said at most this often
#define SC_MTR_FRAME_MS  50u         // the strip redrawn at most 20 times a second
enum { SC_MTR_GREEN, SC_MTR_AMBER_C, SC_MTR_RED, SC_MTR_HOLD };

// The counters a hard clip moves (each monotonic, wrapping): read by the caller, compared here by difference.
typedef struct { uint32_t bus, tail, dry, clamp; } sc_clip_counts;

typedef struct {
    sc_clip_counts last;             // as seen at the last poll
    uint32_t soft_last;              // the bus knee counter, as seen
    uint32_t red_until, said_at;     // ms: the latch's end; the last "CLIP" said
    uint32_t says;                   // "CLIP"s said (for the host checks)
    uint8_t  latched, knee, said_once, colour, pre_colour;
    uint8_t  bar_px, tick_px;        // the bar (RMS) and the peak-hold tick, in pixels
    uint32_t drawn_at;               // ms: the strip last drawn (the caller sets it)
} sc_clipmon;

// dBFS of an int16-scale peak, floored to the 1 dB step at or below it: 0 at full scale and over, SC_MTR_DB_MIN at
// or under the floor. A 48-entry threshold table (32767 x 10^(-d / 20), d = 1..48): no log, no float.
static inline int32_t sc_mtr_db(uint32_t pk)
{
    static const uint16_t TH[48] = {
        29204, 26028, 23197, 20675, 18426, 16422, 14636, 13045, 11626, 10362, 9235, 8231, 7336, 6538, 5827, 5193,
        4628, 4125, 3677, 3277, 2920, 2603, 2320, 2067, 1843, 1642, 1464, 1304, 1163, 1036, 923, 823,
        734, 654, 583, 519, 463, 413, 368, 328, 292, 260, 232, 207, 184, 164, 146, 130 };
    if (pk >= 32767u) return 0;
    for (int32_t d = 0; d < 48; d++) if (pk >= TH[d]) return -(d + 1);
    return SC_MTR_DB_MIN;
}
// The bar's length in pixels (0..w) for a peak: linear in dB from the floor to full scale.
static inline uint32_t sc_mtr_px(uint32_t pk, uint32_t w)
{
    if (pk >= 32767u) return w;
    int32_t db = sc_mtr_db(pk);
    return db <= SC_MTR_DB_MIN ? 0u : (uint32_t)(db - SC_MTR_DB_MIN) * w / (uint32_t)(-SC_MTR_DB_MIN);
}
static inline uint8_t sc_mtr_level(uint32_t pk) { return pk >= SC_MTR_KNEE ? SC_MTR_RED : pk >= SC_MTR_AMBER ? SC_MTR_AMBER_C : SC_MTR_GREEN; }

static inline uint32_t sc_clip_sum(const sc_clip_counts *c) { return c->bus + c->tail + c->dry + c->clamp; }
static inline void sc_clipmon_init(sc_clipmon *m, const sc_clip_counts *now_c, uint32_t soft)
{
    static const sc_clipmon Z;   // all zeros
    *m = Z;
    m->last = *now_c; m->soft_last = soft;
}
// One poll (every main-loop pass): the counters now, the output meter's held peak (tick) and RMS (bar), the
// pre-clip sum's held peak (the drive indicator), the echo frozen. Returns 1 when "CLIP" is to be said now.
static inline int sc_clipmon_poll(sc_clipmon *m, const sc_clip_counts *c, uint32_t soft, uint32_t out_pk,
                                  uint32_t out_rms, uint32_t pre_pk, int echo_held, uint32_t now, uint32_t w)
{
    const int hard = c->bus != m->last.bus || c->tail != m->last.tail || c->dry != m->last.dry || c->clamp != m->last.clamp;
    int say = 0;
    m->last = *c;
    m->knee = soft != m->soft_last; m->soft_last = soft;
    if (hard) {
        m->red_until = now + SC_CLIP_LATCH_MS; m->latched = 1;
        if (!m->said_once || (uint32_t)(now - m->said_at) >= SC_CLIP_SAY_MS) { m->said_at = now; m->said_once = 1; m->says++; say = 1; }
    } else if (m->latched && (int32_t)(now - m->red_until) >= 0) m->latched = 0;
    const uint8_t lvl = sc_mtr_level(out_pk);
    m->colour = m->latched || m->knee || lvl == SC_MTR_RED ? SC_MTR_RED : echo_held ? SC_MTR_HOLD : lvl;
    m->pre_colour = m->latched || m->knee ? SC_MTR_RED : sc_mtr_level(pre_pk);
    m->bar_px = (uint8_t)sc_mtr_px(out_rms, w); m->tick_px = (uint8_t)sc_mtr_px(out_pk, w);
    return say;
}
// 1 when the strip should be redrawn now: what it shows changed, and SC_MTR_FRAME_MS has passed since the last
// draw (a colour change to RED is drawn at once). The caller draws, then sets drawn_at.
static inline uint32_t sc_clipmon_sig(const sc_clipmon *m)
{
    return (uint32_t)m->bar_px | (uint32_t)m->tick_px << 8 | (uint32_t)m->colour << 16 | (uint32_t)m->pre_colour << 20;
}
static inline int sc_clipmon_due(const sc_clipmon *m, uint32_t sig_last, uint32_t now)
{
    if (sc_clipmon_sig(m) == sig_last) return 0;
    if (m->colour == SC_MTR_RED && (sig_last >> 16 & 15u) != SC_MTR_RED) return 1;
    return (uint32_t)(now - m->drawn_at) >= SC_MTR_FRAME_MS;
}

// The NPC's ride (side B): the meter red too long -> the echo pulled back under self-feedback. Red time builds while the
// strip is red and drains at half speed otherwise (a swell flickering red/amber still counts); at SC_RIDE_RED_MS it
// fires and starts again. Each ride of a turn aims the echo's loop peak lower (sc_ride_pct: 80, 60, then 45 % of
// unity, sc_echo_loop_pct), SPACE to 0 (its lift rides INTENS back up). Main loop only, 32-bit.
#define SC_RIDE_RED_MS  3000u
typedef struct { uint32_t red_ms, at; uint8_t n; } sc_ride;
static inline void sc_ride_reset(sc_ride *r, uint32_t now) { r->red_ms = 0; r->at = now; r->n = 0; }
static inline int sc_ride_poll(sc_ride *r, int red, uint32_t now)   // 1: ride now
{
    uint32_t dt = now - r->at;
    r->at = now;
    if (dt > 500u) dt = 500u;                // (a stalled loop counts no more than half a second)
    if (red) r->red_ms += dt;
    else r->red_ms = r->red_ms > dt / 2u ? r->red_ms - dt / 2u : 0u;
    if (r->red_ms < SC_RIDE_RED_MS) return 0;
    r->red_ms = 0;
    if (r->n < 255u) r->n++;
    return 1;
}
static inline uint32_t sc_ride_pct(const sc_ride *r) { return r->n <= 1u ? 80u : r->n == 2u ? 60u : 45u; }   // (n >= 1)
#endif
