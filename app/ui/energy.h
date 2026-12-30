// SPDX-License-Identifier: MPL-2.0
// ENERGY FX: the attacks as light, on DUB VISION's field (dubvis.h: the same 80 x 56 texels, 3 screen px each, over the
// stage; the same buffers, never both up at once). Each frame the field flows (each live effect warps it near itself:
// a swirl round a bolt's core, rings pushed out from a cannon, the whole stage zoomed in by a slam), blurs and fades
// (a 2 x 2 box read back x keep), then the effects inject their light: a bolt's core and its comet line, a cannon's
// rings, a slam's flash and shockwaves. Drawn as light added over the scene (each texel's colour premultiplied by its
// brightness: dark adds nothing), its colours a 3-stop scheme to white-hot. All math: a new effect a few lines
#ifndef SC_UI_ENERGY_H
#define SC_UI_ENERGY_H
#include <stdint.h>
#include "dubvis.h"

enum { SC_EN_BOLT, SC_EN_CANNON, SC_EN_PULSE, SC_EN_SLAM, SC_EN_TYPES };
#define SC_EN_MAX 4u
// an effect this frame, in texels Q4 (x 16): its point now (ex, ey), last frame's (px, py: the comet's line), its
// progress u 0..256, its age (ms)
typedef struct { uint8_t type; int16_t ex, ey, px, py; uint16_t u; uint32_t age; } sc_en_emit;

