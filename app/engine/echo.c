// SPDX-License-Identifier: MPL-2.0
#include "echo.h"

// 31-tap half-band (Kaiser 7.0), the odd taps' pairs from the centre out (Q15; the centre 0.5): sum 1 exactly.
static const int16_t hb[SC_ECHO_HB] = { 10281, -3051, 1442, -708, 321, -124, 35, -4 };
// The high cut's G = g / (1 + g), g = tan(pi fc / 22050), fc 2.5 kHz (slow) .. 7.5 kHz (fast) in 16 steps (Q15).
static const int16_t lp_tab[17] = { 8886, 9751, 10585, 11394, 12181, 12950, 13705, 14449, 15186, 15917, 16647,
                                    17377, 18112, 18853, 19605, 20370, 21152 };
#define HP85_G 392              // the low cut at 85 Hz (22.05 kHz)
#define MOTOR_A16 72            // 1 - exp(-16 / (0.33 s * 22050)): the motor's lag per 16 tape samples (Q15)
static const int16_t ratio[2][3] = { { 8192, 15647, 23593 }, { 8192, 16384, 24576 } };   // Q13: free, synced
static const int16_t inv_n[4] = { 0, 32767, 16384, 10923 };
static const uint8_t div_num[SC_ECHO_NSYNC] = { 0, 1, 1, 3, 1, 3, 2 }, div_den[SC_ECHO_NSYNC] = { 1, 4, 2, 4, 1, 2, 1 };

static int16_t sat16(int32_t v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }

int32_t sc_echo_head_q8(const sc_echo *e, uint32_t h, int32_t d1)
{
    return h ? sc_mul32_q15(d1 * 4, ratio[e->sync != SC_ECHO_FREE][h]) : d1;
}

static int32_t tau_target(const sc_echo *e)
{
    const int32_t lim = (int32_t)(e->line.mask - 4u) << 8;   // the longest head must fit the tape
    int32_t t;
    if (e->sync == SC_ECHO_FREE || !e->bpm_x100) {
        t = SC_ECHO_SLOW_Q8 - (int32_t)(((SC_ECHO_SLOW_Q8 - SC_ECHO_FAST_Q8) >> 7) * e->rate);
        if (sc_echo_head_q8(e, 2, t) > lim) t = sc_mul32_q15(lim, 11378);   // lim / 2.88
    } else {
        int32_t beat = (int32_t)((132300000u / e->bpm_x100) << 8);   // tape samples a beat (22050 * 60 * 100), Q8
        t = beat / div_den[e->sync] * div_num[e->sync];
        while (t > 256 && 3 * t > lim) t >>= 1;                      // too long for the tape: halved
    }
    return t < 256 ? 256 : t;
}

static void lp_update(sc_echo *e, int32_t d)                         // the high cut follows the speed
{
    int32_t r = (SC_ECHO_SLOW_Q8 - d) >> 4, span = (SC_ECHO_SLOW_Q8 - SC_ECHO_FAST_Q8) >> 4;
    r = r < 0 ? 0 : r > span ? span : r;
    int32_t q = r * 4096 / span, i = q >> 8, f = q & 255;
    e->lpG = i >= 16 ? lp_tab[16] : lp_tab[i] + (((lp_tab[i + 1] - lp_tab[i]) * f) >> 8);
}

static void rest(sc_echo *e)                                          // the filters' and half-bands' states to 0
{
    for (uint32_t i = 0; i < 64u; i++) e->x[i] = 0;
    for (uint32_t i = 0; i < 32u; i++) e->u[i] = 0;
    e->xw = e->uw = e->phase = 0; e->next = 0; e->hp_z = e->lp_z = 0;
    e->tau.y = e->d1 = e->tau_to; e->tau.err = 0;
    lp_update(e, e->d1);
}

int sc_echo_init(sc_echo *e, int16_t *buf, uint32_t len, uint32_t cap_bytes)
{
    if (len < 64u || !sc_delay_init(&e->line, buf, len, cap_bytes)) return 0;
    e->heads = 1u; e->sync = SC_ECHO_FREE; e->push = e->held = e->clearing = 0;
    e->rate = 64u; e->bpm_x100 = 12000u; e->send_set = 0; e->fb_set = SC_ECHO_FB_ONE / 2;
    sc_ramp_set(&e->send, 0); sc_ramp_set(&e->fb, e->fb_set); sc_ramp_set(&e->hold, 0);
    e->tau_to = tau_target(e); rest(e);
    e->clr = 0; e->quiet = 0; e->asleep = 1;                         // the tape is silent: nothing to do
    return 1;
}

