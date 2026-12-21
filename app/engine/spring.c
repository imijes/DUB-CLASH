// SPDX-License-Identifier: MPL-2.0
#include "spring.h"
#include "hot.h"

typedef struct {
    uint16_t d[SC_SPRING_N];       // the springs' delays (tape samples)
    int16_t  a, damp, tone, hp;    // all-pass a (Q15), damping sc_lp1 a (Q15), tone and low cut TPT G (Q15)
    int16_t  g[SC_SPRING_N][17];   // loop gain per DECAY / 8: 10^(-3 (d + 1) / (RT60 22050)), RT60 0.4 * 8.75^(k / 16) s
} spring_set;

// Computed from closed forms (tan / exp at 22.05 kHz), rounded to Q15.
static const spring_set SETS[SC_SPRING_NSET] = {
    { { 997, 863, 733 }, 22938, 24885, 9717, 551, {                           // DARK: a 0.70, 5 kHz, 2.8 kHz, 120 Hz
      { 14996, 16558, 18055, 19472, 20800, 22034, 23171, 24211, 25158, 26015, 26788, 27481, 28100, 28653, 29145, 29581, 29967 },
      { 16656, 18147, 19559, 20881, 22109, 23240, 24274, 25215, 26067, 26834, 27522, 28138, 28686, 29174, 29607, 29990, 30328 },
      { 18441, 19835, 21138, 22346, 23457, 24473, 25395, 26229, 26980, 27653, 28254, 28790, 29266, 29688, 30062, 30392, 30683 } } },
    { { 709, 617, 541 }, 18022, 29415, 15186, 908, {                          // BRIGHT: a 0.55, 8 kHz, 5 kHz, 200 Hz
      { 18791, 20163, 21443, 22628, 23715, 24707, 25608, 26421, 27152, 27806, 28391, 28912, 29374, 29784, 30147, 30467, 30749 },
      { 20194, 21472, 22654, 23740, 24730, 25628, 26439, 27168, 27821, 28404, 28923, 29385, 29793, 30155, 30474, 30756, 31004 },
      { 21433, 22618, 23706, 24699, 25600, 26414, 27146, 27801, 28387, 28908, 29371, 29781, 30144, 30465, 30747, 30996, 31215 } } },
};

SC_AI int32_t mag(int32_t v) { return v < 0 ? -v : v; }

SC_HOT static void gains(sc_spring *s)
{
    const uint32_t k = s->decay >> 3, f = s->decay & 7u;
    for (uint32_t i = 0; i < SC_SPRING_N; i++) {
        const int16_t *t = SETS[s->set].g[i];
        s->g[i] = (int16_t)(t[k] + (((t[k + 1] - t[k]) * (int32_t)f) >> 3));
    }
}

SC_HOT static void clear_tank(sc_spring *s)                 // every line, all-pass, filter and half-band state to 0
{
    for (uint32_t i = 0; i < SC_SPRING_N; i++) {
        for (uint32_t j = 0; j <= s->line[i].mask; j++) s->line[i].buf[j] = 0;
        for (uint32_t k = 0; k < SC_SPRING_AP; k++) s->apx[i][k][0] = s->apx[i][k][1] = s->apy[i][k][0] = s->apy[i][k][1] = 0;
        s->damp[i] = (sc_lp1){0};
    }
    sc_hb2_reset(&s->hb); s->hp_z = s->lp_z = 0;
}

int sc_spring_init(sc_spring *s, int16_t *buf, uint32_t len, uint32_t cap_bytes)
{
    s->set = SC_SPRING_DARK; s->pend = SC_SPRING_NSET; s->decay = 64u; s->send_set = 0; s->ph = s->flush = 0;
    sc_ramp_set(&s->send, 0); sc_ramp_set(&s->gate, SC_Q15_ONE); SC_FAR(gains)(s);
    s->asleep = s->settled = 1; s->quiet = s->calm = 0; s->hp_z = s->lp_z = 0;
    for (uint32_t i = 0; i < SC_SPRING_N; i++) s->line[i].buf = 0;
    if (!buf || len != SC_SPRING_LEN || len > cap_bytes / sizeof(int16_t)) return 0;
    for (uint32_t i = 0; i < SC_SPRING_N; i++)
        if (!sc_delay_init(&s->line[i], buf + i * SC_SPRING_LINE, SC_SPRING_LINE, SC_SPRING_LINE * sizeof(int16_t))) {
            for (uint32_t j = 0; j < SC_SPRING_N; j++) s->line[j].buf = 0;
            return 0;
        }
    SC_FAR(clear_tank)(s);
    return 1;
}

uint32_t sc_spring_delay(const sc_spring *s, uint32_t i) { return SETS[s->set].d[i < SC_SPRING_N ? i : 0]; }

void sc_spring_set_send(sc_spring *s, int16_t q15)
{
    s->send_set = (int16_t)sc_clamp32(q15, 0, SC_Q15_ONE);
    if (s->send.target != s->send_set) sc_ramp_to(&s->send, s->send_set, SC_SPRING_RAMP);
}
void sc_spring_set_decay(sc_spring *s, uint8_t v) { s->decay = v & 127u; SC_FAR(gains)(s); }   // a loop gain step: no click
void sc_spring_set_set(sc_spring *s, uint8_t set)
{
    if (set >= SC_SPRING_NSET || (set == s->set && s->pend == SC_SPRING_NSET)) return;
    if (!s->line[0].buf || s->asleep || s->settled) { s->set = set; s->pend = SC_SPRING_NSET; SC_FAR(gains)(s); if (s->line[0].buf) SC_FAR(clear_tank)(s); return; }
    s->pend = set; s->flush = 0; sc_ramp_to(&s->gate, 0, SC_SPRING_XF);   // ringing: fade out, then a new tank (sc_spring_process)
}

