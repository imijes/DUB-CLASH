// SPDX-License-Identifier: MPL-2.0
// The reverb: Bass Something 2's MIX REVERB (bs2_fx.c's room and app.c's dr_apply, MPL-2.0, its own author's),
// ported 1:1 onto a struct (reverb.h).
#include "reverb.h"
#include "hot.h"

#define FS 44100.0f
#define RT_ROOM 0.45f                 // the room's reverberation time (-60 dB), s
#define DAMP_ROOM 0.85f               // its walls' damping
#define IN_ROOM 0.06f                 // its input low pass, a one-pole's step
#define WET 0.6f                      // its level out
#define HL(l) (((l) + 1u) / 2u | 1u)  // a ring's length at the room's half rate
static const uint16_t RV_RL[SC_RV_NTYPE][SC_RV_NRL + SC_RV_NAP] = {   // lines, all-passes; each type's within SC_RV_BUF
    {1031, 1327, 1523, 1801, 142, 107, 379, 277},   // ROOM
    {1117, 1301, 1559, 1747, 211, 157, 293, 199},   // PLATE
    {1259, 1451, 1621, 1831, 97, 113, 131, 79},     // HALL
    {1201, 1409, 1597, 1789, 113, 79, 197, 191},    // CHAMBER
    {557, 683, 797, 911, 127, 97, 233, 181},        // GATED
    {557, 683, 797, 911, 127, 97, 233, 181}};       // (SPRING: the tank on the lines, no rings)
static const float RV_GAIN[SC_RV_NTYPE] = {1.0f, 1.0f, 0.85f, 0.42f, 0.2f, 1.0f};   // each type's level, to the room's

