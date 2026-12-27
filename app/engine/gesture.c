// SPDX-License-Identifier: MPL-2.0
// HOME-mode dub gestures (gesture.h): control deltas -> building blocks -> moves and combos, beat-phase scored.
#include "gesture.h"
#include "engine.h"
#include "sweep.h"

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
    {SC_CC_ISO_MIDS,     R_KILL,    SC_GM_DROPOUT,       0,  0},     // the catalog's: the band kills (kill-melody)
    {SC_CC_ISO_TOPS,     R_KILL,    SC_GM_DROPOUT,       0,  0},
    {SC_CC_INT_LEVEL,    R_LEVEL,   SC_GM_DROPOUT,      64,  300},   // the internal stream's dry cut
    {SC_CC_ECHO_HEADS,   R_SWING,   SC_GM_TAPE_GLIDE,   16,  1000},  // the heads / division stepped (gallop, shifts)
    {SC_CC_ECHO_SYNC,    R_SWING,   SC_GM_TAPE_GLIDE,   16,  1000},
    {SC_CC_ECHO_DEPTH,   R_RISE,    SC_GM_FB_SWELL,     40,  1000},  // wobble, saturation, drive lifted
    {SC_CC_ECHO_SAT,     R_RISE,    SC_GM_FB_SWELL,     40,  1000},
    {SC_CC_ECHO_INPUT,   R_RISE,    SC_GM_FB_SWELL,     40,  1000},
    {SC_CC_REVERB_DECAY, R_SPIKE,   SC_GM_SPRING_SPLASH, 48, 400},   // the spring's decay bumped and let back
    {SC_CC_SWEEP_FREQ,   R_SWING,   SC_GM_PHASER_SWEEP, 40,  1000},  // the filter bank swept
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
    {"VERSION ARCH", "KING TUBBY", SC_GB_RESET, 700},    {"DEAD-AIR AMBUSH", "SOUND SYSTEM", SC_GB_RESET, 700},
    {"TUBBY QA", "KING TUBBY", SC_GB_THROW, 900},         {"METRIC FLIP", "DUB WISE", SC_GB_WARP, 700},
    {"BLACK ARK SWELL", "LEE PERRY", SC_GB_THROW, 700},   {"HALF-TIME ANCHOR", "STEPPERS", SC_GB_WARP, 800},
    {"BERLIN DUB CLOUD", "DUB TECHNO", SC_GB_RESET, 900}, {"ONE-DROP HAMMER", "SOUND SYSTEM", SC_GB_RESET, 800},
    {"CHOP THROW", "DUB WISE", SC_GB_THROW, 700},         {"SIREN CHOP", "SOUND SYSTEM", SC_GB_RESET, 700},
    {"SATAN'S SCRUB", "SOUND SYSTEM", SC_GB_RESET, 900},
    {"TUBBY DROP", "KING TUBBY", SC_GB_TAKEAWAY, 900},
};
// The catalog (gesture.h SC_GT_N): name, block | status << 2, the target phase (SC_GP_*, 0 sustained)
#define TK SC_GB_TAKEAWAY
#define TH SC_GB_THROW
#define WP SC_GB_WARP
#define RS SC_GB_RESET
#define AL (SC_GT_ST_ALIAS << 2)
#define SB (SC_GT_ST_STUB << 2)
static const struct { const char *name; uint8_t meta, ph; } TECH[SC_GT_N + 1u] = {
    {"", 0, 0},
    {"DROP-OUT", TK, SC_GP_B1 | SC_GP_B4},           {"ECHO THROW", TH, SC_GP_B3 | SC_GP_OFF},
    {"TAPE RATE GLIDE", WP, SC_GP_TURN},              {"SPRING SPLASH", TH, SC_GP_B3 | SC_GP_OFF},
    {"HPF SWEEP", TK, SC_GP_B1 | SC_GP_B4},          {"INFINITE FREEZE", RS, SC_GP_B4},
    {"SIREN STAB", RS, SC_GP_B1 | SC_GP_B4},         {"PHASER DRIFT", WP, 0},
    {"VERSION SLAM", RS, SC_GP_B1},                   {"SUB-BASS DUB", TK | AL, SC_GP_BEATS},
    {"RUNAWAY DUB", WP, SC_GP_TURN},                  {"GHOST SKANK", TK | AL, SC_GP_OFF},
    {"STEPPERS DRIVE", WP, SC_GP_BEATS},              {"PHASER WASHOUT", WP | AL, SC_GP_TURN},
    {"PULL-UP", RS, SC_GP_B1},                        {"TAPE-STOP", WP | AL, SC_GP_B4},
    {"SPRING KICK", TH, SC_GP_TURN},                  {"VERSION BREAK", TK | AL, SC_GP_B1},
    {"PANNING THROW", TH | AL, SC_GP_B3 | SC_GP_OFF}, {"MICRO-STUTTER", TK | AL, SC_GP_AND},
    {"CALL AND RESPONSE", TK | AL, SC_GP_OFF},        {"SUB-DUCK", TK | AL, SC_GP_DOWN},
    {"CHORD-STAB CASCADE", TH | AL, SC_GP_OFF},       {"SATURATION RIDE", WP, SC_GP_B1},
    {"VERSION SWAP", RS | SB, SC_GP_B1},              {"POLY DELAY SHIFT", WP, SC_GP_TURN},
    {"DEAD-AIR DROP", TK | AL, SC_GP_B4},             {"FILTER-BANK SWEEP", WP, 0},
    {"LOW-END GHOSTING", TK | SB, 0},                 {"STASH AND REVEAL", RS | AL, SC_GP_B1},
    {"SWELL-IN", TH | AL, SC_GP_TURN},                {"POCKET SHIFT", WP | AL, SC_GP_OFF},
    {"MICRO-FRAGMENT", TK | AL, SC_GP_TURN},          {"SUB DRONE", WP | AL, 0},
    {"CROSS-FEEDBACK", TH | AL, 0},                   {"ACCENT INVERSION", TH | AL, SC_GP_OFF},
    {"HALF-TIME DROP", WP | AL, SC_GP_B1},            {"KILL-MELODY", TK, SC_GP_BEATS},
    {"SUB-PULSE STUTTER", TH | AL, SC_GP_B1 | SC_GP_AND}, {"DUB TECHNO TAIL", WP | AL, SC_GP_B1},
    {"COMB-FILTER JET", WP | AL, SC_GP_TURN},         {"SIREN ANSWER", RS | AL, SC_GP_OFF},
    {"ONE-DROP ACCENT", RS | AL, SC_GP_B3},           {"BUS OVERDRIVE", WP, 0},
    {"MULTI-HEAD GALLOP", WP, SC_GP_B2 | SC_GP_TURN}, {"DUBPLATE TAG", RS | AL, SC_GP_B1},
};
// The resolver, most specific first (the first row that fits): the catalog's technique for a primitive landing, by its
// CC (0 any), the move before it (pre: 0 any; 0x80 | a block), its gap from it (gx & 0x3F x 100 ms: at least, or with
// GX_MAX at most) and, with GX_PH, the technique's phase (a row skipped while the bar is unknown). The STUBs: none.
#define GX_MAX 0x80u
#define GX_PH  0x40u
#define PRE_MS 8000u                     // the move before: inside this (two bars at 60 BPM)
#define B(x) (uint8_t)(0x80u | (x))
static const struct { uint8_t tech, prim, cc, pre, gx; } RES[] = {
    {38, SC_GM_DROPOUT, SC_CC_ISO_MIDS, 0, 0},           {38, SC_GM_DROPOUT, SC_CC_ISO_TOPS, 0, 0},
    {33, SC_GM_DROPOUT, 0, SC_GM_ECHO_THROW, GX_MAX | 6}, {20, SC_GM_DROPOUT, 0, 0, GX_PH},
    {21, SC_GM_DROPOUT, 0, B(TH), GX_PH},                {22, SC_GM_DROPOUT, 0, B(TH), GX_PH},
    {12, SC_GM_DROPOUT, SC_CC_EXT_LEVEL, 0, GX_PH},      {12, SC_GM_DROPOUT, SC_CC_INT_LEVEL, 0, GX_PH},
    {27, SC_GM_DROPOUT, 0, 0, GX_PH},                    {1, SC_GM_DROPOUT, 0, 0, 0},
    {18, SC_GM_SLAM_BACK, 0, SC_GM_DROPOUT, 25},         {46, SC_GM_SLAM_BACK, 0, SC_GM_SIREN_STAB, GX_PH},
    {30, SC_GM_SLAM_BACK, 0, SC_GM_HPF_SWEEP, GX_PH},    {43, SC_GM_SLAM_BACK, 0, SC_GM_DROPOUT, GX_PH},
    {9, SC_GM_SLAM_BACK, 0, 0, 0},
    {10, SC_GM_ECHO_THROW, 0, SC_GM_DROPOUT, 0},         {36, SC_GM_ECHO_THROW, 0, B(TK), GX_PH},
    {39, SC_GM_ECHO_THROW, 0, 0, GX_PH},                 {23, SC_GM_ECHO_THROW, 0, 0, GX_PH},
    {2, SC_GM_ECHO_THROW, 0, 0, 0},
    {31, SC_GM_SPRING_SPLASH, SC_CC_REVERB_DECAY, 0, GX_PH}, {17, SC_GM_SPRING_SPLASH, SC_CC_REVERB_DECAY, 0, 0},
    {35, SC_GM_SPRING_SPLASH, 0, SC_GM_ECHO_THROW, 0},   {36, SC_GM_SPRING_SPLASH, 0, B(TK), GX_PH},
    {4, SC_GM_SPRING_SPLASH, 0, 0, 0},
    {26, SC_GM_TAPE_GLIDE, SC_CC_ECHO_HEADS, 0, GX_PH},  {26, SC_GM_TAPE_GLIDE, SC_CC_ECHO_SYNC, 0, GX_PH},
    {37, SC_GM_TAPE_GLIDE, SC_CC_ECHO_SYNC, 0, GX_PH},   {45, SC_GM_TAPE_GLIDE, SC_CC_ECHO_HEADS, 0, 0},
    {13, SC_GM_TAPE_GLIDE, SC_CC_ECHO_SYNC, 0, 0},       {19, SC_GM_TAPE_GLIDE, 0, SC_GM_ECHO_THROW, 0},
    {16, SC_GM_TAPE_GLIDE, 0, 0, GX_PH},                 {37, SC_GM_TAPE_GLIDE, 0, 0, GX_PH},
    {32, SC_GM_TAPE_GLIDE, 0, 0, GX_PH},                 {3, SC_GM_TAPE_GLIDE, 0, 0, 0},
    {28, SC_GM_PHASER_SWEEP, SC_CC_SWEEP_FREQ, 0, 0},    {41, SC_GM_PHASER_SWEEP, SC_CC_PHASER_RATE, 0, GX_PH},
    {14, SC_GM_PHASER_SWEEP, 0, 0, GX_PH},               {8, SC_GM_PHASER_SWEEP, 0, 0, 0},
    {24, SC_GM_FB_SWELL, SC_CC_ECHO_SAT, 0, 0},          {44, SC_GM_FB_SWELL, SC_CC_ECHO_INPUT, 0, 0},
    {40, SC_GM_FB_SWELL, SC_CC_ECHO_WOW_AMT, B(TH), 0},  {40, SC_GM_FB_SWELL, SC_CC_ECHO_DEPTH, B(TH), 0},
    {8, SC_GM_FB_SWELL, SC_CC_ECHO_WOW_AMT, 0, 0},       {8, SC_GM_FB_SWELL, SC_CC_ECHO_FLUT_AMT, 0, 0},
    {8, SC_GM_FB_SWELL, SC_CC_ECHO_DEPTH, 0, 0},         {34, SC_GM_FB_SWELL, 0, SC_GM_DROPOUT, 0},
    {11, SC_GM_FB_SWELL, 0, 0, 0},
    {42, SC_GM_SIREN_STAB, 0, SC_GM_ECHO_THROW, GX_PH},  {7, SC_GM_SIREN_STAB, 0, 0, 0},
    {5, SC_GM_HPF_SWEEP, 0, 0, 0}, {15, SC_GM_PULL_UP, 0, 0, 0}, {6, SC_GM_FREEZE_DROP, 0, 0, 0},
};
#define RES_N (sizeof RES / sizeof RES[0])
// the combos: steps oldest first (a block: 0x80 | SC_GB_*; a move or a combo landed: SC_GM_*), all inside win, at least
// lo x 100 ms. The windows sized for a human on the panel (a bank switched between steps: ENV, EDIT, FX): 9 s and up. The first 3 first (as before: what they read is theirs); the 8 after them only what those leave
// (a combo of the first 3 a step of an upgrade: QA, BERLIN; VERSION the TUBBY's shape held past its window).
// need 1: every step on the MIDS kill, and the echo long and intense (sc_gest_echo)
static const struct { uint8_t move, n, step[SC_GEST_HIST]; uint16_t win; uint8_t lo, need; } COMBO[] = {
    {SC_GM_TUBBY, 3, {B(TK), B(TH), B(RS)}, 12000, 0, 0},          // drop it, throw it, bring it back
    {SC_GM_WHEEL, 2, {SC_GM_SIREN_STAB, SC_GM_PULL_UP}, 9000, 0, 0},   // the siren calls the wheel-up (HPF rise optional)
    {SC_GM_BLACK_ARK, 2, {B(TH), B(WP)}, 9000, 0, 0},             // a throw into the phaser / tape
    {SC_GM_TUBBY_QA, 2, {SC_GM_TUBBY, SC_GM_SPRING_SPLASH}, 9000, 0, 0},     // the special answered by the spring on 4
    {SC_GM_BERLIN, 2, {SC_GM_BLACK_ARK, SC_GM_SLAM_BACK}, 9000, 0, 0},       // cascade, wobble, then the sub slam
    {SC_GM_BERLIN, 3, {SC_GM_BLACK_ARK, B(TK), SC_GM_SLAM_BACK}, 15000, 0, 0},   // (a slam: its kill first)
    {SC_GM_ONE_DROP, 4, {B(TK), SC_GM_ECHO_THROW, SC_GM_SPRING_SPLASH, SC_GM_SIREN_STAB}, 15000, 0, 0},
    {SC_GM_HALF_TIME, 4, {SC_GM_TAPE_GLIDE, SC_GM_DROPOUT, SC_GM_SLAM_BACK, SC_GM_TAPE_GLIDE}, 24000, 0, 0},
    {SC_GM_VERSION, 3, {SC_GM_DROPOUT, SC_GM_ECHO_THROW, SC_GM_SLAM_BACK}, 24000, 40, 0},   // the strip held a bar or two
    {SC_GM_DEAD_AIR, 3, {SC_GM_DROPOUT, SC_GM_FREEZE_DROP, SC_GM_SLAM_BACK}, 18000, 0, 0},  // mute, tail choked, slam
    {SC_GM_ARK_SWELL, 4, {SC_GM_SPRING_SPLASH, B(TK), SC_GM_SLAM_BACK, SC_GM_ECHO_THROW}, 18000, 0, 0},
    {SC_GM_ARK_SWELL, 3, {SC_GM_SPRING_SPLASH, B(RS), SC_GM_ECHO_THROW}, 15000, 0, 0},
    {SC_GM_METRIC_FLIP, 3, {SC_GM_TAPE_GLIDE, SC_GM_FREEZE_DROP, SC_GM_TAPE_GLIDE}, 18000, 0, 0},
    {SC_GM_CHOP_THROW, 2, {SC_GM_SLAM_BACK, SC_GM_DROPOUT}, SC_GEST_CHOP_WIN_MS, 0, 1},   // MIDS let through, killed again
};
#define COMBO_N (sizeof COMBO / sizeof COMBO[0])

