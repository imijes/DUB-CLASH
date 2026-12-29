// SPDX-License-Identifier: MPL-2.0
// The zoomed stage's effects pass (art.h sc_art_scene_sampled): only the effects' boxes met by a band cleared, drawn
// and sampled. Checked pixel for pixel against the whole-band pass it replaced, over zooms, pans, bands and effects
// (every kind and frame, flipped, at the world's edges, none on the band). Host only: cc -std=c11 -Iapp/ui.
#include <stdio.h>
#include <string.h>
#include "art.h"

static uint16_t ref[240 * 64], got[240 * 64], base[240 * 64], tmp[(241 + 2) * (65 + 2) * 2];

static void ref_fx(uint16_t *dst, sc_art_rect r, const sc_art_scene *sc, sc_art_view v, uint16_t *t)   /* the pass as it was */
{
    sc_art_rect w = { (v.x16 + r.x0 * v.step) >> 16, (v.y16 + (r.y0 - SC_ART_TOP) * v.step) >> 16, 0, 0 };
    int32_t x, y, sw;
    uint32_t i;
    w.x1 = ((v.x16 + (r.x1 - 1) * v.step) >> 16) + 1, w.y1 = ((v.y16 + (r.y1 - 1 - SC_ART_TOP) * v.step) >> 16) + 1;
    sw = w.x1 - w.x0;
    if (!sc->nfx) return;
    for (i = 0; i < (uint32_t)(sw * (w.y1 - w.y0)); i++) t[i] = SC_ART_KEY;
    for (i = 0; i < sc->nfx && i < SC_ART_FX_MAX; i++) sc_art_fx_v(t, w, &sc->fx[i], 0, SC_ART_TOP, 0);
    for (y = r.y0; y < r.y1; y++) {
        const uint16_t *row = t + (((v.y16 + (y - SC_ART_TOP) * v.step) >> 16) - w.y0) * sw;
        uint16_t *d = dst + (y - r.y0) * (r.x1 - r.x0);
        int32_t xs = v.x16 + r.x0 * v.step - (w.x0 << 16);
        for (x = 0; x < r.x1 - r.x0; x++, xs += v.step) { const uint16_t c = row[xs >> 16]; if (c != SC_ART_KEY) d[x] = c; }
    }
}

int main(void)
{
    uint32_t rng = 12345u, cases = 0, bad = 0, drawn = 0, skipped = 0;
    for (uint32_t it = 0; it < 4000u; it++) {
        sc_art_scene sc;
        memset(&sc, 0, sizeof sc);              /* (no cast: keep 0; the backdrop black: sc_art_bg_img unset) */
        rng = rng * 1664525u + 1013904223u;
        const int32_t step = (int32_t)(65536u * 2u / 3u + (rng >> 20) % 24000u);   /* a zoom: 1.5x .. ~2.4x in */
        rng = rng * 1664525u + 1013904223u;
        const int32_t vx = (int32_t)((rng >> 8) % (uint32_t)(240 - 240 * step / 65536)) << 16;
        rng = rng * 1664525u + 1013904223u;
        const int32_t vy = (int32_t)((rng >> 8) % 60u) << 16;
        const sc_art_view v = { vx, vy, step };
        rng = rng * 1664525u + 1013904223u;
        const int32_t y0 = SC_ART_TOP + (int32_t)((rng >> 8) % 140u), x0 = (int32_t)((rng >> 16) % 120u);
        const sc_art_rect r = { x0, y0, x0 + 40 + (int32_t)((rng >> 4) % 80u), y0 + 8 + (int32_t)((rng >> 12) % 24u) };
        rng = rng * 1664525u + 1013904223u;
        sc.nfx = (uint8_t)((rng >> 24) % (SC_ART_FX_MAX + 1u));
        for (uint32_t i = 0; i < sc.nfx; i++) {
            rng = rng * 1664525u + 1013904223u;
            sc.fx[i].f = (uint8_t)((rng >> 8) % SC_FX_FRAMES), sc.fx[i].flip = (uint8_t)(rng >> 31);
            sc.fx[i].x = (int16_t)((int32_t)((rng >> 12) % 280u) - 20), sc.fx[i].y = (int16_t)((int32_t)((rng >> 20) % 250u) - 5);
        }
        const uint32_t n = (uint32_t)((r.x1 - r.x0) * (r.y1 - r.y0));
        for (uint32_t k = 0; k < n; k++) ref[k] = got[k] = (uint16_t)(k * 2654435761u >> 16);   /* (any canvas under it) */
        sc_art_scene sc0 = sc; sc0.nfx = 0;
        memset(tmp, 0, sizeof tmp);             /* (the backdrop leaves the meter's world rows in tmp as they were: */
        sc_art_scene_sampled(ref, r, &sc0, v, tmp, sizeof tmp / sizeof tmp[0]);   /* each run from the same tmp) */
        memcpy(base, ref, n * sizeof ref[0]);
        ref_fx(ref, r, &sc, v, tmp);
        memset(tmp, 0, sizeof tmp);
        sc_art_scene_sampled(got, r, &sc, v, tmp, sizeof tmp / sizeof tmp[0]);
        cases++;
        int any = 0;
        for (uint32_t k = 0; k < n; k++) { if (ref[k] != got[k]) { bad++; break; } }
        for (uint32_t k = 0; k < n && !any; k++) any = ref[k] != base[k];
        if (sc.nfx) { if (any) drawn++; else skipped++; }
    }
    printf("art fx: %u cases, %u with an effect on the band, %u with effects off it: %u differ\n", cases, drawn, skipped, bad);
    if (bad || drawn < 200u || skipped < 200u) { printf("FAIL art fx: the zoomed effects pass differs from the whole-band one\n"); return 1; }
    return 0;
}