// the knobs to the engine (dr_apply), then to its half rate (fx_room_cfg): the setters', between FX jobs
static void apply(sc_reverb *r)
{
    const uint32_t t = r->sel;
    float x[3], u[3];
    for (uint32_t i = 0; i < 3u; i++)
        x[i] = fm_exp2f(((float)r->par[i] - 64.0f) / 32.0f), u[i] = (float)r->par[i] * (1.0f / 127.0f);   // x0.25 .. x4; 0 .. 1
    const float u4 = (float)r->par[3] * (1.0f / 127.0f);   // K4 (0: as modelled): PRE-DELAY, MOD DEPTH or DWELL
    const float pre_ms = 100.0f * u[2] * u[2], pre4_ms = 100.0f * u4 * u4, gate_ms = 60.0f + 540.0f * u[0];
    sc_rv_cfg c = {t, 1.0f, 0.3f, 0.25f, WET * (float)r->level / 64.0f * RV_GAIN[t], 0.6f, 1.0f, 0.0f, 0.0f, 0u, 0u};
    switch (t) {
    case SC_RV_ROOM:
        c.rt = x[0] * RT_ROOM, c.damp = fm_minf((1.0f - DAMP_ROOM) * x[1], 1.0f), c.in_k = IN_ROOM * x[2];
        c.pre = (uint32_t)(pre4_ms * (FS / 1000.0f));
        break;
    case SC_RV_PLATE:                 // bright, dense, swept; DAMPING up: darker
        c.rt = x[0] * 1.8f, c.damp = fm_minf(0.5f / x[1], 1.0f), c.in_k = 0.5f, c.ap = 0.72f, c.mdep = 6.0f * (1.0f + 2.0f * u4);
        c.pre = (uint32_t)(pre_ms * (FS / 1000.0f));
        break;
    case SC_RV_HALL:
        c.rt = x[0] * 3.0f, c.size = 0.5f + 0.5f * u[1], c.damp = 0.3f, c.in_k = 0.25f, c.ap = 0.65f, c.mdep = 12.0f * (1.0f + 2.0f * u4);
        c.pre = (uint32_t)(pre_ms * (FS / 1000.0f));
        break;
    case SC_RV_CHAMBER:
        c.rt = x[0] * 1.2f, c.damp = fm_minf(0.2f * x[1], 1.0f), c.in_k = 0.15f, c.ap = 0.55f, c.early = u[2];
        c.pre = (uint32_t)(pre4_ms * (FS / 1000.0f));
        break;
    case SC_RV_SPRING: {              // the RE-201 tank, voiced: RT60 from DECAY (its loop's gain at 1 kHz), TONE, dispersion
        const float rt = sc_tank_rt_of(r->par[0]);
        c.rt = rt;                    // (its sleep: twice this)
        sc_tank_voice(&r->tank, sc_tank_a_of(r->par[2]), sc_tank_g_of(rt), fm_clampf(SC_TANK_TONE_HZ * x[1], 800.0f, 4000.0f));
        r->dwell = 1.0f + 3.0f * u4;  // K4 DWELL: the tank driven up to +12 dB
        break;
    }
    default:                          // GATED: a long dense tail, cut
        c.rt = 2.5f, c.damp = fm_minf(0.3f * x[1], 1.0f), c.in_k = 0.4f, c.ap = 0.4f + 0.35f * u[2];
        c.glen = (uint32_t)(gate_ms * (FS / 1000.0f));
        c.pre = (uint32_t)(pre4_ms * (FS / 1000.0f));
        break;
    }
    c.pre = c.pre > 2u * SC_RV_PRE_N ? 2u * SC_RV_PRE_N : c.pre;
    r->c = c;                         // at half the rate: counts halved, one-poles' steps taken twice
    r->c.pre = c.pre / 2u, r->c.glen = c.glen / 2u, r->c.mdep = c.mdep * 0.5f;
    r->c.damp = 1.0f - (1.0f - c.damp) * (1.0f - c.damp);
    r->c.in_k = 1.0f - (1.0f - c.in_k) * (1.0f - c.in_k);
    if (c.rt != r->rt_at || c.size != r->size_at || c.type != r->type) {   // -60 dB in rt at the lengths it will have
        for (uint32_t i = 0; i < SC_RV_NRL; i++)
            r->g[i] = fm_exp2f(-3.0f * 3.321928f * (float)RV_RL[t][i] * c.size / (c.rt * FS));
        r->rt_at = c.rt;
        const int asleep = r->idle >= r->idle_n;
        r->idle_n = (uint32_t)(2.0f * c.rt * FS) + c.pre;
        if (asleep) r->idle = r->idle_n;
    }
}

