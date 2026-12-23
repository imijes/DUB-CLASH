// SPDX-License-Identifier: MPL-2.0
#include "phaser.h"
#include "hot.h"

SC_AI void clear(sc_phaser *p) { for (uint32_t s = 0; s < SC_PHASER_STAGES; s++) p->ap[s] = (sc_ap1){0, 0}; p->on = 0; p->fy = 0; }
void sc_phaser_init(sc_phaser *p, uint32_t rate)
{
    clear(p); p->lfo = 0; p->base = 214748365u / (rate ? rate : 44100u);   // 0.05 Hz x 2^32 / rate
    p->lfo_inc = p->base * 8u; p->six = 0; p->blocks = 0; p->fb = 0;
    sc_ramp_set(&p->depth, 0); sc_ramp_set(&p->tap, 0);
}
void sc_phaser_set_depth(sc_phaser *p, uint8_t v) { sc_ramp_to(&p->depth, (int16_t)((v & 127u) * 258u), SC_RAMP_LEN); }
void sc_phaser_set_rate(sc_phaser *p, uint8_t v) { p->lfo_inc = p->base * ((v & 127u) + 1u); }
void sc_phaser_set_stages(sc_phaser *p, uint8_t v) { p->six = v >= 64u; sc_ramp_to(&p->tap, p->six ? SC_Q15_ONE : 0, SC_RAMP_LEN); }
void sc_phaser_set_fb(sc_phaser *p, uint8_t v) { p->fb = (int32_t)(v & 127u) * 193; }   // 127: 0.75
void sc_phaser_panic(sc_phaser *p) { sc_ramp_set(&p->depth, 0); clear(p); }
int sc_phaser_cc(sc_phaser *p, uint8_t cc, uint8_t v)
{
    if (cc == SC_CC_PHASER_DEPTH) sc_phaser_set_depth(p, v);
    else if (cc == SC_CC_PHASER_RATE) sc_phaser_set_rate(p, v);
    else if (cc == SC_CC_PHASER_STAGES) sc_phaser_set_stages(p, v);
    else if (cc == SC_CC_PHASER_FB) sc_phaser_set_fb(p, v);
    else return 0;
    return 1;
}

SC_HOT void sc_phaser_process(sc_phaser *p, int32_t *acc, uint32_t n)
{
    if (!sc_ramp_gain(&p->depth) && sc_ramp_done(&p->depth)) { if (p->on) clear(p); return; }   // bypassed: bit-exact
    p->on = 1; p->blocks++;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t t = p->lfo >> 16; p->lfo += p->lfo_inc;
        const int32_t tri = (int32_t)(t < 32768u ? t * 2u : (65535u - t) * 2u);          // 0 .. 65534
        const int32_t c = SC_PHASER_C_LO + ((tri * (SC_PHASER_C_HI - SC_PHASER_C_LO)) >> 16);
        const int32_t x = sc_clamp32(acc[i], -65535, 65535);
        int32_t y = p->fb ? sc_clamp32(x + ((p->fy * p->fb) >> 15), -65535, 65535) : x, y4 = 0;   // FEEDBACK: the notches sharpened
        for (uint32_t s = 0; s < SC_PHASER_STAGES; s++) { y = sc_ap1_step(&p->ap[s], y, c); if (s == 3u) y4 = y; }
        const int32_t tap = sc_ramp_next(&p->tap) >> 7, d = sc_ramp_next(&p->depth);     // tap Q8
        const int32_t wet = y4 + ((sc_clamp32(y - y4, -131071, 131071) * tap) >> 8);
        p->fy = sc_clamp32(wet, -65535, 65535);
        acc[i] += ((sc_clamp32(wet - x, -131071, 131071) >> 2) * d) >> 14;               // full depth: (x + wet) / 2
    }
}
