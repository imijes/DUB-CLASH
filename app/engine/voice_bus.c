// SPDX-License-Identifier: MPL-2.0
#include "voice_bus.h"
#include "fx.h"
#include "hot.h"

void sc_bus_init(sc_bus *b)
{
    b->nsrc = b->clips = b->soft = b->xruns = b->post_clips = 0; b->last = 0; b->dc = (sc_lp1){0};
    b->insert = 0; b->ictx = 0;
    b->pre = b->post = (sc_meter){0};
}

int sc_bus_add(sc_bus *b, sc_render_fn fn, void *ctx, int16_t gain_q15)
{
    if (b->nsrc >= SC_BUS_MAX_SRC || !fn) return 0;
    b->src[b->nsrc++] = (sc_bus_src){ fn, ctx, gain_q15 };
    return 1;
}

void sc_bus_set_insert(sc_bus *b, sc_insert_fn fn, void *ctx) { b->insert = fn; b->ictx = ctx; }

// The per-sample work in RAM (hot.h); the source and insert calls stay here, in XIP: they go through pointers,
// which RAM code may not follow (ramcode.py), and the shot and overdub sources are XIP code
SC_HOT static void bus_acc(int32_t *acc, const int16_t *tmp, int32_t g, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) acc[i] += ((int32_t)tmp[i] * g) >> 15;
}
SC_HOT static void bus_dc(sc_bus *b, int32_t *acc, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) acc[i] = sc_dc_block(&b->dc, acc[i]);
}
SC_HOT static void bus_clip(sc_bus *b, const int32_t *acc, int16_t *out, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) { sc_meter_add(&b->pre, acc[i]); out[i] = sc_softclip(acc[i], &b->soft, &b->clips); }
    sc_meter_end(&b->pre, n);
}

void sc_bus_render(sc_bus *b, int16_t *out, uint32_t n)
{
    int32_t acc[SC_BLOCK] = {0};
    int16_t tmp[SC_BLOCK];
    if (n > SC_BLOCK) n = SC_BLOCK;
    for (uint32_t s = 0; s < b->nsrc; s++) {
        b->src[s].render(b->src[s].ctx, tmp, n);
        SC_FAR(bus_acc)(acc, tmp, b->src[s].gain_q15, n);
    }
    SC_FAR(bus_dc)(b, acc, n);
    if (b->insert) b->insert(b->ictx, acc, n);
    SC_FAR(bus_clip)(b, acc, out, n);
    if (n) b->last = out[n - 1];
}

void sc_bus_meter_out(sc_bus *b, const int16_t *out, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) sc_meter_add(&b->post, out[i]);
    sc_meter_end(&b->post, n);
}

void sc_bus_note_xrun(sc_bus *b) { b->xruns++; }