void sc_reverb_init(sc_reverb *r)
{
    *r = (sc_reverb){0};
    r->type = SC_RV_NTYPE; r->sel = SC_RV_ROOM; r->par[0] = r->par[1] = r->par[2] = r->level = 64u; r->dwell = 1.0f;
    sc_ramp_set(&r->send, 0); sc_ramp_set(&r->out, SC_Q15_ONE);
    sc_tank_init(&r->tank, 0);
    sc_sbp_set(&r->bp, 64, 0);
    apply(r);
    r->idle = r->idle_n;
}
static void clear(sc_reverb *r)
{
    if (r->buf) for (uint32_t i = 0; i < SC_RV_BUF; i++) r->buf[i] = 0.0f;
    if (r->pre) for (uint32_t i = 0; i < SC_RV_PRE_N; i++) r->pre[i] = 0;
    for (uint32_t i = 0; i < SC_RV_NRL; i++) r->lp[i] = 0.0f;
    r->in = r->x0 = r->y0 = r->gate = r->gs = 0.0f; r->ghold = r->pre_i = r->odd = 0;
    SC_FAR(sc_tank_clear)(&r->tank);
    sc_sbp_rest(&r->bp);
    r->idle = r->idle_n;
}
int sc_reverb_attach(sc_reverb *r, float *buf, int16_t *pre)
{
    if (r->buf || !buf || !pre) return 0;
    r->buf = buf; r->pre = pre; r->type = SC_RV_NTYPE;   // laid out (and cleared) at the next job
    clear(r);
    return 1;
}
void sc_reverb_set_send(sc_reverb *r, int16_t q15)
{
    r->send_set = (int16_t)sc_clamp32(q15, 0, SC_Q15_ONE);
    if (!r->thrown && r->send.target != r->send_set) sc_ramp_to(&r->send, r->send_set, SC_RV_RAMP);
}
void sc_reverb_throw(sc_reverb *r, int on)
{
    on = on != 0;
    if (on == r->thrown) return;
    r->thrown = (uint8_t)on;
    sc_ramp_to(&r->send, on ? SC_Q15_ONE : r->send_set, SC_RV_RAMP);
}
void sc_reverb_kill(sc_reverb *r)
{
    if (!r->buf || r->killing) return;
    if (r->idle >= r->idle_n) { clear(r); return; }   // asleep: nothing to fade
    r->killing = 1; sc_ramp_to(&r->out, 0, SC_RV_RAMP);
}
void sc_reverb_set(sc_reverb *r, uint32_t i, uint8_t v) { if (i < 4u) { r->par[i] = v & 127u; apply(r); } }
void sc_reverb_set_type(sc_reverb *r, uint8_t type) { r->sel = type < SC_RV_NTYPE ? type : SC_RV_ROOM; apply(r); }
void sc_reverb_panic(sc_reverb *r)
{
    r->send_set = 0; r->thrown = r->killing = 0; sc_ramp_set(&r->send, 0); sc_ramp_set(&r->out, SC_Q15_ONE); clear(r);
}
int sc_reverb_cc(sc_reverb *r, uint8_t cc, uint8_t v)
{
    if (cc == SC_CC_REVERB_SEND) sc_reverb_set_send(r, (int16_t)(v * 258));
    else if (cc == SC_CC_REVERB_BPQ) sc_sbp_set(&r->bp, r->bp.f, v);
    else if (cc == SC_CC_REVERB_BPF) sc_sbp_set(&r->bp, v, r->bp.r);
    else if (cc == SC_CC_REVERB_DECAY) sc_reverb_set(r, 0, v);
    else if (cc == SC_CC_REVERB_TONE) sc_reverb_set(r, 1, v);
    else if (cc == SC_CC_REVERB_K3) sc_reverb_set(r, 2, v);
    else if (cc == SC_CC_REVERB_K4) sc_reverb_set(r, 3, v);
    else if (cc == SC_CC_REVERB_LEVEL) { r->level = v & 127u; apply(r); }
    else if (cc == SC_CC_REVERB_THROW) sc_reverb_throw(r, v >= 64u);
    else if (cc == SC_CC_REVERB_KILL) { if (v >= 64u) sc_reverb_kill(r); }
    else if (cc == SC_CC_REVERB_TYPE) sc_reverb_set_type(r, (uint8_t)((v & 127u) * SC_RV_NTYPE >> 7));
    else return 0;
    return 1;
}

