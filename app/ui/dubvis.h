// SPDX-License-Identifier: MPL-2.0
// DUB VISION: a MilkDrop / AVS-style feedback picture behind DUB VERSION's NPC while an echo or reverb tail rings.
// My own, after the idea (no MilkDrop code): two 80 x 56 frames of 8-bit brightness, ping-ponged. Each frame the
// last one is read back through a zoom, a turn and a sine warp (inverse mapping, nearest texel), dimmed, then new
// light drawn in (a ring at each echo repeat, sparks for the reverb, a wave line on the beat), and coloured through
// a 256-entry cosine palette (a + b cos(2 pi (c v + d)), a drifting hue). The stage (app.c) shows it 3x, blended over
// the venue's background under the cast. Integer only, flash code (no RAM code), no heap; main loop only.
#ifndef SC_UI_DUBVIS_H
#define SC_UI_DUBVIS_H
#include <stdint.h>

#define SC_DV_W 80u
#define SC_DV_H 56u
#define SC_DV_PRESETS 6u                  // the presets (SC_DV_PRESET), morphing one into the next
#define SC_DV_HOLD  240u                  // a preset's frames before the next morph (~8 s)
#define SC_DV_SCALE 3u                    // screen px a texel (240 x 168: the stage's 166 rows)
#define SC_DV_Y0 32                       // the screen row its top is on (the stage's first)

typedef struct {
    uint8_t  px[2][SC_DV_W * SC_DV_H];    // brightness, ping-pong
    uint16_t pal[256];                    // RGB565
    uint8_t  cur;                         // the frame shown
    uint8_t  hue;                         // the palette's drift (Q8 of a turn)
    uint16_t rot;                         // the turn so far (Q16 of a turn)
    uint32_t frames, rng;
    uint16_t spin;                        // a preset's steady turn so far (Q16 of a turn)
    uint8_t  pa, pb, mt;                  // the preset shown, the one it morphs into, how far (0..SC_DV_MORPH)
    uint16_t hold;                        // frames left on pa before the next morph starts
    uint16_t gain;                        // the palette's brightness, Q8 (256 as ever; HOME's more)
} sc_dubvis;                              // ~9,500 B

// what drives a frame (all 0..256 unless said): the echo's tail, the reverb's, the music's level; ring: an echo
// repeat this frame (its brightness 0..255, 0 none); beat: a beat line this frame; seed: the venue's colours
typedef struct { uint16_t echo, verb, level; uint8_t ring, beat, seed; } sc_dv_in;

// sine, Q14, a turn in 256 steps (a quarter's 65 values)
static const int16_t SC_DV_SIN_Q[65] = {
    0, 402, 804, 1205, 1606, 2006, 2404, 2801, 3196, 3590, 3981, 4370, 4756, 5139, 5520, 5897, 6270, 6639, 7005, 7366,
    7723, 8076, 8423, 8765, 9102, 9434, 9760, 10080, 10394, 10702, 11003, 11297, 11585, 11866, 12140, 12406, 12665,
    12916, 13160, 13395, 13623, 13842, 14053, 14256, 14449, 14635, 14811, 14978, 15137, 15286, 15426, 15557, 15679,
    15791, 15893, 15986, 16069, 16143, 16207, 16261, 16305, 16340, 16364, 16379, 16384 };
static inline int32_t sc_dv_sin(uint32_t a)   // a: Q8 of a turn
{
    a &= 255u;
    const int32_t s = a < 64u ? SC_DV_SIN_Q[a] : a < 128u ? SC_DV_SIN_Q[128u - a] : a < 192u ? -SC_DV_SIN_Q[a - 128u]
                                                                                      : -SC_DV_SIN_Q[256u - a];
    return s;
}
static inline int32_t sc_dv_cos(uint32_t a) { return sc_dv_sin(a + 64u); }