void sc_echo_set_send(sc_echo *e, int16_t q15)
{
    e->send_set = (int16_t)sc_clamp32(q15, 0, SC_Q15_ONE);
    if (!e->push && e->send.target != e->send_set) sc_ramp_to(&e->send, e->send_set, SC_ECHO_RAMP);
}
void sc_echo_set_fb(sc_echo *e, int16_t q14)
{
    e->fb_set = (int16_t)sc_clamp32(q14, 0, SC_ECHO_FB_MAX);
    int16_t to = e->push && e->fb_set < SC_ECHO_FB_PUSH ? SC_ECHO_FB_PUSH : e->fb_set;
    if (e->fb.target != to) sc_ramp_to(&e->fb, to, SC_ECHO_XF);
}
void sc_echo_set_rate(sc_echo *e, uint8_t v) { e->rate = v & 127u; e->tau_to = tau_target(e); }
void sc_echo_set_heads(sc_echo *e, uint8_t mask) { e->heads = mask & 7u; }
void sc_echo_set_sync(sc_echo *e, uint8_t div) { e->sync = div < SC_ECHO_NSYNC ? div : SC_ECHO_FREE; e->tau_to = tau_target(e); }

void sc_echo_push(sc_echo *e, int on)
{
    on = on != 0;
    if (on == e->push) return;
    e->push = (uint8_t)on;
    sc_ramp_to(&e->send, on ? SC_Q15_ONE : e->send_set, SC_ECHO_RAMP);
    sc_ramp_to(&e->fb, on && e->fb_set < SC_ECHO_FB_PUSH ? SC_ECHO_FB_PUSH : e->fb_set, SC_ECHO_FB_GLIDE);
}
void sc_echo_hold(sc_echo *e, int on)
{
    on = on != 0;
    if (on == e->held) return;
    e->held = (uint8_t)on;
    sc_ramp_to(&e->hold, on ? SC_Q15_ONE : 0, SC_ECHO_XF);
}
void sc_echo_release(sc_echo *e) { sc_echo_push(e, 0); sc_echo_hold(e, 0); }

void sc_echo_panic(sc_echo *e)
{
    e->push = e->held = 0; e->send_set = e->fb_set = 0;
    sc_ramp_set(&e->send, 0); sc_ramp_set(&e->fb, 0); sc_ramp_set(&e->hold, 0);
    e->clearing = 1; e->clr = 0; e->asleep = 0;
}
uint32_t sc_echo_clear_samples(const sc_echo *e) { return (e->line.mask + SC_ECHO_CLEAR) / SC_ECHO_CLEAR + 32u; }

int sc_echo_cc(sc_echo *e, uint8_t cc, uint8_t v)
{
    if (cc == SC_CC_ECHO_SEND) sc_echo_set_send(e, (int16_t)(v * 258));
    else if (cc == SC_CC_ECHO_RATE) sc_echo_set_rate(e, v);
    else if (cc == SC_CC_ECHO_FB) sc_echo_set_fb(e, (int16_t)(v * SC_ECHO_FB_MAX / 127));
    else if (cc == SC_CC_ECHO_HEADS) sc_echo_set_heads(e, (uint8_t)(v >> 4));
    else if (cc == SC_CC_ECHO_PUSH) sc_echo_push(e, v >= 64u);
    else if (cc == SC_CC_ECHO_HOLD) sc_echo_hold(e, v >= 64u);
    else if (cc == SC_CC_ECHO_SYNC) sc_echo_set_sync(e, (uint8_t)(v < 16u ? SC_ECHO_FREE : 1u + (v - 16u) * 6u / 112u));
    else return 0;
    return 1;
}

static int16_t tap_q8(const sc_delay *l, int32_t d)                   // the tape d (Q8) samples back, read linearly
{
    uint32_t i = (uint32_t)(d >> 8);
    int32_t a = sc_delay_tap(l, i), b = sc_delay_tap(l, i + 1u);
    return (int16_t)(a + (((b - a) * (d & 255)) >> 8));
}