// the type's lines laid out (cleared on a new type) and its size: the FX job's
SC_HOT static void lay(sc_reverb *r)
{
    const uint32_t t = r->c.type < SC_RV_NTYPE ? r->c.type : SC_RV_ROOM;
    uint32_t at = 0;
    if (t != r->type) {               // (the pre-delay and the pair too: nothing of the old type smears in)
        for (uint32_t i = 0; i < SC_RV_BUF; i++) r->buf[i] = 0.0f;
        for (uint32_t i = 0; i < SC_RV_PRE_N; i++) r->pre[i] = 0;
        for (uint32_t i = 0; i < SC_RV_NRL; i++) r->lp[i] = 0.0f;
        r->in = r->x0 = r->y0 = 0.0f; r->pre_i = 0;
    }
    if (t == SC_RV_SPRING) { r->tank.l = r->buf; sc_tank_clear(&r->tank); r->type = t; r->size_at = r->c.size; return; }
    for (uint32_t i = 0; i < SC_RV_NRL + SC_RV_NAP; i++) {
        uint32_t len = RV_RL[t][i];
        if (i < SC_RV_NRL) len = (uint32_t)((float)len * r->c.size);
        len = HL(len);
        len = len < 16u ? 16u : len;
        r->ring[i].at = (uint16_t)at, r->ring[i].len = (uint16_t)len;
        if (t != r->type || r->ring[i].i >= len) r->ring[i].i = 0;
        at += HL(RV_RL[t][i]);
    }
    r->type = t, r->size_at = r->c.size;
}
SC_AI float *ring_at(sc_reverb *r, sc_rv_ring *g) { return &r->buf[g->at + g->i]; }
SC_AI void ring_on(sc_rv_ring *g) { g->i = (uint16_t)(g->i + 1u >= g->len ? 0u : g->i + 1u); }
SC_AI float ring_sw(sc_reverb *r, sc_rv_ring *g, float d)   // swept: d samples newer than its oldest, between two
{
    const uint32_t o = (uint32_t)d;
    const float f = d - (float)o;
    uint32_t a = g->i + o, b;
    a = a >= g->len ? a - g->len : a;
    b = a + 1u >= g->len ? 0u : a + 1u;
    return r->buf[g->at + a] + f * (r->buf[g->at + b] - r->buf[g->at + a]);
}
// the reverb's next sample at its half rate, from x
SC_HOT static float room_next(sc_reverb *r, float x)
{
    const sc_rv_cfg *c = &r->c;
    float y[SC_RV_NRL], h0, h1, h2, h3, out = 0.0f, e = 0.0f;
    if (c->glen) {                    // the gate: a hit (well over the input's slow level) holds it open its LENGTH
        const float a = fm_fabsf(x);
        r->gs += (a - r->gs) * 0.001f;
        if (a > 3.0f * r->gs + 2000.0f) r->ghold = c->glen;
        const float aim = r->ghold ? 1.0f : 0.0f;
        r->gate += (aim - r->gate) * (aim > r->gate ? 0.1f : 0.008f);
        r->ghold -= r->ghold ? 1u : 0u;
    }
    if (c->pre) {                     // the pre-delay (16-bit: 64 units a step)
        int16_t *p = &r->pre[r->pre_i < c->pre ? r->pre_i : 0u];
        const float d = (float)*p * 64.0f, q = fm_clampf(x * (1.0f / 64.0f), -32767.0f, 32767.0f);
        *p = (int16_t)q;
        r->pre_i = r->pre_i + 1u >= c->pre ? 0u : r->pre_i + 1u;
        x = d;
    }
    x = r->in += (x - r->in) * c->in_k;
    for (uint32_t k = SC_RV_NRL; k < SC_RV_NRL + SC_RV_NAP; k++) {   // the all-passes (its diffusion)
        float *p = ring_at(r, &r->ring[k]), t = *p;
        *p = x + c->ap * t;
        x = t - c->ap * *p;
        ring_on(&r->ring[k]);
    }
    if (c->early > 0.0f) e = c->early * 0.06f * x;   // the chamber's early reflections: the smeared hit itself
    if (c->mdep > 0.0f) {             // the plate's and the hall's sweep: two lines read a little newer, a triangle's
        r->mph += 1.0f / FS;
        r->mph -= r->mph >= 1.0f ? 1.0f : 0.0f;
        const float t1 = r->mph < 0.5f ? 2.0f * r->mph : 2.0f - 2.0f * r->mph, t2 = 1.0f - t1;
        y[0] = *ring_at(r, &r->ring[0]);
        y[1] = ring_sw(r, &r->ring[1], c->mdep * t1);
        y[2] = *ring_at(r, &r->ring[2]);
        y[3] = ring_sw(r, &r->ring[3], c->mdep * t2);
    } else
        for (uint32_t k = 0; k < SC_RV_NRL; k++) y[k] = *ring_at(r, &r->ring[k]);
    for (uint32_t k = 0; k < SC_RV_NRL; k++) {   // the lines' outputs, through the walls
        out += y[k];
        r->lp[k] += (y[k] - r->lp[k]) * c->damp;
    }
    h0 = r->lp[0] + r->lp[1], h1 = r->lp[0] - r->lp[1];   // the Hadamard mix (a half: it keeps the energy)
    h2 = r->lp[2] + r->lp[3], h3 = r->lp[2] - r->lp[3];
    y[0] = h0 + h2, y[1] = h1 + h3, y[2] = h0 - h2, y[3] = h1 - h3;
    for (uint32_t k = 0; k < SC_RV_NRL; k++) {
        *ring_at(r, &r->ring[k]) = x + 0.5f * y[k] * r->g[k];
        ring_on(&r->ring[k]);
    }
    out = (out + e) * (0.25f * c->wet);
    return c->glen ? out * r->gate : out;
}

