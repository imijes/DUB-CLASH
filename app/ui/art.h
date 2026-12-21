// SPDX-License-Identifier: MPL-2.0
// The Clash stage's art, unpacked from flash into the canvas (clash_art.h: 4 bits a pixel, rows 26..31 not stored):
// the background and its cast, each character playing a clip of cropped frames, and the dirty rectangle of a step.
// Pure: no heap, no state, no I/O. Main loop only, never the render.
#ifndef SC_UI_ART_H
#define SC_UI_ART_H
#include <stdint.h>
#include "clash_art.h"
#include "../engine/budgets.h"
#define SC_ART_W 240
#define SC_ART_MTR0 26   // the meter strip's rows (meter.h): never drawn by the art
#define SC_ART_MTR1 32
_Static_assert(sizeof SC_ART_BG == (240u - (SC_ART_MTR1 - SC_ART_MTR0)) * SC_ART_W / 2u, "the background's rows");
_Static_assert(sizeof SC_ART_BG + sizeof SC_ART_SPR + sizeof SC_ART_FRAME + sizeof SC_ART_CLIP + sizeof SC_ART_SEQ
               + sizeof SC_ART_IDLE + sizeof SC_ART_PAL + sizeof SC_ART_PAL_DIM <= SC_ART_BYTES, "the art over SC_ART_BYTES");
_Static_assert(SC_ART_FRAMES <= 255u && SC_ART_HUD_Y <= 240u, "the art's tables");
typedef struct { int32_t x0, y0, x1, y1; } sc_art_rect;

static inline uint32_t sc_art_px(const uint8_t *row, uint32_t x) { return x & 1u ? row[x >> 1] & 15u : row[x >> 1] >> 4; }

// screen rect r of the background into dst (r's width a row). The meter's rows are left as they are
static inline void sc_art_bg(uint16_t *dst, sc_art_rect r, const uint16_t *pal)
{
    int32_t x, y, w = r.x1 - r.x0;
    for (y = r.y0; y < r.y1; y++, dst += w) {
        if (y >= SC_ART_MTR0 && y < SC_ART_MTR1) continue;
        const uint8_t *row = SC_ART_BG + (uint32_t)(y < SC_ART_MTR0 ? y : y - (SC_ART_MTR1 - SC_ART_MTR0)) * (SC_ART_W / 2u);
        for (x = 0; x < w; x++) dst[x] = pal[sc_art_px(row, (uint32_t)(r.x0 + x))];
    }
}
// the clip a character plays: one not baked yet stands in with the character's idle
static inline const sc_art_clip *sc_art_clip_of(uint32_t chr, uint32_t clip)
{
    const sc_art_clip *c = &SC_ART_CLIP[clip < SC_ART_CLIPS ? clip : 0u];
    return c->baked && c->chr == chr ? c : &SC_ART_CLIP[SC_ART_IDLE[chr % SC_ART_CHARS]];
}
static inline uint32_t sc_art_frame_of(uint32_t chr, uint32_t clip, uint32_t pos)   // pos: the step in the clip
{
    const sc_art_clip *c = sc_art_clip_of(chr, clip);
    return SC_ART_SEQ[c->seq + pos % c->frame_count];
}
static inline sc_art_rect sc_art_box(uint32_t f)   // frame f on the screen
{
    const sc_art_frame *a = &SC_ART_FRAME[f % SC_ART_FRAMES];
    sc_art_rect r = { a->x, a->y, a->x + a->w, a->y + a->h };
    return r;
}
static inline sc_art_rect sc_art_join(sc_art_rect a, sc_art_rect b)   // the box around both
{
    if (b.x0 < a.x0) a.x0 = b.x0;
    if (b.y0 < a.y0) a.y0 = b.y0;
    if (b.x1 > a.x1) a.x1 = b.x1;
    if (b.y1 > a.y1) a.y1 = b.y1;
    return a;
}
static inline sc_art_rect sc_art_dirty(uint32_t from, uint32_t to) { return sc_art_join(sc_art_box(from), sc_art_box(to)); }
// frame f over dst, which holds screen rect r: clipped to it, index 0 transparent
static inline void sc_art_sprite(uint16_t *dst, sc_art_rect r, uint32_t f)
{
    const sc_art_frame *a = &SC_ART_FRAME[f % SC_ART_FRAMES];
    sc_art_rect b = sc_art_box(f);
    int32_t x, y, x0 = b.x0 > r.x0 ? b.x0 : r.x0, x1 = b.x1 < r.x1 ? b.x1 : r.x1;
    int32_t y0 = b.y0 > r.y0 ? b.y0 : r.y0, y1 = b.y1 < r.y1 ? b.y1 : r.y1;
    for (y = y0; y < y1; y++) {
        const uint8_t *row = SC_ART_SPR + a->off + (uint32_t)(y - b.y0) * ((a->w + 1u) / 2u);
        uint16_t *d = dst + (y - r.y0) * (r.x1 - r.x0) - r.x0;
        for (x = x0; x < x1; x++) {
            uint32_t p = sc_art_px(row, (uint32_t)(x - b.x0));
            if (p) d[x] = SC_ART_PAL[p];
        }
    }
}
// the whole cast over dst (screen rect r), back to front: overlapping characters composite in SC_ART_CHARS order
static inline void sc_art_cast(uint16_t *dst, sc_art_rect r, const uint8_t frame[SC_ART_CHARS])
{
    uint32_t i;
    for (i = 0; i < SC_ART_CHARS; i++) sc_art_sprite(dst, r, frame[i]);
}
#endif