void sc_gest_init(sc_gest *g)
{
    uint8_t *p = (uint8_t *)g;
    uint32_t i;
    for (i = 0; i < sizeof *g; i++) p[i] = 0;
}
const char *sc_gest_name(uint8_t m) { return MOVE[m < SC_GM_N ? m : 0].name; }
const char *sc_gest_tag(uint8_t m) { return MOVE[m < SC_GM_N ? m : 0].tag; }
// each move's speech callout (speech_cfg.h; 0 none): the combos all, the singles only the signature ones (a PULL UP's
// is the REWIND's own, said by the engine after its rest)
static const uint8_t CALLOUT[SC_GM_N] = {
    [SC_GM_SLAM_BACK] = SC_CALL_BOOM,
    [SC_GM_TUBBY] = SC_CALL_TUBBY, [SC_GM_BLACK_ARK] = SC_CALL_BLACK_ARK, [SC_GM_WHEEL] = SC_CALL_WHEEL,
    [SC_GM_VERSION] = SC_CALL_BIG_TUNE, [SC_GM_DEAD_AIR] = SC_CALL_BIG_TUNE, [SC_GM_TUBBY_QA] = SC_CALL_BIG_TUNE,
    [SC_GM_METRIC_FLIP] = SC_CALL_BIG_TUNE, [SC_GM_ARK_SWELL] = SC_CALL_BIG_TUNE, [SC_GM_HALF_TIME] = SC_CALL_BIG_TUNE,
    [SC_GM_BERLIN] = SC_CALL_BIG_TUNE, [SC_GM_ONE_DROP] = SC_CALL_BIG_TUNE, [SC_GM_CHOP_THROW] = SC_CALL_CHOP_THROW,
    [SC_GM_SIREN_CHOP] = SC_CALL_SIREN_CHOP, [SC_GM_SATAN] = SC_CALL_BIG_TUNE, [SC_GM_TUBBY_DROP] = SC_CALL_TUBBY };
