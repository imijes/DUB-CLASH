// SPDX-License-Identifier: MPL-2.0
// HOME-mode dub gestures (gesture.h): control deltas -> building blocks -> moves and combos, beat-phase scored.
#include "gesture.h"
#include "engine.h"

enum { R_KILL, R_LEVEL, R_RISE, R_SWING, R_SPIKE, R_PULSE, R_STAB, R_TRIG, R_RELEASE };
static const struct { uint8_t cc, rule, move, thr; uint16_t win; } SLOT[SC_GEST_SLOTS] = {
    {SC_CC_ISO_SUB,      R_KILL,    SC_GM_DROPOUT,       0,  0},     // a kill: the drop; its release: back in
    {SC_CC_ISO_BASS,     R_KILL,    SC_GM_DROPOUT,       0,  0},
    {SC_CC_EXT_LEVEL,    R_LEVEL,   SC_GM_DROPOUT,      64,  300},   // the stream pulled down fast, then up fast
    {SC_CC_HPF,          R_RISE,    SC_GM_HPF_SWEEP,    48,  800},
    {SC_CC_ECHO_SEND,    R_SPIKE,   SC_GM_ECHO_THROW,   48,  400},   // up fast, back down inside 3 s
    {SC_CC_REVERB_SEND,  R_SPIKE,   SC_GM_SPRING_SPLASH, 48, 400},
    {SC_CC_ECHO_PUSH,    R_PULSE,   SC_GM_ECHO_THROW,    0,  3000},  // a press and its release (PUSH / THROW)
    {SC_CC_REVERB_THROW, R_PULSE,   SC_GM_SPRING_SPLASH, 0,  3000},
    {SC_CC_DSIREN,       R_STAB,    SC_GM_SIREN_STAB,    0,  800},   // a short press: a stab (held longer: a wail)
    {SC_CC_REWIND,       R_TRIG,    SC_GM_PULL_UP,       0,  0},
    {SC_CC_ECHO_HOLD,    R_RELEASE, SC_GM_FREEZE_DROP,   0,  0},     // a freeze let go
    {SC_CC_ECHO_RATE,    R_SWING,   SC_GM_TAPE_GLIDE,   32,  1000},  // either way
    {SC_CC_PHASER_RATE,  R_RISE,    SC_GM_PHASER_SWEEP, 40,  1000},
    {SC_CC_PHASER_DEPTH, R_RISE,    SC_GM_PHASER_SWEEP, 40,  1000},
    {SC_CC_ECHO_FB,      R_RISE,    SC_GM_FB_SWELL,     40,  1000},
    {SC_CC_ECHO_FEEDBACK, R_RISE,   SC_GM_FB_SWELL,     40,  1000},
    {SC_CC_ECHO_WOW_AMT, R_RISE,    SC_GM_FB_SWELL,     40,  1000},
    {SC_CC_ECHO_FLUT_AMT, R_RISE,   SC_GM_FB_SWELL,     40,  1000},
    {SC_CC_PHASER_FB,    R_RISE,    SC_GM_FB_SWELL,     40,  1000},
};
#define SC_GEST_HELD_MS 3000u            // a spike's release, inside this of its onset
static const struct { const char *name, *tag; uint8_t block; uint16_t base; } MOVE[SC_GM_N] = {
    {"", "", 0, 0},
    {"DROP-OUT", "TAKEAWAY", SC_GB_TAKEAWAY, 100},    {"HPF SWEEP", "TAKEAWAY", SC_GB_TAKEAWAY, 200},
    {"ECHO THROW", "THROW", SC_GB_THROW, 200},        {"SPRING SPLASH", "THROW", SC_GB_THROW, 100},
    {"TAPE GLIDE", "WARP", SC_GB_WARP, 200},          {"PHASER SWEEP", "WARP", SC_GB_WARP, 200},
    {"FEEDBACK SWELL", "WARP", SC_GB_WARP, 200},      {"SIREN STAB", "RESET", SC_GB_RESET, 100},
    {"PULL-UP", "RESET", SC_GB_RESET, 100},           {"SLAM BACK", "RESET", SC_GB_RESET, 100},
    {"FREEZE DROP", "RESET", SC_GB_RESET, 200},
    {"TUBBY SPECIAL", "KING TUBBY", SC_GB_RESET, 600}, {"BLACK ARK SPIRAL", "LEE PERRY", SC_GB_WARP, 700},
    {"SOUND SYSTEM WHEEL", "SOUND SYSTEM", SC_GB_RESET, 800},
};
// the combos, the longest first: steps oldest first (a block: 0x80 | SC_GB_*; a move: SC_GM_*), all inside win
#define B(x) (uint8_t)(0x80u | (x))
static const struct { uint8_t move, n, step[SC_GEST_HIST]; uint16_t win; } COMBO[3] = {
    {SC_GM_TUBBY, 3, {B(SC_GB_TAKEAWAY), B(SC_GB_THROW), B(SC_GB_RESET)}, 4000},   // drop it, throw it, bring it back
    {SC_GM_WHEEL, 2, {SC_GM_SIREN_STAB, SC_GM_PULL_UP, 0}, 3000},                  // the siren calls the wheel-up
    {SC_GM_BLACK_ARK, 2, {B(SC_GB_THROW), B(SC_GB_WARP), 0}, 3000},                // a throw into the phaser / tape
};