static int16_t tape_step(sc_echo *e, int32_t in)                       // one tape sample: the heads, the loop, the record
{
    const int32_t lim = (int32_t)(e->line.mask - 2u) << 8;
    int32_t sum = 0, dmax = 0; uint32_t n = 0;
    for (uint32_t h = 0; h < 3u; h++) {
        int32_t d = sc_echo_head_q8(e, h, e->d1);
        d = d < 256 ? 256 : d > lim ? lim : d;
        if (!h && !e->heads) dmax = d;                                    // no head on: HOLD loops head 1's length
        if (e->heads >> h & 1u) { sum += tap_q8(&e->line, d); n++; if (d > dmax) dmax = d; }
    }
    int32_t play = (sum * inv_n[n]) >> 15;
    int32_t x8 = sc_tpt1_hp(HP85_G, &e->hp_z, play * 256);                // 85 Hz low cut
    x8 -= sc_tpt1_hp(e->lpG, &e->lp_z, x8);                               // the speed's high cut (its low-pass)
    int16_t out = sat16((x8 + 128) >> 8);
    int32_t rec = sc_tanh16(in + ((out * (int32_t)sc_ramp_next(&e->fb)) >> 14));
    int16_t hg = sc_ramp_next(&e->hold);
    if (hg) {                                                             // HOLD: the record head copies the longest tap
        int32_t copy = sc_delay_tap(&e->line, (uint32_t)(dmax >> 8));
        rec = hg >= SC_Q15_ONE ? copy : rec + sc_mul32_q15(copy - rec, hg);
    }
    sc_delay_write(&e->line, (int16_t)rec);
    e->quiet = rec || out ? 0u : e->quiet + 1u;
    return out;
}

void sc_echo_process(sc_echo *e, const int16_t *dry, int16_t *wet, uint32_t n)
{
    if (e->clearing) {                                                    // a panic: the tape cleared, nothing out
        for (uint32_t k = 0; k < n * SC_ECHO_CLEAR && e->clr <= e->line.mask; k++) e->line.buf[e->clr++] = 0;
        if (e->clr > e->line.mask) { e->clearing = 0; e->quiet = e->line.mask + 1u; rest(e); e->asleep = 1; }
        for (uint32_t i = 0; i < n; i++) wet[i] = 0;
        return;
    }
    if (e->sync != SC_ECHO_FREE) e->tau_to = tau_target(e);              // the tempo may have moved
    if (e->asleep) {
        if (!e->send.target && sc_ramp_done(&e->send) && !e->push && !e->held) {
            e->tau.y = e->d1 = e->tau_to; lp_update(e, e->d1);
            for (uint32_t i = 0; i < n; i++) wet[i] = 0;
            return;
        }
        e->asleep = 0; e->quiet = 0;
    }
    const uint32_t nt = (n + e->phase) >> 1;                              // tape samples this block
    if (nt) {
        const int32_t from = e->d1, to = sc_lp1_step(&e->tau, e->tau_to, (int32_t)(MOTOR_A16 * nt + 8u) / 16);
        const int32_t step = (to - from) / (int32_t)nt;
        lp_update(e, to);
        uint32_t t = 0;
        for (uint32_t i = 0; i < n; i++) {
            int16_t in = sc_mul_q15(dry[i], sc_ramp_next(&e->send));
            e->x[e->xw] = e->x[e->xw + 32u] = in; e->xw = (uint8_t)((e->xw + 1u) & 31u);
            if (!e->phase) { wet[i] = e->next; e->phase = 1; continue; }
            const int16_t *p = &e->x[e->xw + 1u];                         // the last 31 inputs, oldest first
            int32_t acc = 16384 * p[15];
            for (uint32_t j = 0; j < SC_ECHO_HB; j++) acc += hb[j] * (p[14 - 2 * j] + p[16 + 2 * j]);
            e->d1 = ++t == nt ? to : e->d1 + step;
            int16_t y = tape_step(e, (acc + 16384) >> 15);
            e->u[e->uw] = e->u[e->uw + 16u] = y; e->uw = (uint8_t)((e->uw + 1u) & 15u);
            const int16_t *q = &e->u[e->uw];                              // the last 16 tape outputs, oldest first
            acc = 0;
            for (uint32_t j = 0; j < SC_ECHO_HB; j++) acc += hb[j] * (q[7 - j] + q[8 + j]);
            wet[i] = q[7]; e->next = sat16((acc + 8192) >> 14); e->phase = 0;
        }
    } else {
        for (uint32_t i = 0; i < n; i++) {                                // one input: the pair's first
            int16_t in = sc_mul_q15(dry[i], sc_ramp_next(&e->send));
            e->x[e->xw] = e->x[e->xw + 32u] = in; e->xw = (uint8_t)((e->xw + 1u) & 31u);
            wet[i] = e->next; e->phase = 1;
        }
    }
    if (!e->send.target && sc_ramp_done(&e->send) && !e->push && !e->held && sc_ramp_done(&e->hold)
        && e->quiet > e->line.mask + 64u) { rest(e); e->asleep = 1; }    // silent long enough: asleep (exact zeros)
}