uint8_t sc_gest_callout(uint8_t m) { return m < SC_GM_N ? CALLOUT[m] : 0u; }
uint8_t sc_gest_block(uint8_t m) { return MOVE[m < SC_GM_N ? m : 0].block; }
const char *sc_gest_tech_name(uint8_t t) { return TECH[t <= SC_GT_N ? t : 0].name; }
uint8_t sc_gest_tech_block(uint8_t t) { return TECH[t <= SC_GT_N ? t : 0].meta & 3u; }
uint8_t sc_gest_tech_status(uint8_t t) { return t && t <= SC_GT_N ? TECH[t].meta >> 2 : SC_GT_ST_STUB; }
uint8_t sc_gest_tech_phase(uint8_t t) { return TECH[t <= SC_GT_N ? t : 0].ph; }

void sc_gest_bar(sc_gest *g, uint8_t beat, uint32_t bpm_x100)
{
    uint32_t gr = bpm_x100 ? (bpm_x100 * (SC_PPQN * SC_GEST_GRACE_MS / 100u) + 30000u) / 60000u : SC_GEST_GOOD_TICKS;
    g->beat = beat < 4u ? (uint8_t)(beat + 1u) : 0u;
    g->grace = (uint8_t)(gr < SC_GEST_GRACE_MIN ? SC_GEST_GRACE_MIN : gr > SC_GEST_GRACE_MAX ? SC_GEST_GRACE_MAX : gr);
}
uint8_t sc_gest_phase(uint8_t beat, uint8_t tick, uint8_t grace)
{
    uint32_t b;
    if (!beat || beat > 4u) return 0;
    b = beat - 1u;
    if (tick >= SC_PPQN / 2u - grace && tick <= SC_PPQN / 2u + grace) return SC_GP_AND;   // the eighth's "&"
    if (tick > SC_PPQN / 2u) { tick = (uint8_t)(SC_PPQN - tick); b = (b + 1u) & 3u; }   // early for the next beat
    return tick <= grace ? (uint8_t)(1u << b) : 0u;
}
static int step_ok(uint8_t step, uint8_t move);
static uint8_t tech_of(const sc_gest *g, uint8_t move, uint8_t lp, uint32_t ms)
{
    uint32_t i;
    for (i = 0; i < RES_N; i++) {
        const uint8_t gx = RES[i].gx, gap = gx & 0x3Fu;
        if (RES[i].prim != move || (RES[i].cc && RES[i].cc != g->cc)) continue;
        if (RES[i].pre && (!g->hist[1] || ms - g->hist_t[1] > PRE_MS || !step_ok(RES[i].pre, g->hist[1]))) continue;
        if (gap && (gx & GX_MAX ? ms - g->hist_t[1] > gap * 100u : ms - g->hist_t[1] < gap * 100u)) continue;
        if ((gx & GX_PH) && !(lp & TECH[RES[i].tech].ph)) continue;
        return RES[i].tech;
    }
    return 0;
}

