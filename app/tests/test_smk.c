// SPDX-License-Identifier: MPL-2.0
// The smoke-out's overlay moved into RAM code (engine/smk_px.c): every strip as app.c's code before it (copied here,
// renamed ref_*, 2026-12-28) left it, over random strips, places, seeds, churn times, covers and tilts. Host only.
#include <stdio.h>
#include <string.h>
#include "../engine/smk_px.h"
static uint32_t ref_seed;
static int32_t ref_ease(int32_t u) { return u * u * (768 - 2 * u) >> 16; }
static uint16_t swap16(uint32_t c) { return (uint16_t)(((c >> 8) & 0xFFu) | ((c & 0xFFu) << 8)); }
static uint32_t ref_h(int32_t x, int32_t y, uint32_t s)   /* a lattice point's value, 0..255 */
{
    uint32_t h = (uint32_t)x * 0x27D4EB2Du ^ (uint32_t)y * 0x165667B1u ^ s;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12;
    return h >> 24;
}
static int32_t ref_vn(int32_t X, int32_t Y, uint32_t cs, uint32_t s)   /* value noise at (X, Y) Q8 px, cells 1 << cs px */
{
    const int32_t ix = X >> (8 + cs), iy = Y >> (8 + cs);
    const int32_t fx = ref_ease((X >> cs) & 255), fy = ref_ease((Y >> cs) & 255);
    const int32_t a = (int32_t)ref_h(ix, iy, s), b = (int32_t)ref_h(ix + 1, iy, s);
    const int32_t c = (int32_t)ref_h(ix, iy + 1, s), d = (int32_t)ref_h(ix + 1, iy + 1, s);
    const int32_t top = a + ((b - a) * fx >> 8), bot = c + ((d - c) * fx >> 8);
    return top + ((bot - top) * fy >> 8);
}
/* the octaves' drift, Q8 px a ms of churn (up: + y), and the warp; the sideways signs flipped by the seed */
static const int16_t SMK_VX[3] = {3, -5, 8}, SMK_VY[3] = {6, 11, 18};
static void ref_pt(int32_t ax, int32_t ay, uint32_t ms, uint32_t cov, int32_t tilt, uint8_t *d, uint8_t *sh)
{
    const uint32_t s = ref_seed;
    const int32_t m = (int32_t)ms, sx = s & 1u ? -1 : 1;
    const int32_t ox = (int32_t)(s >> 8 & 0xFFFu) << 8, oy = (int32_t)(s >> 20 & 0xFFFu) << 8;
    const int32_t X = ax << 8, Y = ay << 8;
    const int32_t n1 = ref_vn(X + ox + sx * SMK_VX[0] * m, Y + oy + SMK_VY[0] * m, 6, s);
    const int32_t w = (n1 - 128) * 40;    /* (the warp: +-20 px) */
    const int32_t n2 = ref_vn(X + oy + sx * SMK_VX[1] * m + w, Y + ox + SMK_VY[1] * m - w, 5, s ^ 0x9E3779B9u);
    const int32_t n3 = ref_vn(X + ox + sx * SMK_VX[2] * m - w, Y + oy + SMK_VY[2] * m + w, 4, s ^ 0x7F4A7C15u);
    const int32_t n = (n1 * 4 + n2 * 2 + n3) / 7;
    const int32_t c = (int32_t)cov + ((ay - 160) * tilt >> 8);   /* (the bottom first in, the bottom first clear) */
    int32_t v = (n + c * 3 / 2 - 205) * 2;
    v = v < 0 ? 0 : v > 255 ? 255 : v;
    *d = (uint8_t)v;
    *sh = (uint8_t)((v + n2 + n3 * 2) >> 2);   /* 0..255: lighter where thicker, the fine billows lit */
}
static uint16_t ref_mix(uint16_t c, uint16_t f, uint32_t a)   /* RGB565 c toward f by a / 256 */
{
    const int32_t r = (int32_t)(c >> 11), g = (int32_t)(c >> 5 & 63u), b = (int32_t)(c & 31u);
    const int32_t R = (int32_t)(f >> 11), G = (int32_t)(f >> 5 & 63u), B = (int32_t)(f & 31u);
    return (uint16_t)((r + ((R - r) * (int32_t)a >> 8)) << 11 | (g + ((G - g) * (int32_t)a >> 8)) << 5 | (b + ((B - b) * (int32_t)a >> 8)));
}
#define SMK_RGB(r, g, b) (uint16_t)(((r) >> 3) << 11 | ((g) >> 2) << 5 | ((b) >> 3))
static const uint16_t SMK_SH[16] = {      /* the smoke's shades: a warm dark grey to a pale one */
    SMK_RGB(112, 108, 104), SMK_RGB(120, 116, 111), SMK_RGB(128, 124, 118), SMK_RGB(136, 132, 126),
    SMK_RGB(144, 140, 133), SMK_RGB(152, 148, 141), SMK_RGB(160, 156, 148), SMK_RGB(168, 164, 156),
    SMK_RGB(176, 172, 164), SMK_RGB(184, 180, 171), SMK_RGB(192, 188, 179), SMK_RGB(200, 196, 187),
    SMK_RGB(208, 204, 195), SMK_RGB(216, 212, 203), SMK_RGB(224, 220, 211), SMK_RGB(232, 228, 219)};