// the schemes: low, mid, top (white-hot at the top of the brightness)
typedef struct { uint8_t lo[3], mid[3], top[3]; } sc_en_scheme;
enum { SC_EN_RASTA, SC_EN_LIME, SC_EN_CYAN, SC_EN_MAGENTA, SC_EN_BASS, SC_EN_GOLD, SC_EN_SCHEMES };
static const sc_en_scheme SC_EN_SCHEME[SC_EN_SCHEMES] = {
    {{0, 160, 40}, {255, 190, 0}, {255, 250, 230}},     // Player1: rasta green, gold, white-hot
    {{30, 110, 0}, {150, 255, 40}, {240, 255, 220}},    // TUBBY-BOT lime
    {{0, 40, 170}, {0, 220, 255}, {230, 255, 255}},     // ARK-201 cyan
    {{110, 0, 150}, {255, 60, 210}, {255, 230, 255}},   // the third crew: magenta
    {{70, 0, 140}, {40, 160, 255}, {235, 245, 255}},    // the bass cannon: deep purple, cyan
    {{170, 20, 0}, {255, 170, 0}, {255, 255, 235}},     // the slam: red, gold
};
static inline void sc_en_palette(uint16_t *pal, uint32_t scheme)   // pal[b]: the scheme's colour at b, x b / 255
{
    const sc_en_scheme *s = &SC_EN_SCHEME[scheme % SC_EN_SCHEMES];
    for (uint32_t b = 0; b < 256u; b++) {
        int32_t c[3];
        for (uint32_t k = 0; k < 3u; k++) {
            const int32_t lo = s->lo[k], mid = s->mid[k], top = s->top[k];
            c[k] = b < 128u ? lo + (mid - lo) * (int32_t)b / 128 : b < 216u ? mid + (top - mid) * (int32_t)(b - 128u) / 88 : top;
            c[k] = c[k] * (int32_t)b / 255;          // (premultiplied: dark adds nothing)
        }
        pal[b] = sc_dv_rgb(c[0], c[1], c[2]);
    }
}
static inline void sc_en_max(uint8_t *p, int32_t x, int32_t y, uint32_t b)   // a texel at least b
{
    if (x < 0 || y < 0 || x >= (int32_t)SC_DV_W || y >= (int32_t)SC_DV_H) return;
    if (p[y * (int32_t)SC_DV_W + x] < b) p[y * (int32_t)SC_DV_W + x] = (uint8_t)b;
}
static inline void sc_en_disc(uint8_t *p, int32_t cx, int32_t cy, int32_t r16, uint32_t b)   // (Q4 centre, Q4 radius)
{
    const int32_t r = r16 / 16 + 1;
    for (int32_t y = cy / 16 - r; y <= cy / 16 + r; y++)
        for (int32_t x = cx / 16 - r; x <= cx / 16 + r; x++) {
            const int32_t dx = x * 16 + 8 - cx, dy = y * 16 + 8 - cy;
            if (dx * dx + dy * dy <= r16 * r16) sc_en_max(p, x, y, b);
        }
}
static inline void sc_en_ring(uint8_t *p, int32_t cx, int32_t cy, int32_t rx16, int32_t ry16, uint32_t b)   // Q4
{
    for (uint32_t a = 0; a < 256u; a += 2u)
        sc_en_max(p, (cx + (sc_dv_cos(a) * rx16 >> 14)) / 16, (cy + (sc_dv_sin(a) * ry16 >> 14)) / 16, b);
}
static inline void sc_en_line(uint8_t *p, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t b)   // Q4, 2 texels
{
    const int32_t dx = x1 - x0, dy = y1 - y0, n = ((dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy) ? (dx < 0 ? -dx : dx) : (dy < 0 ? -dy : dy)) / 8 + 1;
    for (int32_t i = 0; i <= n; i++) {
        const int32_t x = x0 + dx * i / n, y = y0 + dy * i / n;
        sc_en_max(p, x / 16, y / 16, b), sc_en_max(p, x / 16, (y + 12) / 16, b * 3u / 4u);
    }
}
// a frame: the field flowed, faded, the effects' light in; its lit box (texels, x1 / y1 past) back: none, x0 >= x1
typedef struct { int32_t x0, y0, x1, y1; } sc_en_box;
static inline sc_en_box sc_en_step(sc_dubvis *v, const sc_en_emit *e, uint32_t n, uint32_t steps)   // steps: frames' worth
                                                // of fading (a slow frame fades as much as the ones it stood for)
{
    const uint8_t *src = v->px[v->cur];
    uint8_t *dst = v->px[v->cur ^ 1u];
    uint32_t keep = 196u, x, y, i;
    int32_t zoom = 256;                            // Q8: the slam's (sampling nearer the centre: the stage flies at you)
    sc_en_box bx = {(int32_t)SC_DV_W, (int32_t)SC_DV_H, 0, 0};
    for (i = 0; i < n; i++) {
        const uint32_t k = e[i].type == SC_EN_BOLT ? 238u : e[i].type == SC_EN_SLAM ? 216u : 232u;
        if (k > keep) keep = k;
        if (e[i].type == SC_EN_SLAM && e[i].age < 700u) zoom = 256 - 14 * (int32_t)(700u - e[i].age) / 700;
    }
    {
        const uint32_t k1 = keep;
        for (i = 1; i < steps && i < 6u; i++) keep = keep * k1 >> 8;
    }
    for (y = 0; y < SC_DV_H; y++) {
        uint8_t *d = dst + y * SC_DV_W;
        for (x = 0; x < SC_DV_W; x++) {
            int32_t sx = (int32_t)x * 16, sy = (int32_t)y * 16;   // where this texel reads from (Q4)
            if (zoom != 256) sx = (int32_t)SC_DV_W * 8 + (sx - (int32_t)SC_DV_W * 8) * zoom / 256,
                             sy = (int32_t)SC_DV_H * 8 + (sy - (int32_t)SC_DV_H * 8) * zoom / 256;
            for (i = 0; i < n; i++) {
                const int32_t dx = (int32_t)x * 16 - e[i].ex, dy = (int32_t)y * 16 - e[i].ey;
                const int32_t d2 = (dx * dx + dy * dy) >> 8;          // (texels^2)
                if (e[i].type == SC_EN_BOLT && d2 < 81) {             // a swirl round the core (the tail curls)
                    const int32_t w = 81 - d2;
                    sx += -dy * w / 300, sy += dx * w / 300;
                } else if ((e[i].type == SC_EN_CANNON || e[i].type == SC_EN_PULSE) && d2 < 400) {   // pushed out
                    const int32_t w = 400 - d2;
                    sx -= dx * w / 2400, sy -= dy * w / 2400;
                }
            }
            {
                int32_t u = sx >> 4, w = sy >> 4;
                u = u < 0 ? 0 : u >= (int32_t)SC_DV_W - 1 ? (int32_t)SC_DV_W - 2 : u;
                w = w < 0 ? 0 : w >= (int32_t)SC_DV_H - 1 ? (int32_t)SC_DV_H - 2 : w;
                const uint8_t *q = src + (uint32_t)w * SC_DV_W + (uint32_t)u;
                d[x] = (uint8_t)(((uint32_t)q[0] + q[1] + q[SC_DV_W] + q[SC_DV_W + 1u]) * keep >> 10);
            }
        }
    }
    for (i = 0; i < n; i++) {                      // the light in
        const sc_en_emit *f = &e[i];
        switch (f->type) {
        case SC_EN_BOLT:                           // the core, its halo, the comet's line, sparks; landing: a burst
            sc_en_line(dst, f->px, f->py, f->ex, f->ey, 225u);
            sc_en_disc(dst, f->ex, f->ey, 40, 200u);
            sc_en_disc(dst, f->ex, f->ey, 22, 255u);
            for (uint32_t k = 0; k < 3u; k++) {
                const uint32_t q = sc_dv_rnd(v);
                sc_en_max(dst, (f->ex + (int32_t)(q % 97u) - 48) / 16, (f->ey + (int32_t)(q >> 8 & 63u) - 32) / 16, 170u + (q >> 24) % 85u);
            }
            if (f->u > 210u) sc_en_ring(dst, f->ex, f->ey, 16 + ((int32_t)f->u - 210) * 3, 16 + ((int32_t)f->u - 210) * 3, 255u);
            break;
        case SC_EN_CANNON: {                       // along the ground: flat rings out of the moving front, its core
            for (uint32_t k = 0; k < 2u; k++) {
                const int32_t ph = (int32_t)((f->age + k * 90u) % 180u);
                sc_en_ring(dst, f->ex, f->ey, 24 + ph * 140 / 180, 12 + ph * 70 / 180, 240u - (uint32_t)ph);
            }
            sc_en_disc(dst, f->ex, f->ey, 24, 255u);
            break;
        }
        case SC_EN_PULSE: {                        // out of a speaker: round rings swelling, dimming
            const int32_t r = 16 + (int32_t)f->u * 120 / 256;
            sc_en_ring(dst, f->ex, f->ey, r, r, 255u - f->u / 2u);
            sc_en_ring(dst, f->ex, f->ey, r + 10, r + 10, 220u - f->u / 2u);
            sc_en_ring(dst, f->ex, f->ey, r / 2 + 8, r / 2 + 8, 230u - f->u / 2u);
            sc_en_disc(dst, f->ex, f->ey, 20, 255u - f->u / 2u);
            break;
        }
        case SC_EN_SLAM: {                         // the flash, then two shockwaves across the stage
            if (f->age < 110u) {
                const uint32_t b = 130u - f->age * 130u / 110u;
                for (uint32_t k = 0; k < SC_DV_W * SC_DV_H; k++) if (dst[k] < b) dst[k] = (uint8_t)b;
            }
            for (uint32_t k = 0; k < 2u; k++)
                if (f->age > k * 160u) {
                    const int32_t r = (int32_t)(f->age - k * 160u) * 16 * 9 / 100;   // 9 texels / 100 ms
                    sc_en_ring(dst, f->ex, f->ey, r, r * 3 / 4, 255u);
                    sc_en_ring(dst, f->ex, f->ey, r + 14, r * 3 / 4 + 10, 180u);
                }
            break;
        }
        }
    }
    v->cur ^= 1u;
    v->frames++;
    for (y = 0; y < SC_DV_H; y++)                  // the lit box (a texel past 8: drawn)
        for (x = 0; x < SC_DV_W; x++)
            if (dst[y * SC_DV_W + x] >= 8u) {
                if ((int32_t)x < bx.x0) bx.x0 = (int32_t)x;
                if ((int32_t)x >= bx.x1) bx.x1 = (int32_t)x + 1;
                if ((int32_t)y < bx.y0) bx.y0 = (int32_t)y;
                if ((int32_t)y >= bx.y1) bx.y1 = (int32_t)y + 1;
            }
    return bx;
}
// a band of the screen (rect x0..x1, y0..y1: its px in dst, row-major, byte-swapped) with the light added (saturating)
static inline void sc_en_add(const sc_dubvis *v, uint16_t *dst, int32_t x0, int32_t y0, int32_t x1, int32_t y1, sc_en_box lit)
{
    const uint8_t *p = v->px[v->cur];
    const int32_t lx0 = lit.x0 * (int32_t)SC_DV_SCALE, lx1 = lit.x1 * (int32_t)SC_DV_SCALE;
    const int32_t ly0 = SC_DV_Y0 + lit.y0 * (int32_t)SC_DV_SCALE, ly1 = SC_DV_Y0 + lit.y1 * (int32_t)SC_DV_SCALE;
    const int32_t ya = y0 > ly0 ? y0 : ly0, yb = y1 < ly1 ? y1 : ly1, xa = x0 > lx0 ? x0 : lx0, xb = x1 < lx1 ? x1 : lx1;
    for (int32_t y = ya; y < yb; y++) {
        const uint8_t *row = p + (uint32_t)((y - SC_DV_Y0) / (int32_t)SC_DV_SCALE) * SC_DV_W;
        uint16_t *d = dst + (y - y0) * (x1 - x0) - x0;
        for (int32_t x = xa; x < xb; x++) {
            const uint32_t b = row[(uint32_t)x / SC_DV_SCALE];
            if (b < 8u) continue;
            {
                const uint32_t c = v->pal[b], o = (uint32_t)(uint16_t)(d[x] >> 8 | d[x] << 8);
                uint32_t r = (o >> 11) + (c >> 11), g = (o >> 5 & 63u) + (c >> 5 & 63u), bl = (o & 31u) + (c & 31u);
                r = r > 31u ? 31u : r, g = g > 63u ? 63u : g, bl = bl > 31u ? 31u : bl;
                {
                    const uint32_t w = r << 11 | g << 5 | bl;
                    d[x] = (uint16_t)(w >> 8 | w << 8);
                }
            }
        }
    }
}
#endif