uint8_t sc_gest_timing(uint8_t tick)
{
    uint32_t d = (uint32_t)tick % (SC_PPQN / 2u);
    if (d > SC_PPQN / 4u) d = SC_PPQN / 2u - d;      // to the nearest beat or offbeat
    return d <= SC_GEST_PERFECT_TICKS ? SC_GT_PERFECT : d <= SC_GEST_GOOD_TICKS ? SC_GT_GOOD : SC_GT_LOOSE;
}
static uint16_t pts(uint8_t move, uint8_t timing, uint8_t mult, uint8_t ph)
{
    const uint32_t p = MOVE[move].base * (3u - timing) * mult / 8u;
    return (uint16_t)(ph ? p * 5u / 4u : p);
}

static int step_ok(uint8_t step, uint8_t move) { return step & 0x80u ? MOVE[move].block == (step & 0x7Fu) : step == move; }
static uint8_t combo_of(sc_gest *g, uint32_t ms)
{
    uint32_t c, i;
    for (c = 0; c < COMBO_N; c++) {
        const uint8_t n = COMBO[c].n;
        if (g->last_t[COMBO[c].move] && ms - g->last_t[COMBO[c].move] < SC_GEST_COMBO_COOL_MS) continue;
        if (COMBO[c].need && !g->echo) continue;
        for (i = 0; i < n; i++)                     // hist[0] the newest: the last step
            if (!g->hist[i] || !step_ok(COMBO[c].step[n - 1u - i], g->hist[i]) || (COMBO[c].need && g->hist_cc[i] != SC_CC_ISO_MIDS)) break;
        if (i == n && ms - g->hist_t[n - 1u] <= COMBO[c].win && ms - g->hist_t[n - 1u] >= COMBO[c].lo * 100u) return COMBO[c].move;
    }
    return 0;
}

