// SPDX-License-Identifier: MPL-2.0
// The smoke-out's overlay: smk_px.h.
#include "smk_px.h"
#include "hot.h"

SC_HOT static int32_t ease(int32_t u) { return u * u * (768 - 2 * u) >> 16; }   /* smoothstep, Q8 (art.h sc_art_ease) */
SC_HOT static uint32_t hash(int32_t x, int32_t y, uint32_t s)   /* a lattice point's value, 0..255 */
{
    uint32_t h = (uint32_t)x * 0x27D4EB2Du ^ (uint32_t)y * 0x165667B1u ^ s;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12;
    return h >> 24;
}
SC_HOT static int32_t vn(int32_t X, int32_t Y, uint32_t cs, uint32_t s)   /* value noise at (X, Y) Q8 px, cells 1 << cs px */
{
    const int32_t ix = X >> (8 + cs), iy = Y >> (8 + cs);
    const int32_t fx = ease((X >> cs) & 255), fy = ease((Y >> cs) & 255);
    const int32_t a = (int32_t)hash(ix, iy, s), b = (int32_t)hash(ix + 1, iy, s);
    const int32_t c = (int32_t)hash(ix, iy + 1, s), d = (int32_t)hash(ix + 1, iy + 1, s);
    const int32_t top = a + ((b - a) * fx >> 8), bot = c + ((d - c) * fx >> 8);
    return top + ((bot - top) * fy >> 8);
}
/* the octaves' drift, Q8 px a ms of churn (up: + y), and the warp; the sideways signs flipped by the seed */
static const int16_t VX[3] = {3, -5, 8}, VY[3] = {6, 11, 18};
SC_HOT static void pt(int32_t ax, int32_t ay, uint32_t s, uint32_t ms, uint32_t cov, int32_t tilt, uint8_t *d, uint8_t *sh)
{
    const int32_t m = (int32_t)ms, sx = s & 1u ? -1 : 1;
    const int32_t ox = (int32_t)(s >> 8 & 0xFFFu) << 8, oy = (int32_t)(s >> 20 & 0xFFFu) << 8;
    const int32_t X = ax << 8, Y = ay << 8;
    const int32_t n1 = vn(X + ox + sx * VX[0] * m, Y + oy + VY[0] * m, 6, s);
    const int32_t w = (n1 - 128) * 40;    /* (the warp: +-20 px) */
    const int32_t n2 = vn(X + oy + sx * VX[1] * m + w, Y + ox + VY[1] * m - w, 5, s ^ 0x9E3779B9u);
    const int32_t n3 = vn(X + ox + sx * VX[2] * m - w, Y + oy + VY[2] * m + w, 4, s ^ 0x7F4A7C15u);
    const int32_t n = (n1 * 4 + n2 * 2 + n3) / 7;
    const int32_t c = (int32_t)cov + ((ay - 160) * tilt >> 8);   /* (the bottom first in, the bottom first clear) */
    int32_t v = (n + c * 3 / 2 - 205) * 2;
    v = v < 0 ? 0 : v > 255 ? 255 : v;
    *d = (uint8_t)v;
    *sh = (uint8_t)((v + n2 + n3 * 2) >> 2);   /* 0..255: lighter where thicker, the fine billows lit */
}
SC_HOT static void grow(int32_t gx0, uint32_t gw, int32_t gy, uint32_t s, uint32_t ms, uint32_t cov, int32_t tilt, uint8_t *d, uint8_t *sh)
{
    for (uint32_t i = 0; i < gw; i++) pt((gx0 + (int32_t)i) * 4, gy * 4, s, ms, cov, tilt, &d[i], &sh[i]);
}
SC_HOT static uint16_t sw(uint32_t c) { return (uint16_t)(((c >> 8) & 0xFFu) | ((c & 0xFFu) << 8)); }
SC_HOT static uint16_t mix(uint16_t c, uint16_t f, uint32_t a)   /* RGB565 c toward f by a / 256 */
{
    const int32_t r = (int32_t)(c >> 11), g = (int32_t)(c >> 5 & 63u), b = (int32_t)(c & 31u);
    const int32_t R = (int32_t)(f >> 11), G = (int32_t)(f >> 5 & 63u), B = (int32_t)(f & 31u);
    return (uint16_t)((r + ((R - r) * (int32_t)a >> 8)) << 11 | (g + ((G - g) * (int32_t)a >> 8)) << 5 | (b + ((B - b) * (int32_t)a >> 8)));
}
#define RGB(r, g, b) (uint16_t)(((r) >> 3) << 11 | ((g) >> 2) << 5 | ((b) >> 3))
static const uint16_t SH[16] = {          /* the smoke's shades: a warm dark grey to a pale one */
    RGB(112, 108, 104), RGB(120, 116, 111), RGB(128, 124, 118), RGB(136, 132, 126),
    RGB(144, 140, 133), RGB(152, 148, 141), RGB(160, 156, 148), RGB(168, 164, 156),
    RGB(176, 172, 164), RGB(184, 180, 171), RGB(192, 188, 179), RGB(200, 196, 187),
    RGB(208, 204, 195), RGB(216, 212, 203), RGB(224, 220, 211), RGB(232, 228, 219)};
