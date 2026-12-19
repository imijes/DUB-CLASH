// SPDX-License-Identifier: MPL-2.0
#include "clash.h"

void sc_clash_defaults(sc_clash_cfg *cfg)
{
    cfg->arm_ticks = 96u; cfg->round_ticks = 16u * 96u; cfg->reload_ticks = 24u; cfg->stamp_cooldown = 24u;
    cfg->rounds = 4u; cfg->max_reloads = 3u; cfg->max_stamps = 4u; cfg->stamp_idx = 0u; cfg->stamp_vel = 127u;
    cfg->riddim = SC_CLASH_NO_RIDDIM; cfg->repeat_pen = 1u;
    sc_clash_tag(cfg, 0, "A"); sc_clash_tag(cfg, 1, "B");
}

void sc_clash_tag(sc_clash_cfg *cfg, uint8_t side, const char *s)
{
    char *o = cfg->tag[side & 1u]; uint32_t n = 0;
    while (s && *s && n < SC_CLASH_TAG - 1u) { char ch = *s++; if (ch > ' ' && ch < 0x7F) o[n++] = ch; }
    o[n] = 0;
}

uint32_t sc_clash_tag_edit(sc_clash_cfg *cfg, uint8_t side, uint8_t pos, int delta)
{
    static const char AB[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";   // index 0 is end-of-tag, then AB[i - 1]
    const int n = (int)sizeof AB;            // 37: end + 36 chars
    char *o = cfg->tag[side & 1u]; uint32_t len = 0; int cur = 0;
    while (o[len]) len++;
    if (pos > len) pos = (uint8_t)len;
    if (pos >= SC_CLASH_TAG - 1u) pos = SC_CLASH_TAG - 2u;
    if (o[pos]) { char ch = o[pos] >= 'a' && o[pos] <= 'z' ? (char)(o[pos] - 32) : o[pos];
                  for (cur = 1; cur < n && AB[cur - 1] != ch; cur++) {}
                  if (cur == n) cur = 1; }
    cur = ((cur + delta % n) % n + n) % n;
    if (!cur && !pos) cur = delta < 0 ? n - 1 : 1;   // never empty
    if (!cur) { o[pos] = 0; return pos; }
    o[pos] = AB[cur - 1];
    if (pos == len) o[pos + 1u] = 0;
    return len > pos + 1u ? len : pos + 1u;
}

int sc_clash_can_select(const sc_clash *c) { return c->state == SC_CLASH_IDLE || c->state == SC_CLASH_JUDGE || c->state == SC_CLASH_DONE; }

static void mask_clear(uint32_t *m) { for (uint32_t i = 0; i < SC_CLASH_MASK_WORDS; i++) m[i] = 0; }
static int  mask_take(uint32_t *m, uint8_t i) { uint32_t b = 1u << (i & 31u), had = m[i >> 5] & b; m[i >> 5] |= b; return had != 0; }
static int  mask_has(const uint32_t *m, uint8_t i) { return (m[i >> 5] >> (i & 31u)) & 1u; }

static void fresh(sc_clash *c)    // a new clash: no riddim played, no plates stamped, no penalties
{
    mask_clear(c->played); mask_clear(c->plates[0]); mask_clear(c->plates[1]);
    c->repeats = c->pen[0] = c->pen[1] = 0; c->ndub = 0; c->dub = (sc_clash_dub){0, 0, 0, 0, 0, 0};
}

void sc_clash_reset(sc_clash *c)
{
    c->state = SC_CLASH_IDLE; c->side = c->round = c->reloads = c->stamps = c->cues = 0;
    c->t0 = c->last_stamp = 0; c->wins[0] = c->wins[1] = c->draws = 0; c->rejected = c->no_slot = 0;
    for (uint32_t i = 0; i < SC_CLASH_LOG; i++) c->log[i] = (sc_clash_step_log){0, 0, 0};
    c->nlog = 0;
    fresh(c);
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
int sc_clash_refuse(sc_clash *c) { return refuse(c); }

int sc_clash_stamp(sc_clash *c, int slot_ok, uint32_t tick)
{
    sc_clash_step(c, tick);
    if (c->state != SC_CLASH_PLAYING || c->stamps >= c->cfg.max_stamps
        || (c->stamps && tick - c->last_stamp < c->cfg.stamp_cooldown)) return refuse(c);
    if (!slot_ok) { c->no_slot++; return refuse(c); }
    c->stamps++; c->last_stamp = tick; c->cues |= SC_CUE_STAMP;
    uint8_t slot = c->cfg.stamp_idx;
    c->dub = (sc_clash_dub){ tick, c->round, c->side, c->cfg.riddim, slot, (uint8_t)!mask_has(c->plates[c->side ^ 1u], slot) };
    mask_take(c->plates[c->side], slot); c->ndub++;
    return 1;
}

int sc_clash_cmd(sc_clash *c, uint8_t cmd, uint8_t arg, uint32_t tick)
{
    sc_clash_step(c, tick);               // timed transitions first: commands see the state at their tick
    switch (cmd) {
    case SC_CLASH_START:
        if (c->state != SC_CLASH_IDLE && c->state != SC_CLASH_DONE) return refuse(c);
        c->side = c->round = 0; c->wins[0] = c->wins[1] = c->draws = 0; fresh(c);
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
        if (c->state == SC_CLASH_ARMED && in >= c->cfg.arm_ticks) {   // a round start (a pull-up restart is not)
            if (c->cfg.riddim != SC_CLASH_NO_RIDDIM && mask_take(c->played, c->cfg.riddim)) {
                if (c->repeats < 255u) c->repeats++;
                c->pen[c->side] = (uint8_t)(c->pen[c->side] + c->cfg.repeat_pen < 255u ? c->pen[c->side] + c->cfg.repeat_pen : 255u);
            }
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
    for (uint32_t i = 0; i < SC_CLASH_MASK_WORDS; i++) { h = fnv(h, c->played[i]); h = fnv(h, c->plates[0][i]); h = fnv(h, c->plates[1][i]); }
    h = fnv(h, c->repeats); h = fnv(h, c->pen[0]); h = fnv(h, c->pen[1]); h = fnv(h, c->ndub); h = fnv(h, c->dub.tick);
    h = fnv(h, (uint32_t)c->dub.round | (uint32_t)c->dub.side << 8 | (uint32_t)c->dub.riddim << 16 | (uint32_t)c->dub.slot << 24);
    h = fnv(h, c->dub.excl); h = fnv(h, c->cfg.riddim);
    for (uint32_t i = 0; i < SC_CLASH_LOG; i++) { h = fnv(h, c->log[i].tick); h = fnv(h, c->log[i].from); h = fnv(h, c->log[i].to); }
    return h;
}
