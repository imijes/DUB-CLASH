// SPDX-License-Identifier: MPL-2.0
// The effects drawn in code (ui/fx_draw.h): its fast paths (integer bounds before the float tests, the frame's values
// worked out once) give every pixel of every kind's 4 frames as the code before them did (fx_draw_ref.h), the canvas
// and a 3 px rim round it; sc_art_fx_v's kept frame values (art.h) switch with the frame: frames drawn in turn, back
// and forth, as each drawn alone. Host only.
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "art.h"
#include "fx_draw_ref.h"

static uint16_t a[240 * 240], b[240 * 240];

int main(void)
{
    uint32_t bad = 0, px = 0, q, f, k;
    double tn = 0, tr = 0;
    for (q = 0; q < SC_FX_KINDS; q++)
        for (f = 0; f < 4u; f++) {
            sc_fx_ctx c; ref_fx_ctx r;
            const int32_t cw = SC_FX_CANVAS[q].w, ch = SC_FX_CANVAS[q].h;
            int32_t x, y;
            memset(&c, 0, sizeof c); memset(&r, 0, sizeof r);
            c.kind = r.kind = q, c.f = r.f = f;
            sc_fx_prep(&c, cw); ref_fx_prep(&r, cw);
            for (y = -3; y < ch + 3; y++)
                for (x = -3; x < cw + 3; x++) {
                    const uint32_t n = sc_fx_px(&c, x, y), o = ref_fx_px(&r, x, y);
                    px++;
                    if (n != o && bad++ < 8u) printf("FAIL fx: kind %u frame %u (%d, %d): %u, before %u\n", q, f, x, y, n, o);
                }
            {
                clock_t c0 = clock();
                for (k = 0; k < 20u; k++) for (y = 0; y < ch; y++) for (x = 0; x < cw; x++) a[0] += (uint16_t)sc_fx_px(&c, x, y);
                clock_t c1 = clock();
                for (k = 0; k < 20u; k++) for (y = 0; y < ch; y++) for (x = 0; x < cw; x++) a[0] += (uint16_t)ref_fx_px(&r, x, y);
                tn += (double)(c1 - c0), tr += (double)(clock() - c1);
            }
        }
    {   // the kept values: each frame drawn after another one as when drawn first
        uint32_t miss = 0;
        for (k = 0; k < 3u * SC_FX_FRAMES; k++) {
            const uint32_t fa = (k * 7u) % SC_FX_FRAMES, fb = (k * 13u + 5u) % SC_FX_FRAMES;
            const sc_art_fx_at ea = {(uint8_t)fa, (uint8_t)(k & 1u), 120, 120}, eb = {(uint8_t)fb, 0, 120, 120};
            const sc_art_rect bx = sc_art_fx_box(&ea), rr = {0, SC_ART_TOP, 240, SC_ART_TOP + 200};
            (void)bx;
            memset(a, 0, sizeof a); memset(b, 0, sizeof b);
            sc_art_fx_v(a, rr, &ea, 0, 0, 0);
            sc_art_fx_v(b, rr, &eb, 0, 0, 0);
            memset(b, 0, sizeof b);
            sc_art_fx_v(b, rr, &ea, 0, 0, 0);
            miss += memcmp(a, b, sizeof a) != 0;
        }
        if (miss) { bad++; printf("FAIL fx: %u frames drawn after another frame not as drawn first\n", miss); }
    }
    printf("fx: %u canvas pixels of %u frames, %u differ; the fast paths %.1fx the speed before (host)\n",
           px, SC_FX_KINDS * 4u, bad, tn > 0 ? tr / tn : 0.0);
    return bad != 0;
}