static const uint8_t DITH[4] = {0, 8, 12, 4};   /* (a 2x2 ordered dither between the shades: no bands) */

SC_HOT void sc_smk_apply(uint16_t *px, uint32_t w, uint32_t h, uint32_t x0, uint32_t y0, uint32_t s, uint32_t ms,
                         uint32_t cov, int32_t tilt, uint32_t amax)
{
    const int32_t gx0 = (int32_t)x0 >> 2;
    const uint32_t gw = ((x0 + w - 1u) >> 2) - (uint32_t)gx0 + 2u;
    if (!w || !h || gw > SC_SMK_GW) return;
    uint8_t d0[SC_SMK_GW], d1[SC_SMK_GW], s0[SC_SMK_GW], s1[SC_SMK_GW];
    int32_t gy = (int32_t)y0 >> 2;
    grow(gx0, gw, gy, s, ms, cov, tilt, d0, s0);
    grow(gx0, gw, gy + 1, s, ms, cov, tilt, d1, s1);
    for (uint32_t y = 0; y < h; y++) {
        const int32_t ay = (int32_t)(y0 + y);
        if (ay >> 2 != gy) {              /* the next grid row: the lower one up, a new one under it */
            gy = ay >> 2;
            for (uint32_t i = 0; i < gw; i++) { d0[i] = d1[i]; s0[i] = s1[i]; }
            grow(gx0, gw, gy + 1, s, ms, cov, tilt, d1, s1);
        }
        const uint32_t fy = (uint32_t)ay & 3u;
        uint16_t *row = px + y * w;
        uint32_t ld[SC_SMK_GW], ls[SC_SMK_GW];    /* the grid rows blended down to this row once (exact: the bilinear
                                                   * blend's terms regrouped), then stepped across each 4 px cell */
        uint32_t any = 0;
        for (uint32_t i = 0; i < gw; i++) {
            ld[i] = d0[i] * (4u - fy) + d1[i] * fy, ls[i] = s0[i] * (4u - fy) + s1[i] * fy;
            any |= ld[i];
        }
        if (!any) continue;                   /* (no smoke on the row) */
        const uint32_t dy = ((uint32_t)ay & 1u) << 1;
        for (uint32_t x = 0; x < w;) {
            const uint32_t ax = x0 + x, i = (ax >> 2) - (uint32_t)gx0;
            uint32_t fx = ax & 3u, n = 4u - fx;
            if (n > w - x) n = w - x;
            if (!ld[i] && !ld[i + 1]) { x += n; continue; }   /* (a clear cell: every px of it d 0) */
            const int32_t dd = (int32_t)ld[i + 1] - (int32_t)ld[i], ds = (int32_t)ls[i + 1] - (int32_t)ls[i];
            int32_t vd = (int32_t)(ld[i] * 4u) + dd * (int32_t)fx, vs = (int32_t)(ls[i] * 4u) + ds * (int32_t)fx;
            for (; n; n--, x++, fx++, vd += dd, vs += ds) {
                const uint32_t d = (uint32_t)vd >> 4;
                if (!d) continue;
                const uint32_t sh = ((uint32_t)vs >> 4) + DITH[((x0 + x) & 1u) | dy];
                const uint32_t a = (d + (d >> 7)) * amax >> 8;
                const uint16_t f = SH[sh > 255u ? 15u : sh >> 4];
                row[x] = a >= 256u ? sw(f) : sw(mix(sw(row[x]), f, a));   /* (a = 256: mix gives f itself) */
            }
        }
    }
}
