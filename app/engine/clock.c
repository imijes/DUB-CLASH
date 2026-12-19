// SPDX-License-Identifier: MPL-2.0
#include "clock.h"
#include "fx.h"

// One tick lasts rate*6000/(bpm_x100*PPQN) samples; with a = samples*bpm_x100*PPQN and
// period = rate*6000 everything stays exact integers. 32-bit: rate*6000 fits for rate <= 715 kHz,
// samples*bpm_x100*PPQN fits for blocks <= 512 samples at <= 300 BPM.
#define SC_BPM_MIN 2000u
#define SC_BPM_MAX 30000u

void sc_clock_init(sc_clock *c, uint32_t rate, uint32_t bpm_x100)
{
    c->rate = rate; c->acc = 0; c->tick = 0;
    sc_clock_set_bpm(c, bpm_x100);
}

void sc_clock_set_bpm(sc_clock *c, uint32_t bpm_x100)
{
    c->bpm_x100 = (uint32_t)sc_clamp32((int32_t)bpm_x100, SC_BPM_MIN, SC_BPM_MAX);
    c->acc = 0;
}

uint32_t sc_clock_advance(sc_clock *c, uint32_t samples)
{
    const uint32_t period = c->rate * 6000u, step = c->bpm_x100 * SC_PPQN;
    uint32_t n = 0;
    while (samples) {                      // chunked so the product never overflows
        uint32_t s = samples > 512u ? 512u : samples;
        c->acc += s * step;
        while (c->acc >= period) { c->acc -= period; n++; }
        samples -= s;
    }
    c->tick += n;
    return n;
}