static uint8_t chain_on(sc_gest *g, uint32_t ms)   // a scored landing: the chain on (or a new one), its multiplier
{
    g->chain = g->chain && ms - g->chain_t <= SC_GEST_CHAIN_MS && g->chain < 255u ? g->chain + 1u : 1u;
    if (g->chain == 1u) g->score = 0;                // a new trick, combo or chain: its own score
    g->chain_t = ms;
    return (uint8_t)(4u + g->chain - 1u < SC_GEST_MULT_MAX ? 4u + g->chain - 1u : SC_GEST_MULT_MAX);
}
static int combo_ok(sc_gest *g, uint8_t c, uint32_t ms)   // past the combos' cooldown, under CLASH's cap (else counted)
{
    if (g->last_t[c] && ms - g->last_t[c] < SC_GEST_COMBO_COOL_MS) { g->spam++; return 0; }
    if (g->rules && g->uses[c] >= SC_GEST_ROUND_MAX) { g->refused++; return 0; }
    return 1;
}
// a combo its own detector read whole (SIREN CHOP): as land()'s combo branch, with the combos' cooldown and CLASH's cap
static int land_combo(sc_gest *g, uint8_t c, uint8_t tick, uint8_t beat, uint32_t ms)
{
    const uint8_t t = sc_gest_timing(tick), lp = sc_gest_phase(beat, tick, g->grace);
    uint32_t i;
    if (!ms) ms = 1u;
    if (!combo_ok(g, c, ms)) return 0;
    const uint8_t m = chain_on(g, ms);
    const sc_gest_hit h = {c, MOVE[c].block, t, 1, g->chain, m, 0, (uint8_t)(lp != 0u), (uint16_t)(pts(c, t, m, lp != 0u) >> (g->rules ? g->uses[c] : 0u))};
    if (g->rules) g->uses[c]++;
    g->last_t[c] = ms; g->combos++; g->hits++;
    for (i = 1; i < SC_GEST_HIST; i++) g->hist[i] = 0;
    g->hist[0] = c; g->hist_t[0] = ms; g->hist_cc[0] = g->cc;   // (a step of an upgrade, as the table's combos)
    g->score += h.points;
    g->out = h;                                      // (it preempts the stab its last tap landed)
    return 1;
}
static int siren_tap(sc_gest *g, uint8_t v, uint32_t ms, uint8_t tick)   // SIREN CHOP's taps: 1 when the run is complete
{
    const int on = v >= 64u, bend = (g->sman & g->smask) != 0u;
    if (on == g->st_on) return 0;
    g->st_on = (uint8_t)on;
    if (on) { g->st_press = ms; g->st_mod = (uint8_t)bend; if (!g->st_n) g->st_tick = tick, g->st_beat = g->beat; return 0; }
    if (!(g->st_mod && bend && ms - g->st_press <= SC_GEST_SCHOP_TAP_MS)) { g->st_n = 0; return 0; }   // held, unbent: no run
    if (g->st_n && g->st_press - g->st_last > SC_GEST_SCHOP_GAP_MS) { g->st_n = 0; g->st_tick = tick; g->st_beat = g->beat; }
    g->st_last = g->st_press;
    if (++g->st_n < SC_GEST_SCHOP_TAPS) return 0;
    g->st_n = 0;
    return 1;
}