static const uint8_t SMK_DITH[4] = {0, 8, 12, 4};   /* (a 2x2 ordered dither between the shades: no bands) */
#define SMK_GW 64u                        /* a strip's grid row: 240 px / 4 + 2 */
static void ref_row(int32_t gx0, uint32_t gw, int32_t gy, uint32_t ms, uint32_t cov, int32_t tilt, uint8_t *d, uint8_t *sh)
{
    for (uint32_t i = 0; i < gw; i++) ref_pt((gx0 + (int32_t)i) * 4, gy * 4, ms, cov, tilt, &d[i], &sh[i]);
}
static void ref_apply(uint16_t *cv_px, uint32_t cv_w, uint32_t cv_h, uint32_t x0, uint32_t y0, uint32_t seed_, uint32_t ms,
                      uint32_t cov, int32_t tilt, uint32_t amax)
{
    ref_seed = seed_;
    if (!cv_w || !cv_h) return;
    const int32_t gx0 = (int32_t)x0 >> 2;
    const uint32_t gw = ((x0 + cv_w - 1u) >> 2) - (uint32_t)gx0 + 2u;
    if (gw > SMK_GW) return;
    uint8_t d0[SMK_GW], d1[SMK_GW], s0[SMK_GW], s1[SMK_GW];
    int32_t gy = (int32_t)y0 >> 2;
    ref_row(gx0, gw, gy, ms, cov, tilt, d0, s0);
    ref_row(gx0, gw, gy + 1, ms, cov, tilt, d1, s1);
    for (uint32_t y = 0; y < cv_h; y++) {
        const int32_t ay = (int32_t)(y0 + y);
        if (ay >> 2 != gy) {              /* the next grid row: the lower one up, a new one under it */
            gy = ay >> 2;
            for (uint32_t i = 0; i < gw; i++) { d0[i] = d1[i]; s0[i] = s1[i]; }
            ref_row(gx0, gw, gy + 1, ms, cov, tilt, d1, s1);
        }
        const uint32_t fy = (uint32_t)ay & 3u;
        uint16_t *row = cv_px + y * cv_w;
        for (uint32_t x = 0; x < cv_w; x++) {
            const uint32_t ax = x0 + x, i = (ax >> 2) - (uint32_t)gx0, fx = ax & 3u;
            const uint32_t top = d0[i] * (4u - fx) + d0[i + 1] * fx, bot = d1[i] * (4u - fx) + d1[i + 1] * fx;
            const uint32_t d = (top * (4u - fy) + bot * fy) >> 4;
            if (!d) continue;
            const uint32_t stp = s0[i] * (4u - fx) + s0[i + 1] * fx, sbt = s1[i] * (4u - fx) + s1[i + 1] * fx;
            const uint32_t sh = ((stp * (4u - fy) + sbt * fy) >> 4) + SMK_DITH[(ax & 1u) | ((uint32_t)ay & 1u) << 1];
            row[x] = swap16(ref_mix(swap16(row[x]), SMK_SH[sh > 255u ? 15u : sh >> 4], (d + (d >> 7)) * amax >> 8));
        }
    }
}

static uint16_t a[240 * 32], b[240 * 32], c[240 * 32];
int main(void)
{
    uint32_t r = 12345u, bad = 0, k, i, lit = 0;
#define RND() (r ^= r << 13, r ^= r >> 17, r ^= r << 5, r)
    for (k = 0; k < 3000u; k++) {
        const uint32_t w = 1u + RND() % 240u, h = 1u + RND() % 30u, x0 = RND() % (241u - w), y0 = RND() % (241u - h);
        const uint32_t seed = RND(), ms = RND() % 20000u, cov = 1u + RND() % 256u, amax = 140u + (cov * cov * 116u >> 16);
        const int32_t g = (int32_t)(cov * (256u - cov) >> 6), tilt = (RND() & 1u ? g : -g) * 2 / 5;
        for (i = 0; i < w * h; i++) a[i] = b[i] = c[i] = (uint16_t)RND();
        ref_apply(a, w, h, x0, y0, seed, ms, cov, tilt, amax);
        sc_smk_apply(b, w, h, x0, y0, seed, ms, cov, tilt, amax);
        if (memcmp(a, b, w * h * 2u)) { if (bad++ < 5u) printf("FAIL smoke: strip %u x %u at (%u, %u): not as before\n", w, h, x0, y0); }
        for (i = 0; i < w * h; i++) lit += b[i] != c[i];
    }
    {   // the cover full (cov 256, tilt 0, amax 256): every px the smoke's alone, whatever was under it (app.c draws
        // nothing under it then: smk_solid)
        uint32_t dep = 0;
        for (k = 0; k < 200u; k++) {
            const uint32_t w = 240u, h = 1u + RND() % 30u, y0 = RND() % (241u - h), seed = RND(), ms = RND() % 20000u;
            for (i = 0; i < w * h; i++) a[i] = (uint16_t)RND(), b[i] = (uint16_t)RND();
            sc_smk_apply(a, w, h, 0, y0, seed, ms, 256u, 0, 256u);
            sc_smk_apply(b, w, h, 0, y0, seed, ms, 256u, 0, 256u);
            dep += memcmp(a, b, w * h * 2u) != 0;
        }
        if (dep) { bad++; printf("FAIL smoke: %u solid strips showed what was under them\n", dep); }
    }
    printf("smoke: 3000 strips (%u px smoked) as before, %u differ\n", lit, bad);
    return bad != 0 || lit == 0u;
}
