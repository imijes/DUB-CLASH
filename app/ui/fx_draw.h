// SPDX-License-Identifier: MPL-2.0
// The effects drawn in code, at run time (no bitmaps in flash): tools/convert_fx.py's coded(), the
// same shapes and colours, ported pixel for pixel to fm-base's fastmath (no libm). Each kind a function of its frame
// (0..3) and a pixel of its canvas (as convert_fx.py's, w x h): lit (cheap: the shape) and its colour (an SC_ART_PAL
// index), the arcade outline (black round every lit pixel, 8 neighbours) by the drawer. fx_art.h (convert_fx.py
// --procedural) keeps only the frames' boxes and each kind's canvas (its anchor in it, its size) for the dirty rects.
#ifndef SC_FX_DRAW_H
#define SC_FX_DRAW_H
#include <stdint.h>
#include "fastmath.h"

enum { FXC_K = 1, FXC_N = 2, FXC_R = 15, FXC_Y = 10, FXC_V = 7, FXC_W = 14, FXC_w = 12, FXC_B = 8, FXC_O = 9 };
#define FX_PI 3.14159265f

static inline float sc_fx_atan2(float y, float x)        // radians, |err| < 0.005 (shapes' sector edges only)
{
    const float ax = fm_fabsf(x), ay = fm_fabsf(y), mx = ax > ay ? ax : ay, mn = ax > ay ? ay : ax;
    float a, t, t2;
    if (mx == 0.0f) return 0.0f;
    t = mn / mx, t2 = t * t;
    a = t * (0.9998660f + t2 * (-0.3302995f + t2 * (0.1801410f + t2 * (-0.0851330f + t2 * 0.0208351f))));
    if (ay > ax) a = 0.5f * FX_PI - a;
    if (x < 0.0f) a = FX_PI - a;
    return y < 0.0f ? -a : a;
}
static inline int32_t sc_fx_round(float v) { return (int32_t)fm_floorf(v + 0.5f); }

// a frame's context: its kind, its frame (0..3), its values worked out once a frame (the trails, the wall, HIT's spike
// angles, SHOCK's embers, BLAST's tongues): the pixels then only look them up. Every pixel test below is first a cheap
// integer (or multiply-only) bound that rejects a pixel only where the float test could never pass, so the pixels are
// those of the float tests alone (tests/test_fx.c: every frame against fx_draw_ref.h, the code before, 2026-12-28)
typedef struct { uint32_t kind, f; float col[72], cs[10], sn[10]; int8_t ex[9], ey[9], ty[10], tl[10]; } sc_fx_ctx;