static int land(sc_gest *g, uint8_t move, uint8_t tick, uint8_t beat, uint32_t ms)
{
    const uint8_t t = sc_gest_timing(tick), lp = sc_gest_phase(beat, tick, g->grace);
    uint8_t c, tech, ph;
    sc_gest_hit h;
    if (!ms) ms = 1u;                                // (0: never)
    if (g->last_t[move] && ms - g->last_t[move] < SC_GEST_COOL_MS) { g->spam++; return 0; }
    if (g->cool_t[move]) {                           // cooling down after too many repeats: not scored till it ends
        if (ms - g->cool_t[move] < SC_GEST_REST_MS) { g->spam++; return 0; }
        g->cool_t[move] = 0; g->reps[move] = 0;
    }
    if (g->last_t[move] && ms - g->last_t[move] >= SC_GEST_REST_MS) g->reps[move] = 0;   // rested: a fresh run
    if (g->reps[move] >= SC_GEST_REPEAT_MAX) {       // one too many in a run: its cooldown starts (said once)
        g->cool_t[move] = ms; g->cooled = move; g->cools++; g->spam++;
        return 0;
    }
    if (g->rules && g->uses[move] >= SC_GEST_ROUND_MAX) { g->refused++; return 0; }   // CLASH: over its cap this round
    g->last_t[move] = ms;
    g->reps[move]++;
    const uint8_t m = chain_on(g, ms);
    for (c = SC_GEST_HIST - 1u; c; c--) { g->hist[c] = g->hist[c - 1u]; g->hist_t[c] = g->hist_t[c - 1u]; g->hist_cc[c] = g->hist_cc[c - 1u]; }
    g->hist[0] = move; g->hist_t[0] = ms; g->hist_cc[0] = g->cc;
    g->hits++;
    tech = tech_of(g, move, lp, ms);
    ph = (uint8_t)(lp && (lp & TECH[tech].ph) != 0u);   // the technique's beat hit: x1.25
    c = combo_of(g, ms);
    if (c && g->rules && g->uses[c] >= SC_GEST_ROUND_MAX) { g->refused++; c = 0; }   // a combo over its cap: the single
    if (c) {                                        // the combo preempts the single that completes it
        h = (sc_gest_hit){c, MOVE[c].block, t, 1, g->chain, m, tech, ph, (uint16_t)(pts(c, t, m, ph) >> (g->rules ? g->uses[c] : 0u))};
        if (g->rules) g->uses[c]++;
        g->last_t[c] = ms; g->combos++;
        for (c = 1; c < SC_GEST_HIST; c++) g->hist[c] = 0;
        g->hist[0] = h.move;                         // the combo stays: a step of an upgrade (QA, BERLIN)
    } else {
        h = (sc_gest_hit){move, MOVE[move].block, t, 0, g->chain, m, tech, ph, (uint16_t)(pts(move, t, m, ph) >> (g->rules ? g->uses[move] : 0u))};
        if (g->rules) g->uses[move]++;
        if (g->out.move && g->out.combo) { g->score += h.points; g->out.chain = h.chain; return 0; }   // an untaken combo stays (its HITS up to date)
    }
    g->score += h.points;
    g->out = h;
    return 1;
}