void sc_gest_init(sc_gest *g)
{
    uint8_t *p = (uint8_t *)g;
    uint32_t i;
    for (i = 0; i < sizeof *g; i++) p[i] = 0;
}
const char *sc_gest_name(uint8_t m) { return MOVE[m < SC_GM_N ? m : 0].name; }
const char *sc_gest_tag(uint8_t m) { return MOVE[m < SC_GM_N ? m : 0].tag; }
uint8_t sc_gest_block(uint8_t m) { return MOVE[m < SC_GM_N ? m : 0].block; }

uint8_t sc_gest_timing(uint8_t tick)
{
    uint32_t d = (uint32_t)tick % (SC_PPQN / 2u);
    if (d > SC_PPQN / 4u) d = SC_PPQN / 2u - d;      // to the nearest beat or offbeat
    return d <= SC_GEST_PERFECT_TICKS ? SC_GT_PERFECT : d <= SC_GEST_GOOD_TICKS ? SC_GT_GOOD : SC_GT_LOOSE;
}
static uint16_t pts(uint8_t move, uint8_t timing, uint8_t mult) { return (uint16_t)(MOVE[move].base * (3u - timing) * mult / 8u); }

static int step_ok(uint8_t step, uint8_t move) { return step & 0x80u ? MOVE[move].block == (step & 0x7Fu) : step == move; }
static uint8_t combo_of(sc_gest *g, uint32_t ms)
{
    uint32_t c, i;
    for (c = 0; c < 3u; c++) {
        const uint8_t n = COMBO[c].n;
        if (g->last_t[COMBO[c].move] && ms - g->last_t[COMBO[c].move] < SC_GEST_COMBO_COOL_MS) continue;
        for (i = 0; i < n; i++)                     // hist[0] the newest: the last step
            if (!g->hist[i] || !step_ok(COMBO[c].step[n - 1u - i], g->hist[i])) break;
        if (i == n && ms - g->hist_t[n - 1u] <= COMBO[c].win) return COMBO[c].move;
    }
    return 0;
}

static int land(sc_gest *g, uint8_t move, uint8_t tick, uint32_t ms)
{
    const uint8_t t = sc_gest_timing(tick);
    uint8_t c;
    sc_gest_hit h;
    if (!ms) ms = 1u;                                // (0: never)
    if (g->last_t[move] && ms - g->last_t[move] < SC_GEST_COOL_MS) { g->spam++; return 0; }
    if (g->rules && g->uses[move] >= SC_GEST_ROUND_MAX) { g->refused++; return 0; }   // CLASH: over its cap this round
    g->last_t[move] = ms;
    g->chain = g->chain && ms - g->chain_t <= SC_GEST_CHAIN_MS && g->chain < 255u ? g->chain + 1u : 1u;
    if (g->chain == 1u) g->score = 0;                // a new trick, combo or chain: its own score
    g->chain_t = ms;
    const uint8_t m = (uint8_t)(4u + g->chain - 1u < SC_GEST_MULT_MAX ? 4u + g->chain - 1u : SC_GEST_MULT_MAX);
    for (c = SC_GEST_HIST - 1u; c; c--) { g->hist[c] = g->hist[c - 1u]; g->hist_t[c] = g->hist_t[c - 1u]; }
    g->hist[0] = move; g->hist_t[0] = ms;
    g->hits++;
    c = combo_of(g, ms);
    if (c && g->rules && g->uses[c] >= SC_GEST_ROUND_MAX) { g->refused++; c = 0; }   // a combo over its cap: the single
    if (c) {                                        // the combo preempts the single that completes it
        h = (sc_gest_hit){c, MOVE[c].block, t, 1, g->chain, m, (uint16_t)(pts(c, t, m) >> (g->rules ? g->uses[c] : 0u))};
        if (g->rules) g->uses[c]++;
        g->last_t[c] = ms; g->combos++;
        for (c = 0; c < SC_GEST_HIST; c++) g->hist[c] = 0;
        c = h.move;
    } else {
        h = (sc_gest_hit){move, MOVE[move].block, t, 0, g->chain, m, (uint16_t)(pts(move, t, m) >> (g->rules ? g->uses[move] : 0u))};
        if (g->rules) g->uses[move]++;
        if (g->out.move && g->out.combo) { g->score += h.points; g->out.chain = h.chain; return 0; }   // an untaken combo stays (its HITS up to date)
    }
    g->score += h.points;
    g->out = h;
    return 1;
}

