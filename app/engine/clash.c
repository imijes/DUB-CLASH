// SPDX-License-Identifier: MPL-2.0
#include "clash.h"

void sc_clash_defaults(sc_clash_cfg *cfg)
{
    cfg->arm_ticks = 96u; cfg->round_ticks = 16u * 96u; cfg->reload_ticks = 24u; cfg->stamp_cooldown = 24u;
    cfg->rounds = 4u; cfg->max_reloads = 3u; cfg->max_stamps = 4u; cfg->stamp_idx = 0u; cfg->stamp_vel = 127u;
}

void sc_clash_reset(sc_clash *c)
{
    c->state = SC_CLASH_IDLE; c->side = c->round = c->reloads = c->stamps = c->cues = 0;
    c->t0 = c->last_stamp = 0; c->wins[0] = c->wins[1] = c->draws = 0; c->rejected = c->no_slot = 0;
    for (uint32_t i = 0; i < SC_CLASH_LOG; i++) c->log[i] = (sc_clash_step_log){0, 0, 0};
    c->nlog = 0;
}

void sc_clash_init(sc_clash *c, const sc_clash_cfg *cfg)
{
    if (cfg) c->cfg = *cfg; else sc_clash_defaults(&c->cfg);
    if (!c->cfg.rounds) c->cfg.rounds = 1u;
    sc_clash_reset(c);
}

static void go(sc_clash *c, uint8_t to, uint32_t tick)
{
    c->log[c->nlog++ % SC_CLASH_LOG] = (sc_clash_step_log){ tick, c->state, to };
    c->state = to; c->t0 = tick;
}

static void arm(sc_clash *c, uint32_t tick) { c->reloads = c->stamps = 0; go(c, SC_CLASH_ARMED, tick); }

static int refuse(sc_clash *c) { c->rejected++; return 0; }

int sc_clash_stamp(sc_clash *c, int slot_ok, uint32_t tick)
{
    sc_clash_step(c, tick);
    if (c->state != SC_CLASH_PLAYING || c->stamps >= c->cfg.max_stamps
        || (c->stamps && tick - c->last_stamp < c->cfg.stamp_cooldown)) return refuse(c);
    if (!slot_ok) { c->no_slot++; return refuse(c); }
    c->stamps++; c->last_stamp = tick; c->cues |= SC_CUE_STAMP; return 1;
}

int sc_clash_cmd(sc_clash *c, uint8_t cmd, uint8_t arg, uint32_t tick)
{
    sc_clash_step(c, tick);               // timed transitions first: commands see the state at their tick
    switch (cmd) {
    case SC_CLASH_START:
        if (c->state != SC_CLASH_IDLE && c->state != SC_CLASH_DONE) return refuse(c);
        c->side = c->round = 0; c->wins[0] = c->wins[1] = c->draws = 0;
        arm(c, tick); return 1;
    case SC_CLASH_CMD_RELOAD:
        if (c->state != SC_CLASH_PLAYING || c->reloads >= c->cfg.max_reloads) return refuse(c);
        c->reloads++; c->cues |= SC_CUE_RELOAD; go(c, SC_CLASH_RELOAD, tick); return 1;
    case SC_CLASH_STAMP: return sc_clash_stamp(c, 1, tick);
    case SC_CLASH_VERDICT:
        if (c->state != SC_CLASH_JUDGE || arg > SC_CLASH_SIDES) return refuse(c);
        if (arg < SC_CLASH_SIDES) c->wins[arg]++; else c->draws++;
        if (++c->round >= c->cfg.rounds) go(c, SC_CLASH_DONE, tick);
        else { c->side ^= 1u; arm(c, tick); }
        return 1;
    case SC_CLASH_ABORT:
        if (c->state == SC_CLASH_IDLE) return refuse(c);
        c->cues = 0; go(c, SC_CLASH_IDLE, tick); return 1;
    default: return refuse(c);
    }
}

void sc_clash_step(sc_clash *c, uint32_t tick)
{
    for (int guard = 0; guard < 4; guard++) {   // bounded: each pass takes at most one timed transition
        uint32_t in = tick - c->t0;
        if (c->state == SC_CLASH_ARMED && in >= c->cfg.arm_ticks) {
            c->cues |= SC_CUE_ROUND_START; go(c, SC_CLASH_PLAYING, c->t0 + c->cfg.arm_ticks);
        } else if (c->state == SC_CLASH_RELOAD && in >= c->cfg.reload_ticks) {   // pulled up: the round restarts
            c->cues |= SC_CUE_ROUND_START; go(c, SC_CLASH_PLAYING, c->t0 + c->cfg.reload_ticks);
        } else if (c->state == SC_CLASH_PLAYING && in >= c->cfg.round_ticks) {
            c->cues |= SC_CUE_ROUND_END; go(c, SC_CLASH_JUDGE, c->t0 + c->cfg.round_ticks);
        } else return;
    }
}

uint8_t sc_clash_take_cues(sc_clash *c) { uint8_t q = c->cues; c->cues = 0; return q; }

static uint32_t fnv(uint32_t h, uint32_t v)
{
    for (int i = 0; i < 4; i++) { h ^= (v >> (8 * i)) & 0xFFu; h *= 16777619u; }
    return h;
}

uint32_t sc_clash_digest(const sc_clash *c)
{
    uint32_t h = 2166136261u;
    h = fnv(h, c->state); h = fnv(h, c->side); h = fnv(h, c->round); h = fnv(h, c->reloads);
    h = fnv(h, c->stamps); h = fnv(h, c->cues); h = fnv(h, c->t0); h = fnv(h, c->last_stamp);
    h = fnv(h, c->wins[0]); h = fnv(h, c->wins[1]); h = fnv(h, c->draws); h = fnv(h, c->rejected); h = fnv(h, c->no_slot);
    h = fnv(h, c->nlog);
    for (uint32_t i = 0; i < SC_CLASH_LOG; i++) { h = fnv(h, c->log[i].tick); h = fnv(h, c->log[i].from); h = fnv(h, c->log[i].to); }
    return h;
}