static inline uint16_t sc_dv_rgb(int32_t r, int32_t g, int32_t b)   // 0..255 each
{
    r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
    return (uint16_t)((r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3);
}
// the cosine palette: dark at 0, a hue sweep through the brights; seed and hue turn it
static inline void sc_dv_palette(sc_dubvis *v, uint8_t seed)
{
    static const uint8_t PH[3] = {0, 85, 170};
    for (uint32_t i = 0; i < 256u; i++) {
        const int32_t lum = (int32_t)i;                       // 0..255
        int32_t c[3];
        for (uint32_t k = 0; k < 3u; k++)
            c[k] = 128 + (sc_dv_cos(i * 3u / 4u + PH[k] + v->hue + seed * 53u) >> 7);   // 0..256: a + b cos(...): the brights sweep hues
        const int32_t g = v->gain ? (int32_t)v->gain : 256;
        v->pal[i] = sc_dv_rgb(c[0] * lum * g / 51200, c[1] * lum * g / 51200, c[2] * lum * g / 51200);
    }
}
static inline void sc_dv_init(sc_dubvis *v, uint8_t seed)
{
    for (uint32_t i = 0; i < SC_DV_W * SC_DV_H; i++) v->px[0][i] = v->px[1][i] = 0;
    v->cur = 0, v->hue = 0, v->rot = 0, v->frames = 0, v->rng = 0x2545F491u ^ seed * 0x9E3779B9u;
    v->gain = 256, v->spin = 0, v->pa = v->pb = (uint8_t)(seed % SC_DV_PRESETS), v->mt = 0, v->hold = SC_DV_HOLD;
    sc_dv_palette(v, seed);
}
static inline uint32_t sc_dv_rnd(sc_dubvis *v) { uint32_t x = v->rng; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return v->rng = x; }
static inline void sc_dv_dot(uint8_t *p, int32_t x, int32_t y, uint32_t b)
{
    if ((uint32_t)x >= SC_DV_W || (uint32_t)y >= SC_DV_H) return;
    uint8_t *q = p + (uint32_t)y * SC_DV_W + (uint32_t)x;
    if (*q < b) *q = (uint8_t)b;
}
// the presets (user: all of them, each morphing into the next, picked at random): how the last frame flows into the
// next, and what new light is drawn in. Numbers blend across a morph; the light of both is drawn, each by its share
typedef struct {
    int16_t zoom, zoom_e;                 // Q12 off 1: read nearer the centre (< 0: the picture flows out), the echo's more
    uint8_t swing, warp;                  // the swing's reach (of 256 a turn), the sine warp's (texels, the reverb adds)
    int16_t spin;                         // a steady turn a frame (Q16 of a turn)
    uint8_t keep;                         // the trails' persistence (of 256)
    uint8_t fold;                         // 1: read through a 4-way mirror (the kaleidoscope)
    uint8_t ring, blob, wave, burst, plasma, scope;   // the light drawn in, each 0..255 its strength
} sc_dv_preset;
static const sc_dv_preset SC_DV_PRESET[SC_DV_PRESETS] = {
    /* the first: zoom, swing, warp, rings, blobs, the wave */
    {-120, -220, 6, 1, 0, 216, 0, 255, 255, 255, 0, 0, 0},
    /* TUNNEL: a strong pull out and a steady spin, the rings flying at you */
    {-330, -200, 2, 0, 1400, 226, 0, 255, 120, 0, 0, 0, 0},
    /* KALEIDOSCOPE: four mirrored, a slow turn, blobs and the wave folded into a pattern */
    {-90, -160, 10, 1, 500, 220, 1, 180, 255, 255, 0, 0, 0},
    /* STARBURST: sparks shot out from the centre on the beat, flowing outward */
    {-220, -160, 3, 0, -300, 212, 0, 0, 80, 0, 255, 0, 0},
    /* PLASMA: liquid colour fields, warped hard, the bass pushing them */
    {-40, -80, 4, 4, 200, 214, 0, 0, 0, 0, 0, 255, 0},
    /* SCOPE: a glowing trace (its swing the music's level) smeared into trails */
    {-70, -120, 4, 1, -200, 228, 0, 0, 0, 0, 0, 0, 255},
};
#define SC_DV_MORPH 128u                  // a morph's frames (~4 s at ~30 a second)
static inline int32_t sc_dv_lerp(int32_t a, int32_t b, uint32_t t) { return a + (b - a) * (int32_t)t / (int32_t)SC_DV_MORPH; }
// one frame: the warp of the last into the next, then the new light
static inline void sc_dv_light(sc_dubvis *v, uint8_t *dst, const sc_dv_preset *p, uint32_t share, const sc_dv_in *in)
{   // share: 0..256, this preset's part of the morph
    const int32_t cx = SC_DV_W / 2, cy = SC_DV_H / 2;
    const uint32_t ph = v->frames * 5u;
    uint32_t x, y;
#define SC_DV_S(k) ((uint32_t)(p->k) * share >> 8)
    if (in->ring && SC_DV_S(ring)) {          // an echo repeat: a ring out from the centre
        const uint32_t b = in->ring * SC_DV_S(ring) >> 8;
        for (uint32_t rr = 6u; rr < 9u; rr++)
            for (uint32_t a = 0; a < 256u; a += 2u)
                sc_dv_dot(dst, cx + (sc_dv_cos(a) * (int32_t)rr * 3 / 2 >> 14), cy + (sc_dv_sin(a) * (int32_t)rr >> 14), b);
    }
    if (SC_DV_S(blob))
        for (uint32_t k = in->verb >> 6; k; k--) {   // the reverb: blobs scattered, brighter as it swells
            const uint32_t q = sc_dv_rnd(v), b = (140u + (q >> 24) % 115u) * SC_DV_S(blob) >> 8;
            const int32_t bx = (int32_t)(q % SC_DV_W), by = (int32_t)((q >> 8) % SC_DV_H);
            for (int32_t j = 0; j < 9; j++) sc_dv_dot(dst, bx + j % 3 - 1, by + j / 3 - 1, b);
        }
    if (SC_DV_S(wave) && (in->beat || in->level > 64u)) {   // a wave line across: its height the music's level
        const int32_t a = 2 + (int32_t)in->level * 10 / 256 + (in->beat ? 4 : 0);
        const uint32_t s = SC_DV_S(wave);
        for (x = 0; x < SC_DV_W; x++) {
            const int32_t wy0 = cy + (sc_dv_sin(x * 6u + ph * 3u) * a >> 14);
            sc_dv_dot(dst, (int32_t)x, wy0, (in->beat ? 255u : 170u) * s >> 8);
            sc_dv_dot(dst, (int32_t)x, wy0 + 1, (in->beat ? 230u : 150u) * s >> 8);
        }
    }
    if (SC_DV_S(burst)) {                      // sparks: rays out from the centre, at random turns (a burst on the beat)
        const uint32_t s = SC_DV_S(burst), n = in->beat ? 12u : in->ring ? 4u : in->level > 128u ? 1u : 0u;
        for (uint32_t k = 0; k < n; k++) {
            const uint32_t q = sc_dv_rnd(v), a = q & 255u, len = 12u + (q >> 8) % 26u, b = (200u + (q >> 16) % 55u) * s >> 8;
            for (uint32_t rr = 2u; rr < len; rr++)
                sc_dv_dot(dst, cx + (sc_dv_cos(a) * (int32_t)rr * 3 / 2 >> 14), cy + (sc_dv_sin(a) * (int32_t)rr >> 14), b * (len - rr / 2u) / len);
        }
    }
    if (SC_DV_S(plasma)) {                     // plasma: three sines summed, drifting, the level lifting it
        const uint32_t s = SC_DV_S(plasma), lift = 70u + in->level / 2u + (in->beat ? 40u : 0u);
        for (y = 0; y < SC_DV_H; y++)
            for (x = 0; x < SC_DV_W; x++) {
                const int32_t f = sc_dv_sin(x * 5u + ph) + sc_dv_sin(y * 7u + ph * 2u) + sc_dv_sin((x + y) * 3u + ph * 3u / 2u);   // +-3 x Q14
                const uint32_t b = (uint32_t)(f + 3 * 16384) * lift / (6u * 16384u) * s >> 8;
                sc_dv_dot(dst, (int32_t)x, (int32_t)y, b);
            }
    }
    if (SC_DV_S(scope)) {                      // a scope's trace: a Lissajous loop, its size the music's level
        const uint32_t s = SC_DV_S(scope);
        const int32_t ax = 10 + (int32_t)in->level * 24 / 256 + (in->beat ? 6 : 0), ay = 6 + (int32_t)in->level * 16 / 256;
        for (uint32_t a = 0; a < 256u; a++) {
            const int32_t px = cx + (sc_dv_sin(a * 3u + ph) * ax >> 14), py = cy + (sc_dv_sin(a * 2u + ph / 2u) * ay >> 14);
            sc_dv_dot(dst, px, py, 230u * s >> 8);
        }
    }
#undef SC_DV_S
}
static inline void sc_dv_step(sc_dubvis *v, const sc_dv_in *in)
{
    const uint8_t *src = v->px[v->cur];
    uint8_t *dst = v->px[v->cur ^ 1u];
    const int32_t cx = SC_DV_W / 2, cy = SC_DV_H / 2;
    const sc_dv_preset *pa = &SC_DV_PRESET[v->pa % SC_DV_PRESETS], *pb = &SC_DV_PRESET[v->pb % SC_DV_PRESETS];
    const uint32_t t = v->mt;                 // 0..SC_DV_MORPH: pa to pb
    // the echo zooms in (the rings fly out) and turns; the reverb warps; each the presets' blend
    const int32_t zoom = 4096 + sc_dv_lerp(pa->zoom, pb->zoom, t) + sc_dv_lerp(pa->zoom_e, pb->zoom_e, t) * (int32_t)in->echo / 256;
    v->rot = (uint16_t)(v->rot + 90u + in->echo * 3u + (in->beat ? 600u : 0u));
    v->spin = (uint16_t)(v->spin + sc_dv_lerp(pa->spin, pb->spin, t));
    const uint32_t ang = ((uint32_t)(sc_dv_sin(v->rot >> 8) * sc_dv_lerp(pa->swing, pb->swing, t) >> 14) + (v->spin >> 8)) & 255u;
    const int32_t ca = sc_dv_cos(ang) * zoom >> 14, sa = sc_dv_sin(ang) * zoom >> 14;   // Q12
    const int32_t amp = sc_dv_lerp(pa->warp, pb->warp, t) + (int32_t)in->verb * 3 / 256;   // texels
    const uint32_t ph = v->frames * 5u;
    uint32_t keep = (uint32_t)sc_dv_lerp(pa->keep, pb->keep, t) + in->echo * 32u / 256u + in->verb * 6u / 256u;
    if (keep > 254u) keep = 254u;            // (255 and up: the box's sum past a byte)
    const int fold = (t < SC_DV_MORPH / 2u ? pa : pb)->fold;   // (the mirror: on or off at the morph's middle)
    int8_t wx[SC_DV_H], wy[SC_DV_W];
    uint32_t x, y;
    for (y = 0; y < SC_DV_H; y++) wx[y] = (int8_t)(sc_dv_sin(y * 9u + ph) * amp >> 14);
    for (x = 0; x < SC_DV_W; x++) wy[x] = (int8_t)(sc_dv_cos(x * 7u + ph) * amp >> 14);
    for (y = 0; y < SC_DV_H; y++) {
        const int32_t dy = (int32_t)y - cy;
        uint8_t *d = dst + y * SC_DV_W;
        for (x = 0; x < SC_DV_W; x++) {
            const int32_t dx = (int32_t)x - cx;
            int32_t u = cx + ((ca * dx - sa * dy) >> 12) + wx[y], w = cy + ((sa * dx + ca * dy) >> 12) + wy[x];
            if (fold) {                       // the kaleidoscope: each quarter read from the top left one, mirrored
                if (u > cx) u = 2 * cx - u;
                if (w > cy) w = 2 * cy - w;
            }
            u = u < 0 ? 0 : u >= (int32_t)SC_DV_W - 1 ? (int32_t)SC_DV_W - 2 : u;
            w = w < 0 ? 0 : w >= (int32_t)SC_DV_H - 1 ? (int32_t)SC_DV_H - 2 : w;
            {   /* a 2 x 2 box read back: the trails blur as they flow (MilkDrop's soft look) */
                const uint8_t *q = src + (uint32_t)w * SC_DV_W + (uint32_t)u;
                d[x] = (uint8_t)(((uint32_t)q[0] + q[1] + q[SC_DV_W] + q[SC_DV_W + 1u]) * keep >> 10);
            }
        }
    }
    {
        const uint32_t sb = t * 256u / SC_DV_MORPH;
        sc_dv_light(v, dst, pa, 256u - sb, in);
        if (v->pb != v->pa) sc_dv_light(v, dst, pb, sb, in);
    }
    if (v->pa != v->pb) {                     // morphing: on to pb, then held there
        if (++v->mt >= SC_DV_MORPH) v->pa = v->pb, v->mt = 0, v->hold = SC_DV_HOLD;
    } else if (v->hold) v->hold--;
    else v->pb = (uint8_t)((v->pa + 1u + sc_dv_rnd(v) % (SC_DV_PRESETS - 1u)) % SC_DV_PRESETS), v->mt = 0;   // the next, at random
    v->cur ^= 1u;
    v->frames++;
    if ((v->frames & 3u) == 0u) { v->hue = (uint8_t)(v->hue + 4u + in->verb / 48u + (in->beat ? 8u : 0u)); sc_dv_palette(v, in->seed); }
}
// a band of the screen (rect r, its px in dst, row-major, byte-swapped as the canvas keeps them) blended with the picture: a, 0..32 the whole blend, each
// texel's own by its brightness (dark ones let the venue through, bright ones replace it)
// the picture over the rectangle, a / 32 of it (32: whole, a backdrop on black); dst as sc_dv_blend's
// ...stretched over the screen rows top..top + rows (HOME's scene: 208 rows, not the stage's 168)
static inline void sc_dv_mix_rows(const sc_dubvis *v, uint16_t *dst, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t a,
                                  int32_t top, int32_t rows)
{
    const uint8_t *p = v->px[v->cur];
    for (int32_t y = y0; y < y1; y++) {
        int32_t ty = (y - top) * (int32_t)SC_DV_H / rows;
        uint16_t *dd = dst + (y - y0) * (x1 - x0);
        ty = ty < 0 ? 0 : ty >= (int32_t)SC_DV_H ? (int32_t)SC_DV_H - 1 : ty;
        const uint8_t *row = p + (uint32_t)ty * SC_DV_W;
        for (int32_t x = x0; x < x1; x++, dd++) {
            const uint32_t c = v->pal[row[(uint32_t)x / SC_DV_SCALE]];
            if (a >= 32u) { *dd = (uint16_t)(c >> 8 | c << 8); continue; }
            const uint32_t o = (uint32_t)(uint16_t)(*dd >> 8 | *dd << 8);
            const uint32_t s = (o | o << 16) & 0x07E0F81Fu, n = (c | c << 16) & 0x07E0F81Fu;
            const uint32_t m = ((s * (32u - a) + n * a) >> 5) & 0x07E0F81Fu, r = (m | m >> 16) & 0xFFFFu;
            *dd = (uint16_t)(r >> 8 | r << 8);
        }
    }
}
static inline void sc_dv_mix(const sc_dubvis *v, uint16_t *dst, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t a)
{
    sc_dv_mix_rows(v, dst, x0, y0, x1, y1, a, SC_DV_Y0, (int32_t)(SC_DV_H * SC_DV_SCALE));
}
// ...stretched over the screen rows top..top + rows (HOME's scene: 208 rows, not the stage's 168)
static inline void sc_dv_blend_rows(const sc_dubvis *v, uint16_t *dst, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t a,
                                    int32_t top, int32_t rows)
{
    const uint8_t *p = v->px[v->cur];
    if (!a) return;
    for (int32_t y = y0; y < y1; y++) {
        const int32_t ty = (y - top) * (int32_t)SC_DV_H / rows;
        uint16_t *d = dst + (y - y0) * (x1 - x0);
        if (ty < 0 || ty >= (int32_t)SC_DV_H) continue;
        const uint8_t *row = p + (uint32_t)ty * SC_DV_W;
        for (int32_t x = x0; x < x1; x++, d++) {
            const uint32_t b = row[(uint32_t)x / SC_DV_SCALE];
            const uint32_t k = a * (8u + b) / 263u;          // 0..32: the texel's share (dark: the venue)
            if (!k) continue;
            const uint32_t c = v->pal[b], o = (uint32_t)(uint16_t)(*d >> 8 | *d << 8);   /* (the canvas: byte-swapped, the LCD's) */
            const uint32_t s = (o | o << 16) & 0x07E0F81Fu, n = (c | c << 16) & 0x07E0F81Fu;
            const uint32_t m = ((s * (32u - k) + n * k) >> 5) & 0x07E0F81Fu, r = (m | m >> 16) & 0xFFFFu;
            *d = (uint16_t)(r >> 8 | r << 8);
        }
    }
}
static inline void sc_dv_blend(const sc_dubvis *v, uint16_t *dst, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t a)
{
    sc_dv_blend_rows(v, dst, x0, y0, x1, y1, a, SC_DV_Y0, (int32_t)(SC_DV_H * SC_DV_SCALE));
}
static inline uint16_t sc_dv_hue(uint32_t h)   // a full-saturation colour round the wheel (h: Q8 of a turn)
{
    const uint32_t seg = (h & 255u) * 6u, f = seg & 255u, q = 255u - f;
    uint32_t r, g, b;
    switch (seg >> 8) {
    case 0: r = 255, g = f, b = 0; break;
    case 1: r = q, g = 255, b = 0; break;
    case 2: r = 0, g = 255, b = f; break;
    case 3: r = 0, g = q, b = 255; break;
    case 4: r = f, g = 0, b = 255; break;
    default: r = 255, g = 0, b = q; break;
    }
    return sc_dv_rgb((int32_t)r, (int32_t)g, (int32_t)b);
}
// the picture as light round a point (the map's sound systems): 1:1 texels, its centre at (cx, cy) in screen px, into
// a band of the canvas (its rows by0.., h of them, 240 wide, byte-swapped), an oval mask fading to its rim (rx, ry px:
// at most half the field); pal_off turns its colours (each camp its own)
#define SC_DV_GLOW_GAIN 512u   // the map's party light, Q8: 2x (the morphing presets' centres darker than the one
                               // field before: the camps' light faint, user)
static inline void sc_dv_glow(const sc_dubvis *v, uint16_t *dst, int32_t by0, int32_t h, int32_t cx, int32_t cy,
                              int32_t rx, int32_t ry, uint32_t a, uint32_t pal_off)
{
    const uint8_t *p = v->px[v->cur];
    if (!a) return;
    for (int32_t dy = -ry; dy <= ry; dy++) {
        const int32_t sy = cy + dy - by0, ty = (int32_t)SC_DV_H / 2 + dy;
        if (sy < 0 || sy >= h || ty < 0 || ty >= (int32_t)SC_DV_H) continue;
        const uint8_t *row = p + (uint32_t)ty * SC_DV_W;
        uint16_t *d = dst + sy * 240;
        for (int32_t dx = -rx; dx <= rx; dx++) {
            const int32_t sx = cx + dx, tx = (int32_t)SC_DV_W / 2 + dx;
            const int32_t f = 256 - (dx * dx * 256 / (rx * rx) + dy * dy * 256 / (ry * ry));   // (256 centre .. 0 rim)
            if (f <= 0 || sx < 0 || sx >= 240 || tx < 0 || tx >= (int32_t)SC_DV_W) continue;
            {
                const uint32_t b = row[tx], bb = b * SC_DV_GLOW_GAIN / 256u > 255u ? 255u : b * SC_DV_GLOW_GAIN / 256u;
                const uint32_t k = a * bb / 255u * (uint32_t)(f > 160 ? 256 : f * 8 / 5) / 256u;   // 0..32
                if (k < 2u) continue;
                {   /* light: added (saturating), not painted over: dark trees lit, the stack's colours kept */
                    const uint32_t c = sc_dv_hue(b / 2u + pal_off + v->frames * 3u), o = (uint32_t)(uint16_t)(d[sx] >> 8 | d[sx] << 8);
                    uint32_t r = (o >> 11) + ((c >> 11) * k >> 5), g = (o >> 5 & 63u) + ((c >> 5 & 63u) * k >> 5),
                             bl = (o & 31u) + ((c & 31u) * k >> 5);
                    r = r > 31u ? 31u : r, g = g > 63u ? 63u : g, bl = bl > 31u ? 31u : bl;
                    {
                        const uint32_t w = r << 11 | g << 5 | bl;
                        d[sx] = (uint16_t)(w >> 8 | w << 8);
                    }
                }
            }
        }
    }
}
#endif