static int slot_cc(sc_gest *g, uint8_t cc, uint8_t v, uint32_t ms, uint8_t tick);
static void tdrop_cc(sc_gest *g, uint8_t cc, uint8_t v, uint32_t ms);
int sc_gest_cc(sc_gest *g, uint8_t cc, uint8_t v, uint32_t ms, uint8_t tick)
{
    if (cc == SC_CC_SIREN_DOWN || cc == SC_CC_SIREN_UP) {   // SIREN CHOP's switches (no move of their own)
        const uint8_t b = cc == SC_CC_SIREN_UP ? 2u : 1u;
        g->sman = (uint8_t)(v >= 64u ? g->sman | b : g->sman & ~b);
        return 0;
    }
    if (cc >= SC_CC_ISO_SUB && cc <= SC_CC_ISO_TOPS) tdrop_cc(g, cc, v, ms);   // (the DROP-OUT read on, unchanged)
    if (cc == SC_CC_DSIREN && siren_tap(g, v, ms, tick) && combo_ok(g, SC_GM_SIREN_CHOP, ms ? ms : 1u)) {
        uint32_t i;                                  // the run's last tap: the combo, in place of its stab
        for (i = 0; i < SC_GEST_SLOTS && SLOT[i].cc != cc; i++) {}
        if (i < SC_GEST_SLOTS) { g->s[i].v = v; g->s[i].armed = 0; }
        g->cc = cc;
        return land_combo(g, SC_GM_SIREN_CHOP, g->st_tick, g->st_beat, ms);
    }
    return slot_cc(g, cc, v, ms, tick);
}
void sc_gest_siren(sc_gest *g, uint8_t mask) { g->smask = mask & 3u; }
int sc_gest_special(sc_gest *g, uint8_t move, uint32_t ms, uint8_t tick)   // landed now, on the beat it reaches
{
    if (move != SC_GM_SATAN && move != SC_GM_TUBBY_DROP) return 0;
    g->cc = move == SC_GM_SATAN ? SC_CC_REWIND : SC_CC_ISO_TOPS;
    return land_combo(g, move, tick, g->beat, ms);
}
int sc_gest_satan(sc_gest *g, uint32_t ms, uint8_t tick) { return sc_gest_special(g, SC_GM_SATAN, ms, tick); }
static void tdrop_cc(sc_gest *g, uint8_t cc, uint8_t v, uint32_t ms)   // TUBBY DROP's read of a kill key
{
    const uint8_t b = (uint8_t)(1u << (cc - SC_CC_ISO_SUB));
    uint32_t i, first = ms;
    if (v < 64u) { g->td_kill &= (uint8_t)~b; return; }
    if (g->td_kill & b) return;                  // (held: not a new kill)
    g->td_kill |= b; g->td_at[cc - SC_CC_ISO_SUB] = ms;
    if (g->td_kill != 15u || !g->echo) return;   // (no long delay already set: the kills stay plain DROP-OUTs)
    for (i = 0; i < 4u; i++) if (ms - g->td_at[i] > ms - first) first = g->td_at[i];
    if (ms - first <= SC_GEST_TDROP_WIN_MS) g->td_req = 1;
}
int sc_gest_tdrop_req(sc_gest *g) { const int r = g->td_req; g->td_req = 0; return r; }

