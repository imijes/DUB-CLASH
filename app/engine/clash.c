// SPDX-License-Identifier: MPL-2.0
#include "clash.h"

void sc_clash_defaults(sc_clash_cfg *cfg)
{
    cfg->arm_ticks = 96u; cfg->round_ticks = 16u * 96u; cfg->reload_ticks = 24u; cfg->call_cooldown = 24u;
    cfg->crew = SC_CLASH_CREW; cfg->max_reloads = 3u; cfg->chain = 0u; cfg->max_rounds = SC_CLASH_MAX_ROUNDS;
}

void sc_clash_reset(sc_clash *c)
{
    c->state = SC_CLASH_IDLE; c->side = c->round = c->reloads = c->cues = 0;
    c->t0 = c->lead = 0; c->wins[0] = c->wins[1] = c->draws = 0; c->rejected = 0; c->cap = c->over = 0;
    for (uint32_t i = 0; i < SC_CLASH_LOG; i++) c->log[i] = (sc_clash_step_log){0, 0, 0};
    c->nlog = 0;
}

void sc_clash_init(sc_clash *c, const sc_clash_cfg *cfg)
{
    if (cfg) c->cfg = *cfg; else sc_clash_defaults(&c->cfg);
    if (!c->cfg.crew) c->cfg.crew = 1u;
    sc_clash_reset(c);
}

static void go(sc_clash *c, uint8_t to, uint32_t tick)
{
    c->log[c->nlog++ % SC_CLASH_LOG] = (sc_clash_step_log){ tick, c->state, to };
    c->state = to; c->t0 = tick;
}

static uint32_t to_bar(const sc_clash *c, uint32_t end)   // chain: ticks from end to the next bar line (0 on one)
{
    return c->cfg.chain ? (SC_CLASH_BAR - end % SC_CLASH_BAR) % SC_CLASH_BAR : 0u;
}

static void arm(sc_clash *c, uint32_t tick)
{
    c->reloads = 0; go(c, SC_CLASH_ARMED, tick); c->lead = to_bar(c, tick + c->cfg.arm_ticks);
}

static void round_start(sc_clash *c, uint32_t tick)   // a fresh volley: the cue, PLAYING
{
    c->cues |= SC_CUE_ROUND_START; go(c, SC_CLASH_PLAYING, tick);
}

static int refuse(sc_clash *c) { c->rejected++; return 0; }
int sc_clash_refuse(sc_clash *c) { return refuse(c); }

int sc_clash_cmd(sc_clash *c, uint8_t cmd, uint8_t arg, uint32_t tick)
{
    sc_clash_step(c, tick);               // timed transitions first: commands see the state at their tick
    switch (cmd) {
    case SC_CLASH_START:
        if (c->state == SC_CLASH_CONT) return sc_clash_cmd(c, SC_CLASH_CONTINUE, 0, tick);   // (PLAY at the CONTINUE? prompt)
        if (c->state != SC_CLASH_IDLE && c->state != SC_CLASH_DONE) return refuse(c);
        c->side = c->round = 0; c->wins[0] = c->wins[1] = c->draws = 0; c->over = 0; c->cap = c->cfg.max_rounds;
        arm(c, tick); return 1;
    case SC_CLASH_CMD_RELOAD:
        if (c->state != SC_CLASH_PLAYING || c->reloads >= c->cfg.max_reloads) return refuse(c);
        c->reloads++; c->cues |= SC_CUE_RELOAD; go(c, SC_CLASH_RELOAD, tick);
        c->lead = to_bar(c, tick + c->cfg.reload_ticks); return 1;   // chain: the restart lands on a bar line
    case SC_CLASH_VERDICT:
        if (c->state != SC_CLASH_JUDGE || arg > SC_CLASH_SIDES) return refuse(c);
        if (arg < SC_CLASH_SIDES) c->wins[arg]++; else c->draws++;
        if (c->wins[0] >= c->cfg.crew) { c->over = 1; go(c, SC_CLASH_DONE, tick); }   // the crew all knocked out: side A's clash
        else if (c->cfg.max_rounds && c->round + 1u >= c->cap) go(c, SC_CLASH_CONT, tick);   // the cap: CONTINUE?
        else { if (c->round < 254u) c->round++; c->side ^= 1u; arm(c, tick); }   // a tie, a side's win: on (chain: a pair)
        return 1;
    case SC_CLASH_ABORT:
        if (c->state == SC_CLASH_IDLE) return refuse(c);
        c->cues = 0; c->over = 0; go(c, SC_CLASH_IDLE, tick); return 1;
    case SC_CLASH_CONTINUE:                 // max_rounds more, from the next round on (its side next), knock-outs kept
        if (c->state != SC_CLASH_CONT) return refuse(c);
        if (c->round < 254u) c->round++;
        c->cap = (uint8_t)(c->round + c->cfg.max_rounds < 254u ? c->round + c->cfg.max_rounds : 254u);
        c->side ^= 1u; arm(c, tick); return 1;
    case SC_CLASH_END:                      // not continued: the clash over, ended (DONE, not won)
        if (c->state != SC_CLASH_CONT) return refuse(c);
        c->over = 2; go(c, SC_CLASH_DONE, tick); return 1;
    case SC_CLASH_SETUP: {                  // the next clash's crew and songs; between clashes only
        const uint32_t crew = (arg & 3u) + 1u, songs = (arg >> 2 & 15u) + 1u;
        if ((c->state != SC_CLASH_IDLE && c->state != SC_CLASH_DONE) || crew > SC_CLASH_CREW
            || songs > SC_CLASH_SONGS_MAX || (arg >> 7)) return refuse(c);
        c->cfg.crew = (uint8_t)crew; c->cfg.max_rounds = (uint8_t)(2u * songs);
        c->cfg.next_each = (uint8_t)!!(arg & SC_CLASH_SETUP_MILITANT);   // MILITANT: 32-bar volleys, a song each
        c->cfg.round_ticks = (c->cfg.next_each ? 32u : 16u) * 96u;
        return 1;
    }
    default: return refuse(c);
    }
}