int sc_gest_cc(sc_gest *g, uint8_t cc, uint8_t v, uint32_t ms, uint8_t tick)
{
    uint32_t i;
    for (i = 0; i < SC_GEST_SLOTS && SLOT[i].cc != cc; i++) {}
    if (i == SC_GEST_SLOTS) return 0;
    sc_gest_slot *s = &g->s[i];
    const uint8_t r = SLOT[i].rule, mv = SLOT[i].move, thr = SLOT[i].thr, old = s->v;
    const int on = v >= 64u, was = old >= 64u, gate = r >= R_PULSE || r == R_KILL;
    int hit = 0;
    s->v = v;
    if (!gate && !s->seen) { s->seen = 1; s->ref = v; s->ref_t = ms; return 0; }   // a knob's first value: where it is
    if (gate) {
        if (on == was) return 0;
        if (on) {
            if (r == R_KILL) hit = land(g, mv, tick, ms);
            else if (r == R_TRIG) return land(g, mv, tick, ms);
            s->armed = 1; s->ref_tick = tick; s->ref_t = ms;
        } else if (s->armed) {
            s->armed = 0;
            if (r == R_KILL) hit = land(g, SC_GM_SLAM_BACK, tick, ms);
            else if (r == R_RELEASE) hit = land(g, mv, tick, ms);
            else if (ms - s->ref_t <= SLOT[i].win) hit = land(g, mv, s->ref_tick, ms);   // PULSE / STAB: on its press
        }
        return hit;
    }
    // knobs: a window from the last turn-around (or a pause past win) to here
    {
        const int up = v > old, dn = v < old, dir = s->armed & 6u;
        if (v == old) return 0;
        if (r == R_SPIKE && (s->armed & 1u)) {       // a throw out: its release back near where it started
            if (ms - s->ref_t > SC_GEST_HELD_MS) s->armed = 0;
            else if (v <= s->ref + thr / 2u) { s->armed = 0; hit = land(g, mv, s->ref_tick, ms); s->ref = v; s->ref_t = ms; }
            return hit;
        }
        if (ms - s->ref_t > SLOT[i].win || (up && dir == 4u) || (dn && dir == 2u)) { s->ref = old; s->ref_t = ms; s->ref_tick = tick; }
        s->armed = (uint8_t)((s->armed & 1u) | (up ? 2u : 4u));
        if (r == R_SPIKE) {
            if (up && v >= s->ref + thr) { s->armed |= 1u; s->ref_t = ms; s->ref_tick = tick; }
            return 0;
        }
        if (r == R_LEVEL) {
            if (dn && s->ref >= v + thr) { s->armed |= 1u; hit = land(g, mv, tick, ms); s->ref = v; s->ref_t = ms; }
            else if (up && (s->armed & 1u) && v >= s->ref + thr) { s->armed &= 6u; hit = land(g, SC_GM_SLAM_BACK, tick, ms); s->ref = v; s->ref_t = ms; }
            return hit;
        }
        if ((r == R_RISE && up && v >= s->ref + thr) || (r == R_SWING && (up ? v - s->ref : s->ref - v) >= thr)) {
            hit = land(g, mv, tick, ms);
            s->ref = v; s->ref_t = ms;
        }
    }
    return hit;
}

void sc_gest_round(sc_gest *g, int rules)
{
    uint32_t i;
    for (i = 0; i < SC_GM_N; i++) g->uses[i] = 0;
    g->rules = rules != 0;
}

int sc_gest_take(sc_gest *g, sc_gest_hit *h)
{
    if (!g->out.move) return 0;
    *h = g->out;
    g->out.move = 0;
    return 1;
}