static int slot_cc(sc_gest *g, uint8_t cc, uint8_t v, uint32_t ms, uint8_t tick)
{
    uint32_t i;
    for (i = 0; i < SC_GEST_SLOTS && SLOT[i].cc != cc; i++) {}
    if (i == SC_GEST_SLOTS) return 0;
    sc_gest_slot *s = &g->s[i];
    const uint8_t bt = g->beat;
    g->cc = cc;
    const uint8_t r = SLOT[i].rule, mv = SLOT[i].move, thr = SLOT[i].thr, old = s->v;
    const int on = v >= 64u, was = old >= 64u, gate = r >= R_PULSE || r == R_KILL;
    int hit = 0;
    s->v = v;
    if (!gate && !s->seen) { s->seen = 1; s->ref = v; s->ref_t = ms; return 0; }   // a knob's first value: where it is
    if (gate) {
        if (on == was) return 0;
        if (on) {
            if (r == R_KILL) hit = land(g, mv, tick, bt, ms);
            else if (r == R_TRIG) return land(g, mv, tick, bt, ms);
            s->armed = 1; s->ref_tick = tick; s->ref_beat = bt; s->ref_t = ms;
        } else if (s->armed) {
            s->armed = 0;
            if (r == R_KILL) hit = land(g, SC_GM_SLAM_BACK, tick, bt, ms);
            else if (r == R_RELEASE) hit = land(g, mv, tick, bt, ms);
            else if (ms - s->ref_t <= SLOT[i].win) hit = land(g, mv, s->ref_tick, s->ref_beat, ms);   // PULSE / STAB: on its press
        }
        return hit;
    }
    // knobs: a window from the last turn-around (or a pause past win) to here
    {
        const int up = v > old, dn = v < old, dir = s->armed & 6u;
        if (v == old) return 0;
        if (r == R_SPIKE && (s->armed & 1u)) {       // a throw out: its release back near where it started
            if (ms - s->ref_t > SC_GEST_HELD_MS) s->armed = 0;
            else if (v <= s->ref + thr / 2u) { s->armed = 0; hit = land(g, mv, s->ref_tick, s->ref_beat, ms); s->ref = v; s->ref_t = ms; }
            return hit;
        }
        if (ms - s->ref_t > SLOT[i].win || (up && dir == 4u) || (dn && dir == 2u)) { s->ref = old; s->ref_t = ms; s->ref_tick = tick; s->ref_beat = bt; }
        s->armed = (uint8_t)((s->armed & 1u) | (up ? 2u : 4u));
        if (r == R_SPIKE) {
            if (up && v >= s->ref + thr) { s->armed |= 1u; s->ref_t = ms; s->ref_tick = tick; s->ref_beat = bt; }
            return 0;
        }
        if (r == R_LEVEL) {
            if (dn && s->ref >= v + thr) { s->armed |= 1u; hit = land(g, mv, tick, bt, ms); s->ref = v; s->ref_t = ms; }
            else if (up && (s->armed & 1u) && v >= s->ref + thr) { s->armed &= 6u; hit = land(g, SC_GM_SLAM_BACK, tick, bt, ms); s->ref = v; s->ref_t = ms; }
            return hit;
        }
        if ((r == R_RISE && up && v >= s->ref + thr) || (r == R_SWING && (up ? v - s->ref : s->ref - v) >= thr)) {
            hit = land(g, mv, tick, bt, ms);
            s->ref = v; s->ref_t = ms;
        }
    }
    return hit;
}

void sc_gest_echo(sc_gest *g, uint32_t delay_ms, uint32_t fb_q14)
{
    g->echo = delay_ms >= SC_GEST_CHOP_MS && fb_q14 >= SC_GEST_CHOP_FB;
}

void sc_gest_round(sc_gest *g, int rules)
{
    uint32_t i;
    for (i = 0; i < SC_GM_N; i++) { g->uses[i] = 0; g->reps[i] = 0; g->cool_t[i] = 0; }   /* (a round: no cooldowns carried) */
    g->rules = rules != 0;
}

int sc_gest_take(sc_gest *g, sc_gest_hit *h)
{
    if (!g->out.move) return 0;
    *h = g->out;
    g->out.move = 0;
    return 1;
}
