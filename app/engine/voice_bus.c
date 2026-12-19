// SPDX-License-Identifier: MPL-2.0
#include "voice_bus.h"
#include "fx.h"

void sc_bus_init(sc_bus *b) { b->nsrc = b->clips = b->soft = b->xruns = 0; b->last = 0; b->dc = (sc_lp1){0}; }

int sc_bus_add(sc_bus *b, sc_render_fn fn, void *ctx, int16_t gain_q15)
{
    if (b->nsrc >= SC_BUS_MAX_SRC || !fn) return 0;
    b->src[b->nsrc++] = (sc_bus_src){ fn, ctx, gain_q15 };
    return 1;
}

void sc_bus_render(sc_bus *b, int16_t *out, uint32_t n)
{
    int32_t acc[SC_BLOCK] = {0};
    int16_t tmp[SC_BLOCK];
    if (n > SC_BLOCK) n = SC_BLOCK;
    for (uint32_t s = 0; s < b->nsrc; s++) {
        b->src[s].render(b->src[s].ctx, tmp, n);
        for (uint32_t i = 0; i < n; i++) acc[i] += ((int32_t)tmp[i] * b->src[s].gain_q15) >> 15;
    }
    for (uint32_t i = 0; i < n; i++) out[i] = sc_softclip(sc_dc_block(&b->dc, acc[i]), &b->soft, &b->clips);
    if (n) b->last = out[n - 1];
}

void sc_bus_note_xrun(sc_bus *b) { b->xruns++; }