SC_HOT void sc_reverb_process(sc_reverb *r, const int16_t *dry, int16_t *io, uint32_t n)
{
    if (!r->buf) return;
    if (r->c.type != r->type || r->c.size != r->size_at) lay(r);
    sc_bq_flush(&r->bp.q);            // (the band-pass's state: no denormals)
    if (r->type == SC_RV_SPRING) {    // the second spring: int16 units, the tank at REVERB VOLUME 64's level
        if (r->idle >= r->idle_n && !r->send.target && sc_ramp_done(&r->send) && !r->killing) return;
        const float k = 0.25f * SC_TANK_GAIN * r->c.wet / WET * (1.0f / 32768.0f);
        for (uint32_t i = 0; i < n; i++) {
            const int16_t s = sc_mul_q15(dry[i], sc_ramp_next(&r->send));
            if (s) r->idle = 0; else if (r->idle < r->idle_n) r->idle++;
            if (r->idle >= r->idle_n) continue;
            io[i] = sc_f16((float)io[i] + sc_tank_next(&r->tank, sc_sbp_tick(&r->bp, (float)s) * r->dwell) * k * (float)sc_ramp_next(&r->out));
        }
        if (r->killing && (sc_ramp_done(&r->out) || r->idle >= r->idle_n)) { sc_tank_clear(&r->tank); r->killing = 0; sc_ramp_set(&r->out, SC_Q15_ONE); }
        return;
    }
    if (r->idle >= r->idle_n && !r->send.target && sc_ramp_done(&r->send) && !r->killing) return;   // asleep: adds exact zeros
    for (uint32_t i = 0; i < n; i++) {
        const int16_t s = sc_mul_q15(dry[i], sc_ramp_next(&r->send));
        if (s) r->idle = 0; else if (r->idle < r->idle_n) r->idle++;
        if (r->idle >= r->idle_n) continue;
        const float x = sc_sbp_tick(&r->bp, (float)s * 64.0f);
        float o;
        if ((r->odd ^= 1u) != 0u) r->x0 = x, o = r->y0;
        else { const float y = room_next(r, 0.5f * (r->x0 + x)); o = 0.5f * (r->y0 + y), r->y0 = y; }
        io[i] = sc_f16((float)io[i] + o * (float)sc_ramp_next(&r->out) * (1.0f / (64.0f * 32768.0f)));
    }
    if (r->killing && (sc_ramp_done(&r->out) || r->idle >= r->idle_n)) {   // KILL TAIL: faded out; the lines cleared, the output open again
        for (uint32_t i = 0; i < SC_RV_BUF; i++) r->buf[i] = 0.0f;
        for (uint32_t i = 0; i < SC_RV_PRE_N; i++) r->pre[i] = 0;
        for (uint32_t i = 0; i < SC_RV_NRL; i++) r->lp[i] = 0.0f;
        r->in = r->x0 = r->y0 = r->gate = 0.0f; r->ghold = 0;
        r->killing = 0; sc_ramp_set(&r->out, SC_Q15_ONE);
    }
}