static inline void sc_fx_prep(sc_fx_ctx *c, int32_t w)
{
    const float f = (float)c->f;
    int32_t x;
    for (x = 0; x < w && x < 72; x++) {
        float v = 0.0f;
        if (c->kind == SC_FX_DUBPLATE && x >= 4 && x < 42) {   // the trail's half-height
            const float t = (float)(42 - x) / 38.0f;
            v = 7.5f * fm_powf(1.0f - t, 0.7f) * (0.85f + 0.15f * fm_sinf(f * 1.9f + (float)x * 0.7f));
        } else if (c->kind == SC_FX_SHOCK) {                    // the wall's height
            const float a = ((float)x - 48.0f) / 11.0f, b = ((float)x - 22.0f) / 14.0f;
            v = (30.0f * fm_expf(-a * a) + 9.0f * fm_expf(-b * b)) * (0.82f + 0.18f * fm_sinf(f * 1.7f + (float)x * 0.55f));
        }
        c->col[x] = v;
    }
    if (c->kind == SC_FX_HIT) {                             // the ten spikes' directions (as sc_fx_spike's)
        const float a0 = (float)(18u * (c->f & 1u));
        int32_t k;
        for (k = 0; k < 10; k++) {
            const float ang = (a0 + 36.0f * (float)k) * (FX_PI / 180.0f);
            c->cs[k] = fm_cosf(ang), c->sn[k] = fm_sinf(ang);
        }
    } else if (c->kind == SC_FX_SHOCK) {                    // the embers
        int32_t k;
        for (k = 0; k < 9; k++)
            c->ex[k] = (int8_t)(30 + (int32_t)((9u * (uint32_t)k + 7u * c->f) % 30u)), c->ey[k] = (int8_t)(9 - (int32_t)((5u * (uint32_t)k + 3u * c->f) % 9u));
    } else if (c->kind == SC_FX_BLAST) {                    // the tongues of flame
        int32_t k;
        for (k = 0; k < 10; k++)
            c->ty[k] = (int8_t)(24 + (int32_t)((7u * (uint32_t)k + 5u * c->f) % 21u) - 10), c->tl[k] = (int8_t)(14 + (int32_t)((11u * (uint32_t)k + 7u * c->f) % 16u));
    }
}
static inline float sc_fx_blob_d(float x, float y, float cx, float cy, float rx, float ry, float wob, float ph)
{
    const float dx = (x - cx) / rx, dy = (y - cy) / ry, r = fm_sqrtf(dx * dx + dy * dy);
    float a;
    if (wob == 0.0f || r < 0.6f || r > 1.6f) return r;   // (far from the edge: the wobble cannot move it across)
    a = sc_fx_atan2(dy, dx);
    return r / (1.0f + wob * fm_sinf(5.0f * a + ph) + wob * 0.6f * fm_sinf(9.0f * a - 2.0f * ph));
}
// HIT's spikes: ten, every other long, from the centre out; the pixel's distance along the one nearest its angle
static inline int sc_fx_spike(const sc_fx_ctx *c, uint32_t f, float dx, float dy, float *tt, float *LL)
{
    static const uint8_t R[4] = {12, 23, 23, 22}, IN[4] = {0, 3, 8, 15};
    const float a0 = (float)(18u * (f & 1u)), a = sc_fx_atan2(dy, dx) * (180.0f / FX_PI);
    int32_t k, best = 0;
    float bd = 1e9f;
    for (k = 0; k < 10; k++) {                            // (the spike's own angle nearest the pixel's)
        float d = a - (a0 + 36.0f * (float)k);
        while (d > 180.0f) d -= 360.0f;
        while (d < -180.0f) d += 360.0f;
        if (fm_fabsf(d) < bd) bd = fm_fabsf(d), best = k;
    }
    {
        const float cs = c->cs[best], sn = c->sn[best];    /* (prep's: the same values) */
        const float t = dx * cs + dy * sn, q = -dx * sn + dy * cs, L = (float)R[f & 3u] * (best % 2 ? 0.62f : 1.0f);
        const float w = (float)(int32_t)(4.5f * (1.0f - fm_floorf(t + 0.5f) / L));
        *tt = t, *LL = L;
        return t >= (float)IN[f & 3u] - 0.5f && t < (float)(int32_t)L - 0.5f && fm_fabsf(q) <= (w > 0.0f ? w : 0.0f) + 0.5f;
    }
}
// ZAP's frames (convert_fx.py ZAP_V, ZAP_D: the same): three bolts of four segments from the hot point (22, 22), six sparks
static const int8_t SC_FX_ZAP_V[4][3][5][2] = {{{{22,22}, {20,26}, {23,31}, {18,34}, {21,39}}, {{22,22}, {22,18}, {17,17}, {18,13}, {13,12}}, {{22,22}, {25,24}, {29,21}, {31,27}, {36,23}}}, {{{22,22}, {19,23}, {18,28}, {13,27}, {14,33}}, {{22,22}, {22,17}, {17,15}, {19,10}, {13,8}}, {{22,22}, {26,24}, {30,19}, {34,25}, {38,21}}}, {{{22,22}, {23,17}, {17,15}, {22,9}, {16,7}}, {{22,22}, {24,26}, {29,22}, {30,28}, {36,24}}, {{22,22}, {18,24}, {19,29}, {14,31}, {16,36}}}, {{{22,22}, {26,20}, {23,14}, {31,13}, {28,8}}, {{22,22}, {23,26}, {28,27}, {26,32}, {32,33}}, {{22,22}, {18,21}, {15,26}, {10,22}, {8,28}}}};
static const int8_t SC_FX_ZAP_D[4][6][2] = {{{7,33}, {39,27}, {20,31}, {30,30}, {26,13}, {9,15}}, {{31,21}, {8,30}, {30,33}, {37,26}, {23,8}, {30,14}}, {{28,28}, {23,13}, {22,34}, {28,16}, {9,26}, {35,11}}, {{7,21}, {18,14}, {35,12}, {34,10}, {12,30}, {34,31}}};
static inline uint32_t sc_fx_zap(uint32_t f, int32_t x, int32_t y)   // convert_fx.py zap_px, pixel for pixel
{
    float best = 99.0f;
    uint32_t b, j;
    f &= 3u;
    for (b = 0; b < 3u; b++)
        for (j = 0; j < 4u; j++) {
            const int32_t ax = SC_FX_ZAP_V[f][b][j][0], ay = SC_FX_ZAP_V[f][b][j][1], bx = SC_FX_ZAP_V[f][b][j + 1][0], by = SC_FX_ZAP_V[f][b][j + 1][1];
            if (x <= (ax < bx ? ax : bx) - 2 || x >= (ax > bx ? ax : bx) + 2 || y <= (ay < by ? ay : by) - 2 || y >= (ay > by ? ay : by) + 2)
                continue;                                 /* (2 px off the segment's box: its distance^2 >= 4, past both tests) */
            const float x0 = (float)ax, y0 = (float)ay;
            const float dx = (float)SC_FX_ZAP_V[f][b][j + 1][0] - x0, dy = (float)SC_FX_ZAP_V[f][b][j + 1][1] - y0;
            float t = (((float)x - x0) * dx + ((float)y - y0) * dy) / (dx * dx + dy * dy);
            t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
            {
                const float ex = (float)x - (x0 + t * dx), ey = (float)y - (y0 + t * dy), d = ex * ex + ey * ey;
                if (d < best) best = d;
            }
        }
    if (best < 0.5625f) return FXC_W;
    for (j = 0; j < 6u; j++) {
        const int32_t sx = SC_FX_ZAP_D[f][j][0], sy = SC_FX_ZAP_D[f][j][1];
        const int32_t ax = x > sx ? x - sx : sx - x, ay = y > sy ? y - sy : sy - y;
        if (!ax && !ay) return FXC_W;
        if (ax + ay == 1) return FXC_B;
    }
    if (!(f & 1u) && (x - 22) * (x - 22) + (y - 22) * (y - 22) < 7) return FXC_W;   // (< 6.25 in integers)
    if (best < 2.56f) return FXC_B;
    return 0u;
}
// ZAP's 4 frames, its 44 x 44 canvas worked out once (sc_fx_zap_warm at boot, else at a frame's first draw) into a
// nibble a pixel, 3,872 B of RAM: its 12 segments' tests were the zoomed stage's slowest draw (8.9 ms a band, run 19,
// 2026-12-28); the cache holds sc_fx_zap's own colours (all < 16), so its pixels are those
#define SC_FX_ZAP_W 44
#define SC_FX_ZAP_H 44
static uint8_t sc_fx_zap_c[4][SC_FX_ZAP_W * SC_FX_ZAP_H / 2];
static uint8_t sc_fx_zap_ok;                              /* (a bit a frame: worked out) */
static inline void sc_fx_zap_fill(uint32_t f)
{
    int32_t x, y;
    f &= 3u;
    for (y = 0; y < SC_FX_ZAP_H; y++)
        for (x = 0; x < SC_FX_ZAP_W; x += 2)
            sc_fx_zap_c[f][(y * SC_FX_ZAP_W + x) >> 1] = (uint8_t)(sc_fx_zap(f, x, y) | sc_fx_zap(f, x + 1, y) << 4);
    sc_fx_zap_ok |= (uint8_t)(1u << f);
}
static inline void sc_fx_zap_warm(void) { uint32_t f; for (f = 0; f < 4u; f++) if (!(sc_fx_zap_ok >> f & 1u)) sc_fx_zap_fill(f); }
static inline uint32_t sc_fx_zap_at(uint32_t f, int32_t x, int32_t y)
{
    f &= 3u;
    if (x < 0 || y < 0 || x >= SC_FX_ZAP_W || y >= SC_FX_ZAP_H) return sc_fx_zap(f, x, y);
    if (!(sc_fx_zap_ok >> f & 1u)) sc_fx_zap_fill(f);
    return (uint32_t)(sc_fx_zap_c[f][(y * SC_FX_ZAP_W + x) >> 1] >> ((x & 1) * 4)) & 15u;
}
// the pixel's colour (0: clear) on canvas (x, y)
static inline uint32_t sc_fx_px(const sc_fx_ctx *c, int32_t x, int32_t y)
{
    const float fx = (float)x, fy = (float)y, f = (float)c->f;
    uint32_t col = 0;
    switch (c->kind) {
    case SC_FX_DUBPLATE: {                                // 54 x 22: the record (right), its fire trail behind
        const int32_t ix = x - 42, iy = y - 11;
        if (225 * ix * ix + 484 * iy * iy < 30625) {      /* (d < 1.03: 225 ix^2 + 484 iy^2 < 1.03^2 x 4 x 11^2 x 7.5^2) */
        const float dx = (fx - 42.0f) / 11.0f, dy = (fy - 11.0f) / 7.5f, d = fm_sqrtf(dx * dx + dy * dy);
        if (d < 1.0f) {
            float a = sc_fx_atan2(dy, dx) * (180.0f / FX_PI) - f * 90.0f;
            while (a < 0.0f) a += 360.0f;
            while (a >= 360.0f) a -= 360.0f;
            if (d < 0.38f) { static const uint8_t L[3] = {FXC_R, FXC_Y, FXC_V}; return d < 0.1f ? FXC_K : L[(int32_t)(a / 120.0f) % 3]; }
            if (d > 0.8f) return a < 60.0f || (a >= 180.0f && a < 240.0f) ? FXC_W : FXC_w;
            return (int32_t)(d * 10.0f) % 2 ? FXC_N : FXC_K;
        }
        }
        if (x >= 4 && x < 42) {
            const float half = c->col[x], t = (float)(42 - x) / 38.0f, u0 = fm_fabsf(fy - 11.0f);
            if (u0 <= half) {
                const float u = u0 / (half > 0.5f ? half : 0.5f);
                return t < 0.25f && u < 0.5f ? FXC_W : t < 0.5f && u < 0.8f ? FXC_Y : t < 0.8f ? FXC_O : FXC_R;
            }
        }
        return 0u;
    }
    case SC_FX_PULSE: {                                   // 54 x 100: two thick rings moving out 5 px a frame (a stack's)
        const int32_t ix = x - 2, iy = y - 50, n144 = 144 * ix * ix + 100 * iy * iy, r0 = 10 + 5 * (int32_t)c->f;
        if (ix <= 0 || n144 < 144 * (r0 - 1) * (r0 - 1) || n144 > 36 * (2 * r0 + 49) * (2 * r0 + 49))
            return 0u;                                    /* (144 rho^2: off both rings, r0 - 1 .. r0 + 20 + 4.5) */
        const float dx = fx - 2.0f, dy = (fy - 50.0f) / 1.2f, rho = fm_sqrtf(dx * dx + dy * dy);
        int32_t k;
        if (dx <= 0.0f || fm_fabsf(dy) > dx * 1.6003f) return 0u;   // (the arcs: +-58 degrees)
        for (k = 1; k >= 0; k--) {
            const int32_t r = 10 + 20 * k + 5 * (int32_t)c->f, w = sc_fx_round(rho) - r;
            if (w >= 0 && w <= 3) {
                static const uint8_t C[3][4] = {{FXC_W, FXC_W, FXC_Y, FXC_O}, {FXC_Y, FXC_Y, FXC_O, FXC_R}, {FXC_O, FXC_O, FXC_R, FXC_R}};
                if (c->f & 1u) return w < 2 ? FXC_W : FXC_Y;   // (every other frame a hit's flash: white-hot, outlined
                                                               //  black by the drawer: the waves read over any venue)
                return C[r < 24 ? 0 : r < 40 ? 1 : 2][w];
            }
        }
        return 0u;
    }
    case SC_FX_BLAST: {                                   // 64 x 48: the ball, its flame tail, a ring round it
        const int32_t r = 16 + 2 * (int32_t)c->f, ix = x - 44, iy = y - 24;
        if (ix > 0) {   // (the ring last: over the ball; rho^2 = ix^2 / 0.81 + iy^2 * 0.64 (+-1 %): only near r looked at)
            const float q = (float)(ix * ix) * 1.2345679f + (float)(iy * iy) * 0.64f;
            if (q > (float)((r - 1) * (r - 1)) && q < (float)((r + 1) * (r + 1))) {
                const float ex = (fx - 44.0f) / 0.9f, ey = (fy - 24.0f) / 1.25f, rho = fm_sqrtf(ex * ex + ey * ey);
                if (ex > 0.0f && fm_fabsf(ey) <= ex * 2.7475f && fm_fabsf(rho - (float)r) < 0.62f) return c->f & 1u ? FXC_W : FXC_B;
            }
        }
        if (169 * ix * ix + 225 * iy * iy <= 54756) {     // (the ball: r <= 1.2, past it d >= r / 1.128 > 1)
            const float d = sc_fx_blob_d(fx, fy, 44.0f, 24.0f, 15.0f, 13.0f, 0.08f, f * 1.6f);
            if (d < 1.0f) return d < 0.42f ? FXC_W : d < 0.72f ? FXC_B : FXC_N;
        }
        if (x >= 10 && x < 40 && y >= 11 && y <= 37) {   // (the tongues' reach: x 40 - 29 .., rows 14 - 3 .. 34 + 3)
            int32_t k;
            for (k = 9; k >= 0; k--) {                    // the tongues of flame (the later over the earlier)
                const int32_t y0 = c->ty[k], L = c->tl[k], dy = y - y0;
                if (x >= 40 - L && x < 40 && dy >= -3 && dy <= 3) {
                    const float t = (float)(40 - x) / (float)L;
                    if ((float)(dy < 0 ? -dy : dy) <= 3.5f * (1.0f - t))
                        return t < 0.25f && dy > -2 && dy < 2 ? FXC_W : t < 0.7f ? FXC_B : FXC_N;
                }
            }
        }
        return 0u;
    }
    case SC_FX_SHOCK: {                                   // 70 x 40: a wall of fire on the ground, embers off it
        int32_t k;
        if (y >= 1 && y <= 9 && x >= 30 && x < 60)
            for (k = 8; k >= 0; k--)
                if (x == c->ex[k] && y == c->ey[k]) return k % 3 ? FXC_Y : FXC_W;
        if (x >= 0 && x < 72) {
            const float h = c->col[x];
            const int32_t yy = 39 - y;
            if (yy >= 0 && yy <= (int32_t)h) {
                const float u = (float)yy / (h > 1.0f ? h : 1.0f);
                return u > 0.86f && x > 34 ? FXC_W : u > 0.55f ? FXC_Y : u > 0.22f ? FXC_O : FXC_R;
            }
        }
        return 0u;
    }
    case SC_FX_ZAP:                                       // 44 x 44: electricity crackling round an NPC (its ATTACK1)
        return sc_fx_zap_at(c->f, x, y);
    case SC_FX_HIT: {                                     // 48 x 48: a starburst growing, then burning out
        static const uint8_t RB[3] = {7, 9, 8}, CS[4] = {FXC_W, FXC_W, FXC_Y, FXC_O};
        const int32_t ix = x - 24, iy = y - 24, n = ix * ix + iy * iy;
        const float dx = fx - 24.0f, dy = fy - 24.0f;
        float t, L;
        if (n > 532) return 0u;                           /* (past every spike: t < 22.5, |q| <= 5) */
        if (c->f < 3u && n < ((int32_t)RB[c->f] + 1) * ((int32_t)RB[c->f] + 1)) {
            const float d = fm_sqrtf(dx * dx + dy * dy) / (float)RB[c->f];
            if (d < 1.0f) return d < 0.6f ? FXC_W : c->f < 2u ? FXC_Y : FXC_O;
        }
        if (sc_fx_spike(c, c->f, dx, dy, &t, &L)) {
            const uint32_t cs = CS[c->f & 3u];
            return t < L * 0.6f ? cs : cs == FXC_W ? FXC_Y : FXC_R;
        }
        return 0u;
    }
    default:
        break;
    }
    return col;
}
#endif