void sc_spring_panic(sc_spring *s)
{
    s->send_set = 0; sc_ramp_set(&s->send, 0); sc_ramp_set(&s->gate, SC_Q15_ONE);
    if (s->pend != SC_SPRING_NSET) { s->set = s->pend; s->pend = SC_SPRING_NSET; s->flush = 0; SC_FAR(gains)(s); }
    if (s->line[0].buf) SC_FAR(clear_tank)(s);
    s->asleep = s->settled = 1; s->quiet = s->calm = 0;
}

int sc_spring_cc(sc_spring *s, uint8_t cc, uint8_t v)
{
    if (cc == SC_CC_SPRING_SEND) sc_spring_set_send(s, (int16_t)(v * 258));
    else if (cc == SC_CC_SPRING_DECAY) sc_spring_set_decay(s, v);
    else if (cc == SC_CC_SPRING_SET) sc_spring_set_set(s, v >= 64u ? SC_SPRING_BRIGHT : SC_SPRING_DARK);
    else return 0;
    return 1;
}

SC_HOT static int16_t tank_step(sc_spring *s, const spring_set *p, int32_t in)   // one tape sample: three springs
{
    const int32_t x = sc_clamp32(in, -32768, 32767);
    if (x) { s->quiet = 0; s->settled = 0; } else if (s->quiet <= SC_SPRING_RING) s->quiet++;
    const int32_t x8 = sc_tpt1_hp(p->hp, &s->hp_z, x * 256);             // the input low cut (Q8)
    const int32_t xin = ((x8 + 128) >> 8) >> 2;                          // 1/4 into each spring
    const uint32_t ph = s->ph;
    int32_t sum = 0, small = !x;
    for (uint32_t i = 0; i < SC_SPRING_N; i++) {
        int32_t v = sc_delay_tap(&s->line[i], p->d[i]);
        for (uint32_t k = 0; k < SC_SPRING_AP; k++) {                   // dispersion: y = x[-2] + a (x - y[-2])
            int16_t *ax = &s->apx[i][k][ph], *ay = &s->apy[i][k][ph];
            int16_t y = sc_sat16(*ax + ((p->a * (v - *ay) + 16384) >> 15));
            *ax = (int16_t)v; *ay = y; v = y;
        }
        v = sc_lp1_step(&s->damp[i], v, p->damp);
        const int32_t fb = v < 0 ? -((-v * s->g[i]) >> 15) : (v * s->g[i]) >> 15;   // toward 0: a silent loop dies
        const int32_t w = sc_tanh16(xin + fb);
        sc_delay_write(&s->line[i], (int16_t)w);
        sum += v;
        small &= mag(v) <= SC_SPRING_SMALL && mag(w) <= SC_SPRING_SMALL;
    }
    s->ph = (uint8_t)(ph ^ 1u);
    int32_t o = sc_mul32_q15((sum * 10923) >> 15, sc_ramp_next(&s->gate)) * 256;   // 1/3, the set change's fade
    if (s->pend != SC_SPRING_NSET && sc_ramp_done(&s->gate) && s->flush < 255u) s->flush++;
    o -= sc_tpt1_hp(p->tone, &s->lp_z, o);                                         // the output tone (its low-pass)
    const int16_t y = sc_sat16((o + 128) >> 8);
    if (small && mag(y) <= SC_SPRING_SMALL) { if (s->calm <= SC_SPRING_SETTLE) s->calm++; } else s->calm = 0;
    if (!s->settled && s->calm > SC_SPRING_SETTLE) { clear_tank(s); s->settled = 1; return 0; }   // within 2 LSB: exact zeros
    return y;
}

SC_HOT void sc_spring_process(sc_spring *s, const int16_t *dry, int16_t *io, uint32_t n)
{
    if (!s->line[0].buf) return;
    if (s->asleep) {
        if (!s->send.target && sc_ramp_done(&s->send)) return;          // asleep: adds exact zeros
        s->asleep = 0;
    }
    const spring_set *p = &SETS[s->set];
    for (uint32_t i = 0; i < n; i++) {
        sc_hb2_in(&s->hb, sc_mul_q15(sc_sat16(dry[i] + io[i]), sc_ramp_next(&s->send)));   // the dry send + the echo
        int16_t y;
        if (!s->hb.phase) { y = s->hb.next; s->hb.phase = 1; }
        else y = sc_hb2_up(&s->hb, tank_step(s, p, sc_hb2_down(&s->hb)));
        io[i] = sc_sat16(io[i] + y);
    }
    if (!s->settled && s->pend == SC_SPRING_NSET && s->quiet > SC_SPRING_RING) {   // a limit cycle: fade, then clear
        s->pend = s->set; s->flush = 0; sc_ramp_to(&s->gate, 0, SC_SPRING_XF);
    }
    if (s->pend != SC_SPRING_NSET && s->flush >= 24u) {                 // faded out, the tone and half-band run out:
        s->set = s->pend; s->pend = SC_SPRING_NSET; s->flush = 0; gains(s); clear_tank(s);   // the new (or same) set, a clear tank
        sc_ramp_set(&s->gate, SC_Q15_ONE); s->calm = 0; s->settled = s->quiet > 0;
    }
    if (s->settled && !s->send.target && sc_ramp_done(&s->send)) s->asleep = 1;
}