void sc_clash_step(sc_clash *c, uint32_t tick)
{
    for (int guard = 0; guard < 4; guard++) {   // bounded: each pass takes at most one timed transition
        uint32_t in = tick - c->t0;
        if (c->state == SC_CLASH_ARMED && in >= c->cfg.arm_ticks + c->lead) {   // a round start (a pull-up's is not)
            round_start(c, c->t0 + c->cfg.arm_ticks + c->lead);
        } else if (c->state == SC_CLASH_RELOAD && in >= c->cfg.reload_ticks + c->lead) {   // pulled up: it restarts
            c->cues |= SC_CUE_ROUND_START; go(c, SC_CLASH_PLAYING, c->t0 + c->cfg.reload_ticks + c->lead);
        } else if (c->state == SC_CLASH_PLAYING && in >= c->cfg.round_ticks) {
            const uint32_t end = c->t0 + c->cfg.round_ticks;
            c->cues |= SC_CUE_ROUND_END;
            if (c->cfg.chain && c->side == 0u) {   // Clash mode: side B's volley, now; judged after it
                if (c->round < 254u) c->round++;
                c->side = 1u; c->reloads = 0; round_start(c, end);
            } else go(c, SC_CLASH_JUDGE, end);
        } else return;
    }
}

uint8_t sc_clash_take_cues(sc_clash *c) { uint8_t q = c->cues; c->cues = 0; return q; }

int sc_clash_volley_due(const sc_clash *c, uint32_t tick)
{
    const uint32_t in = tick - c->t0;
    if (c->state == SC_CLASH_ARMED) return in >= c->cfg.arm_ticks + c->lead;
    return c->state == SC_CLASH_PLAYING && c->cfg.chain && c->side == 0u && in >= c->cfg.round_ticks;
}

static uint32_t fnv(uint32_t h, uint32_t v)
{
    for (int i = 0; i < 4; i++) { h ^= (v >> (8 * i)) & 0xFFu; h *= 16777619u; }
    return h;
}

uint32_t sc_clash_digest(const sc_clash *c)
{
    uint32_t h = 2166136261u;
    h = fnv(h, c->state); h = fnv(h, c->side); h = fnv(h, c->round); h = fnv(h, c->reloads);
    h = fnv(h, c->cues); h = fnv(h, c->t0);
    h = fnv(h, c->wins[0]); h = fnv(h, c->wins[1]); h = fnv(h, c->draws); h = fnv(h, c->rejected);
    h = fnv(h, c->nlog); h = fnv(h, c->cfg.chain); h = fnv(h, c->lead);
    h = fnv(h, c->cfg.crew); h = fnv(h, c->cfg.max_rounds); h = fnv(h, c->cfg.round_ticks);
    for (uint32_t i = 0; i < SC_CLASH_LOG; i++) { h = fnv(h, c->log[i].tick); h = fnv(h, c->log[i].from); h = fnv(h, c->log[i].to); }
    return h;
}
