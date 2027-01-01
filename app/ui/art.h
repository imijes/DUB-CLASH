// SPDX-License-Identifier: MPL-2.0
// The Clash stage's art, unpacked from flash into the canvas (clash_art.h: 4 bits a pixel, rows 26..31 not stored):
// the background and its cast, each character playing a clip of cropped, run-length coded frames, and the dirty
// rectangle of a step, drawn in bands of at most SC_ART_REDRAW_PX.
// Pure: no heap, no state, no I/O. Main loop only, never the render.
#ifndef SC_UI_ART_H
#define SC_UI_ART_H
#include <stdint.h>
#include "clash_art.h"
#include "home_art.h"
#include "clash_bg.h"
#include "gest_art.h"
#include "fx_art.h"
#include "fx_draw.h"   // (the effects drawn in code)
// HOME's clip buffer (sc_home_mem.clip): HOME's largest clip, or the stage cast's slots if more (its NPCs' attacks)
#define SC_HOME_CLIP_BUF (SC_HOME_CLIP_MAX > SC_ART_SLOTS_BYTES ? SC_HOME_CLIP_MAX : SC_ART_SLOTS_BYTES)
#include "../engine/budgets.h"
#include "../engine/inflate.h"
#define SC_ART_W 240
#define SC_ART_MTR0 26   // the meter strip's rows (meter.h): never drawn by the art
#define SC_ART_MTR1 32
_Static_assert(sizeof SC_ART_Z + sizeof SC_ART_FPACK + sizeof SC_ART_SLOT + sizeof SC_ART_SLOT_LEN + sizeof SC_ART_FRAME + sizeof SC_ART_CLIP + sizeof SC_ART_SEQ
               + sizeof SC_ART_IDLE + sizeof SC_ART_PAL + sizeof SC_ART_PAL_DIM + sizeof SC_ART_LAYER + sizeof SC_ART_FLAY + sizeof SC_ART_LPX
               + sizeof SC_HOME_Z + sizeof SC_HOME_PACK + sizeof SC_BOOT_PACK + sizeof SC_HOME_FRAME + sizeof SC_HOME_SEQ + sizeof SC_BOOT_FRAME
               + sizeof SC_GEST_ICON + sizeof SC_FX_KIND + sizeof SC_FX_FRAME + sizeof SC_FX_CANVAS <= SC_ART_BYTES,
               "the art (the stage's, the Home scene's, the opening scene's) over SC_ART_BYTES");
_Static_assert(SC_ART_FRAMES <= 255u && SC_ART_HUD_Y <= 240u && SC_ART_REDRAW_PX >= 240u, "the art's tables");
typedef struct { int32_t x0, y0, x1, y1; } sc_art_rect;
// a pass over the background as drawn, before the cast goes on (0: none; app.c's DUB VISION), the band's px and rect
static void (*sc_art_bg_post)(uint16_t *dst, sc_art_rect r);
static void (*sc_home_bg_post)(uint16_t *dst, sc_art_rect r);   // HOME's: after its backdrop, under Player1 (0: none)
static uint8_t sc_home_bg_skip;          // HOME: its backdrop not drawn (black: DUB VISION over all of it, sc_home_bg_post)
static uint16_t sc_home_zoom = 256;      // HOME: Player1 drawn at this, Q8 (256 1:1), about its feet, slid by sc_home_zoom_cx
static int16_t sc_home_zoom_cx = -1;     // ...its centre's x then (-1: its own)
static uint8_t sc_art_bg_skip;          // 1: the backdrop not drawn (all of it covered after, by sc_art_bg_post: app.c FOREST SOUND zoomed)
static int32_t sc_art_nudge_x16, sc_art_nudge_y16;   // the camera's drift, 16.16 world px (app.c FOREST SOUND zoomed; 0 else)
static void (*sc_art_fg_post)(uint16_t *dst, sc_art_rect r);   // (over the cast, under the effect objects: the app's energy fx)

static inline uint32_t sc_art_px(const uint8_t *row, uint32_t x) { return x & 1u ? row[x >> 1] & 15u : row[x >> 1] >> 4; }

/* ---- mirroring, one scheme for every scene (BOOT, HOME, CLASH): a sprite turned to face the other way costs no art.
 * Its pixels: the drawers below take a flip and read each row from its right end (sc_art_px4_vf for 4 bpp boxes, BOOT
 * and HOME; sc_art_rle_vf for the stage's runs). Its place: sc_art_mirror_x, its box mirrored about a column, given
 * doubled (axis2) so a half-pixel axis works: the screen's centre is SC_ART_W, an anchor ax is 2 * ax, a box's own
 * centre x0 + x1. Each scene's switch: BOOT a flip per draw (app.c IN_FLIP), HOME SC_HOME_FLIP, CLASH SC_ART_FLIP (a
 * bit a character, each about its idle's centre). */
// a 4 bpp box (rows of (w + 1) / 2 bytes, even x high) with its top left at screen (bx, by), over dst (screen rect r):
// clipped to r, index 0 transparent unless opaque, in pal; flip: mirrored left to right in its box (each row read from
// its right end: the same pixels, no other copy stored)
static inline void sc_art_px4_vf(uint16_t *dst, sc_art_rect r, int32_t bx, int32_t by, int32_t w, int32_t h,
                                 const uint8_t *px, const uint16_t *pal, int opaque, int flip)
{
    const int32_t stride = (w + 1) / 2;
    int32_t x0 = bx > r.x0 ? bx : r.x0, x1 = bx + w < r.x1 ? bx + w : r.x1, y0 = by > r.y0 ? by : r.y0, y1 = by + h < r.y1 ? by + h : r.y1;
    for (int32_t y = y0; y < y1; y++) {
        const uint8_t *row = px + (uint32_t)((y - by) * stride);
        uint16_t *d = dst + (y - r.y0) * (r.x1 - r.x0) - r.x0;
        if (flip)
            for (int32_t x = x0; x < x1; x++) {
                const uint32_t c = sc_art_px(row, (uint32_t)(bx + w - 1 - x));
                if (c || opaque) d[x] = pal[c];
            }
        else
            for (int32_t x = x0; x < x1; x++) {
                const uint32_t c = sc_art_px(row, (uint32_t)(x - bx));
                if (c || opaque) d[x] = pal[c];
            }
    }
}
static inline void sc_art_px4_v(uint16_t *dst, sc_art_rect r, int32_t bx, int32_t by, int32_t w, int32_t h,
                                const uint8_t *px, const uint16_t *pal, int opaque)
{
    sc_art_px4_vf(dst, r, bx, by, w, h, px, pal, opaque, 0);
}
static inline int32_t sc_art_mirror_x(int32_t x, int32_t w, int32_t axis2, int flip) { return flip ? axis2 - x - w : x; }
#ifndef SC_ART_FLIP
#define SC_ART_FLIP 0u           // CLASH: a bit a character (1u << SC_ART_PLAYER1 ...): mirrored on the stage
#endif

// the stage: screen rows SC_ART_TOP .. SC_ART_HUD_Y - 1, each a view of the world (the 240 x 240 art). An integer
// view: world (ox, oy) at screen (0, SC_ART_TOP), each world px a 2^s square (s 0 or 1); s 0 at (0, SC_ART_TOP) is
// the world itself, every row of it (the sky's rows above the stage too)
#define SC_ART_TOP SC_ART_MTR1
#define SC_ART_STAGE_H ((int32_t)SC_ART_HUD_Y - SC_ART_TOP)

// the stage's backdrop: a venue's, unpacked whole (every row, 240 x 240 at 4 bpp: clash_bg.h), set by the caller as the
// page needs it (app.c stage_bg_sync); 0: none (blank). clash_art.h's own SC_ART_BG is no longer drawn (its rows are
// NPC3's venue, packed; sizeof only, so not linked)
static const uint8_t *sc_art_bg_img;
/* the venue's speaker cones (world px: their centres, radii), the backdrop's own: pushed by an NPC's ATTACK1 (app.c
 * cone_turn), each read through a lens while sc_art_cone_a is not 0: its middle magnified (+: the cone out) or shrunk
 * (-: in) by a / 256 at the centre, nothing at its rim; flipped each few ms, they vibrate. 0: the backdrop as it is */
typedef struct { uint8_t x, y, r; } sc_art_cone;
static const sc_art_cone *sc_art_cones;
static uint32_t sc_art_ncones;
static int32_t sc_art_cone_a;
static inline uint32_t sc_art_cone_px(int32_t wx, int32_t wy)   // the backdrop's index at world (wx, wy), the cones' lens on
{
    for (uint32_t i = 0; i < sc_art_ncones; i++) {
        const sc_art_cone *c = &sc_art_cones[i];
        const int32_t dx = wx - c->x, dy = wy - c->y, r2 = (int32_t)c->r * c->r, d2 = dx * dx + dy * dy;
        if (d2 < r2) {
            const int32_t k = 256 - sc_art_cone_a * (r2 - d2) / r2;   /* (the source's scale: < 256 the middle bigger) */
            wx = c->x + (dx * k + (dx < 0 ? -128 : 128)) / 256, wy = c->y + (dy * k + (dy < 0 ? -128 : 128)) / 256;
            break;
        }
    }
    return sc_art_px(sc_art_bg_img + (uint32_t)wy * (SC_ART_W / 2u), (uint32_t)wx);
}
static inline int sc_art_cone_row(int32_t wy)   // a cone over world row wy (the lens on)
{
    if (!sc_art_cone_a) return 0;
    for (uint32_t i = 0; i < sc_art_ncones; i++)
        if (wy > (int32_t)sc_art_cones[i].y - (int32_t)sc_art_cones[i].r && wy < (int32_t)sc_art_cones[i].y + (int32_t)sc_art_cones[i].r) return 1;
    return 0;
}
// screen rect r of the background into dst (r's width a row), through view (ox, oy, s). The meter's rows are left
static inline void sc_art_bg_v(uint16_t *dst, sc_art_rect r, const uint16_t *pal, int32_t ox, int32_t oy, uint32_t s)
{
    int32_t x, y, w = r.x1 - r.x0;
    for (y = r.y0; y < r.y1; y++, dst += w) {
        int32_t wy = oy + (s ? (y - SC_ART_TOP) >> 1 : y - SC_ART_TOP);
        if (wy >= SC_ART_MTR0 && wy < SC_ART_MTR1) continue;
        if (!sc_art_bg_img) { for (x = 0; x < w; x++) dst[x] = pal[0]; continue; }
        const uint8_t *row = sc_art_bg_img + (uint32_t)wy * (SC_ART_W / 2u);
        if (sc_art_cone_row(wy)) {           /* (a cone's rows: each pixel through its lens) */
            for (x = 0; x < w; x++) dst[x] = pal[sc_art_cone_px(ox + ((r.x0 + x) >> s), wy)];
            continue;
        }
        for (x = 0; x < w; x++) dst[x] = pal[sc_art_px(row, (uint32_t)(ox + ((r.x0 + x) >> s)))];
    }
}
// a palette src at level / 256 of its brightness into dst (16 colours; RGB565 as the palettes keep it: byte-swapped):
// the see-through under a bar (app.c scene_dim_pal), a fade (256: as it is)
static inline uint16_t sc_art_dim1(uint16_t c, uint32_t level)   // one colour (a palette's, or a canvas pixel)
{
    const uint32_t v = (uint32_t)(c >> 8 | (c & 255u) << 8);
    const uint32_t w = ((v >> 11) * level >> 8) << 11 | (((v >> 5) & 63u) * level >> 8) << 5 | ((v & 31u) * level >> 8);
    return (uint16_t)(w >> 8 | (w & 255u) << 8);
}
static inline void sc_art_dim(uint16_t *dst, const uint16_t *src, uint32_t level)
{
    for (uint32_t i = 0; i < 16u; i++) dst[i] = sc_art_dim1(src[i], level);
}
static inline void sc_art_bg(uint16_t *dst, sc_art_rect r, const uint16_t *pal) { sc_art_bg_v(dst, r, pal, 0, SC_ART_TOP, 0); }
/* ---- one character's animation record, shared by every scene that steps a cast (CLASH's stage, ARP's dub: app.c
 * ui.cast): its clip and step, when the next is due, a hit's knock-back and flash. BOOT's and HOME's Player1 keep
 * their own choreography (HOME's step sequence, the opening's poses) over the same drawers; a scene never zooms for
 * them (the camera's trick zooms are the stage's: sc_art_cam_rule). 12 B */
typedef struct { uint8_t clip, pos; int8_t hit_dx; uint8_t hit_fl; uint32_t due, hit_t; } sc_actor;
static inline void sc_actor_play(sc_actor *a, uint32_t clip, uint32_t ms, uint32_t now)   // clip from its first step
{
    a->clip = (uint8_t)clip, a->pos = 0, a->due = now + ms;
}
static inline void sc_actor_due(sc_actor *a, uint32_t ms, uint32_t now)   // the next step: its pace kept (a stagger
{                                                                         // too); after a stall, from now
    a->due += ms;
    if ((int32_t)(now - a->due) >= 0) a->due = now + ms;
}
static inline void sc_actor_reset(sc_actor *a, uint32_t clip, uint32_t due)   // put up: its clip's first step, no hit
{
    a->clip = (uint8_t)clip, a->pos = 0, a->hit_dx = 0, a->hit_fl = 0, a->due = due, a->hit_t = 0;
}
// the clip a character plays: one not baked yet stands in with the character's idle
// Player1's standing, facing out (HOME's STANDING: the FINAL's winner after its turnaround): HOME's steps, no baked
// clip of its own (as the walk-in and the turnaround: HOME's frames, SC_ART_FRAMES + step)
#define SC_ART_PLAYER1_STAND SC_ART_CLIPS
#define SC_ART_STAND_STEPS (SC_HOME_SITDOWN - SC_HOME_STANDING)
static const sc_art_clip SC_ART_STAND_CLIP = {0, SC_ART_STAND_STEPS, 1, 200, SC_ART_STAND_STEPS, SC_ART_PLAYER1};
static inline const sc_art_clip *sc_art_clip_of(uint32_t chr, uint32_t clip)
{
    if (clip == SC_ART_PLAYER1_STAND && chr == SC_ART_PLAYER1) return &SC_ART_STAND_CLIP;
    const sc_art_clip *c = &SC_ART_CLIP[clip < SC_ART_CLIPS ? clip : 0u];
    return c->baked && c->chr == chr ? c : &SC_ART_CLIP[SC_ART_IDLE[chr % SC_ART_CHARS]];
}
static inline uint32_t sc_art_frame_of(uint32_t chr, uint32_t clip, uint32_t pos)   // pos: the step in the clip
{
    const sc_art_clip *c = sc_art_clip_of(chr, clip);
    if (c == &SC_ART_STAND_CLIP) return SC_ART_FRAMES + SC_HOME_STANDING + pos % SC_ART_STAND_STEPS;
    return SC_ART_SEQ[c->seq + pos % c->frame_count];
}
/* ---- the cast's pixels, as HOME's (home_art.h): 4 bpp, deflate-packed, unpacked into HOME's clip buffer, a slot a
 * character (clash_art.h SC_ART_SLOT; sc_art_stage_load: each one's frame now), drawn from there (sc_art_px4_world).
 * Player1's walk-in is HOME's WALKING_NW, its attack (for now) HOME's TURNAROUND: the same frames, no second copy. A
 * stage frame SC_ART_FRAMES + k is HOME's step k, its box moved by (SC_ART_P1_HOME_DX, SC_ART_P1_HOME_DY) onto the
 * stage, its pixels HOME's clip unpacked whole into Player1's slot (the first: HOME's offsets). sc_art_slot_px: the
 * buffer (0: nothing loaded, the cast not drawn) */
static const uint8_t *sc_art_slot_px;
static int16_t sc_art_cdx[SC_ART_CHARS];
static int16_t sc_art_cdy[SC_ART_CHARS];      // ...px down from it
static uint16_t sc_art_cs[SC_ART_CHARS];     // ...its size, Q8 (0 or 256: 1:1), about its feet (sc_art_feet: drawn by sampling)
static inline int sc_art_from_home(uint32_t f) { return f >= SC_ART_FRAMES; }
static inline uint32_t sc_art_home_step(uint32_t f) { return (f - SC_ART_FRAMES) % SC_HOME_SEQ_LEN; }
static inline sc_art_frame sc_art_frame_at(uint32_t f)   // frame f's box in the world (its own, or HOME's moved)
{
    sc_art_frame a;
    if (!sc_art_from_home(f)) return SC_ART_FRAME[f % SC_ART_FRAMES];
    a = SC_HOME_FRAME[SC_HOME_SEQ[sc_art_home_step(f)]];
    a.x = (uint8_t)((int32_t)a.x + SC_ART_P1_HOME_DX), a.y = (uint8_t)((int32_t)a.y + SC_ART_P1_HOME_DY);
    {   /* (the stage's rows only, as its own frames: where it is moved to, sc_art_cdy) */
        const int32_t y = (int32_t)a.y + sc_art_cdy[SC_ART_PLAYER1];
        if (y + a.h > (int32_t)SC_ART_HUD_Y && (!sc_art_cs[SC_ART_PLAYER1] || sc_art_cs[SC_ART_PLAYER1] == 256u))   /* (scaled:
                                                 * the screen's bands clip it) */ a.h = (uint8_t)(y < (int32_t)SC_ART_HUD_Y ? (int32_t)SC_ART_HUD_Y - y : 0);
    }
    return a;
}
static uint8_t sc_art_chr_tab[SC_ART_FRAMES + 1u];   // each frame's character, + 1 (0: not yet looked up); [FRAMES]: filled
static void sc_art_chr_fill(void)        // (once: the clips searched for each frame)
{
    uint32_t c, k;
    for (c = 0; c < SC_ART_CLIPS; c++)
        if (SC_ART_CLIP[c].baked)
            for (k = 0; k < SC_ART_CLIP[c].frame_count; k++) {
                if (sc_art_from_home(SC_ART_SEQ[SC_ART_CLIP[c].seq + k])) continue;   /* (Player1's: HOME's) */
                uint8_t *t = &sc_art_chr_tab[SC_ART_SEQ[SC_ART_CLIP[c].seq + k] % SC_ART_FRAMES];
                if (!*t) *t = (uint8_t)(SC_ART_CLIP[c].chr + 1u);
            }
    sc_art_chr_tab[SC_ART_FRAMES] = 1;
}
static inline uint32_t sc_art_frame_chr(uint32_t f)   // whose frame f is (its clips': a frame is one character's)
{
    uint8_t t;
    if (sc_art_from_home(f)) return SC_ART_PLAYER1;
    if (!sc_art_chr_tab[SC_ART_FRAMES]) sc_art_chr_fill();
    t = sc_art_chr_tab[f % SC_ART_FRAMES];
    return t ? t - 1u : 0u;
}
static inline int32_t sc_art_axis2(uint32_t chr)   // a character's mirror axis, doubled: its idle's first frame's centre
{
    const sc_art_frame a = sc_art_frame_at(SC_ART_SEQ[SC_ART_CLIP[SC_ART_IDLE[chr % SC_ART_CHARS]].seq]);   // (Player1's: HOME's)
    return 2 * (int32_t)a.x + (int32_t)a.w;
}
static uint8_t sc_art_flip_rt;           // ...and these too (a bit a character; app.c: FOREST SOUND's PROF-SCI, to the centre)
static inline int sc_art_flipped(uint32_t f) { return (int)((SC_ART_FLIP | sc_art_flip_rt) >> sc_art_frame_chr(f) & 1u); }
/* ---- the backpack layer (clash_art.h SC_ART_LAYER, the converter's "layer"): a character's rigid pixels kept once, raw
 * 4 bpp in flash (no pool), at each frame's own place in its box (SC_ART_FLAY). A frame's transparent pixel inside it
 * shows the layer's: the frame over its layer is the frame as drawn (lossless). Every cast drawer reads a frame's
 * pixels through sc_art_lay_px (the stage at any zoom, the ARP cards). A character without one (w 0; per character:
 * ARK-201, PROF-SCI) or a frame that opts out (255), HOME's frames: none, as before */
typedef struct { const uint8_t *px; int32_t x, y, w, h; } sc_art_lay;   // frame-local; px 0: none
static inline sc_art_lay sc_art_lay_of(uint32_t f)
{
    sc_art_lay l = { 0, 0, 0, 0, 0 };
    if (sc_art_from_home(f) || SC_ART_FLAY[f % SC_ART_FRAMES][0] == 255u) return l;
    {
        const sc_art_layer *a = &SC_ART_LAYER[sc_art_frame_chr(f) % SC_ART_CHARS];
        if (!a->w) return l;
        l.px = SC_ART_LPX + a->off, l.w = a->w, l.h = a->h;
        l.x = SC_ART_FLAY[f % SC_ART_FRAMES][0], l.y = SC_ART_FLAY[f % SC_ART_FRAMES][1];
    }
    return l;
}
// a frame's pixel (u, v) in its own box (flip already applied): its row's, else its layer's under it
static inline uint32_t sc_art_lay_px(const uint8_t *row, const sc_art_lay *l, uint32_t u, uint32_t v)
{
    uint32_t c = sc_art_px(row, u);
    if (!c && l && l->px) {
        const uint32_t lu = u - (uint32_t)l->x, lv = v - (uint32_t)l->y;
        if (lu < (uint32_t)l->w && lv < (uint32_t)l->h) c = sc_art_px(l->px + lv * (uint32_t)((l->w + 1) / 2), lu);
    }
    return c;
}
// each character's place on the stage: px right of where its art stands (the caller's: a match's NPCs to its
// positions; 0, the crew's own places)
static int16_t sc_art_fx[SC_ART_CHARS], sc_art_fy[SC_ART_CHARS];   // each one's feet where its art stands: its idle's bottom centre
static uint8_t sc_art_feet_ok;
static void sc_art_feet(void)            // (once: each idle's frames' boxes joined)
{
    uint32_t c, k;
    for (c = 0; c < SC_ART_CHARS; c++) {
        const sc_art_clip *cl = &SC_ART_CLIP[SC_ART_IDLE[c]];
        int32_t x0 = 240, x1 = 0, y1 = 0;
        for (k = 0; k < cl->frame_count; k++) {
            const sc_art_frame a = sc_art_frame_at(SC_ART_SEQ[cl->seq + k]);
            if (a.x < x0) x0 = a.x;
            if (a.x + a.w > x1) x1 = a.x + a.w;
            if (a.y + a.h > y1) y1 = a.y + a.h;
        }
        sc_art_fx[c] = (int16_t)((x0 + x1) / 2), sc_art_fy[c] = (int16_t)y1;
    }
    sc_art_feet_ok = 1;
}
__attribute__((noinline)) static int32_t sc_art_frame_x(uint32_t f)   // frame f's left column in the world (mirrored, by SC_ART_FLIP)
{
    const sc_art_frame a = sc_art_frame_at(f);
    const int fl = sc_art_flipped(f);
    const uint32_t chr = sc_art_frame_chr(f);
    return sc_art_mirror_x(a.x, a.w, fl ? sc_art_axis2(chr) : 0, fl) + sc_art_cdx[chr % SC_ART_CHARS];
}
static inline sc_art_rect sc_art_box(uint32_t f)   // frame f on the screen
{
    const sc_art_frame a = sc_art_frame_at(f);
    const int32_t x = sc_art_frame_x(f);
    const uint32_t chr = sc_art_frame_chr(f) % SC_ART_CHARS, q = sc_art_cs[chr];
    const int32_t dy = sc_art_cdy[chr];
    if (!q || q == 256u) {
        sc_art_rect r = { x, a.y + dy, x + a.w, a.y + a.h + dy };
        return r;
    }
    if (!sc_art_feet_ok) sc_art_feet();
    {                                        /* smaller about its feet (moved with it) */
        const int32_t fx = sc_art_fx[chr] + sc_art_cdx[chr], fy = sc_art_fy[chr];
        const int32_t x0 = fx + (((x - fx) * (int32_t)q) >> 8), y0 = fy + dy + ((((int32_t)a.y - fy) * (int32_t)q) >> 8);
        sc_art_rect r = { x0, y0, x0 + (int32_t)((a.w * q + 255u) >> 8), y0 + (int32_t)((a.h * q + 255u) >> 8) };
        return r;
    }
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
// a 4 x 4 ordered dither keyed to the screen's pixels (FM-Dub's idea: the grain stays one screen px at any zoom): a
// pixel is drawn while its threshold is under keep (16: all, 0: none)
static const uint8_t SC_ART_BAYER[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
// frame f over dst, which holds screen rect r, through view (ox, oy, s): clipped to it, index 0 transparent, in pal,
// dithered by keep. Its rows are runs (clash_art.h); each run is one span of a screen row, 2^s px a world px (after
// FM-Dub's runs drawn through its camera: ideas only, no code). Each world row goes to 2^s screen rows
// a run-length coded frame a (its bytes at blob) with its left at world column wx over dst, as sc_art_sprite_v; flip:
// mirrored in its box (a run's span [x, e) of the box drawn at [left + right - e, left + right - x))
static inline void sc_art_rle_vf(uint16_t *dst, sc_art_rect r, const sc_art_frame *a, const uint8_t *blob, int32_t wx,
                                 int32_t ox, int32_t oy, uint32_t s, const uint16_t *pal, uint32_t keep, int flip)
{
    const int32_t k = 1 << s, bx0 = (wx - ox) * k, bxe = bx0 + a->w * k, by0 = SC_ART_TOP + (a->y - oy) * k;
    int32_t x, y, x0 = bx0 > r.x0 ? bx0 : r.x0, x1 = bxe, y0 = by0 > r.y0 ? by0 : r.y0, y1 = by0 + a->h * k;
    if (x1 > r.x1) x1 = r.x1;
    if (y1 > r.y1) y1 = r.y1;
    if (x0 >= x1 || keep == 0u)
        return;
    for (y = y0; y < y1; y++) {
        uint32_t i2 = (uint32_t)((y - by0) >> s) * 2u;
        const uint8_t *run = blob + (blob[i2] | (uint32_t)blob[i2 + 1u] << 8), *bay = SC_ART_BAYER + (y & 3) * 4;
        uint16_t *d = dst + (y - r.y0) * (r.x1 - r.x0) - r.x0;
        for (x = bx0; x < (flip ? bxe : x1); run++) {   // runs never cross the row's end: x reaches the box's right
            int32_t e = x + (((int32_t)(*run >> 4) + 1) << s), c = *run & 15;
            const int32_t sx = flip ? bx0 + bxe - e : x, se = flip ? bx0 + bxe - x : e;   // the span on the screen
            if (c && se > x0 && sx < x1) {
                uint16_t v = pal[c];
                int32_t i = sx > x0 ? sx : x0, j = se < x1 ? se : x1;
                if (keep >= 16u)
                    for (; i < j; i++) d[i] = v;
                else
                    for (; i < j; i++) if (bay[i & 3] < keep) d[i] = v;
            }
            x = e;
        }
    }
}
static inline void sc_art_rle_v(uint16_t *dst, sc_art_rect r, const sc_art_frame *a, const uint8_t *blob, int32_t ox,
                                int32_t oy, uint32_t s, const uint16_t *pal, uint32_t keep)
{
    sc_art_rle_vf(dst, r, a, blob, a->x, ox, oy, s, pal, keep, 0);
}
// a 4 bpp box (sw x sh, its pixels at px, rows of (sw + 1) / 2 bytes) drawn into world box b (its size: sw x sh at q,
// Q8, 256 1:1; smaller: sampled, nearest), as sc_art_rle_vf: through view (ox, oy, s), clipped to r, index 0 transparent,
// dithered by keep; flip: mirrored in its box (the cast on the stage, as HOME's frames are drawn: sc_art_px4_vf)
static inline void sc_art_px4_world_l(uint16_t *dst, sc_art_rect r, sc_art_rect b, int32_t sw, int32_t sh, const uint8_t *px,
                                      int32_t ox, int32_t oy, uint32_t s, const uint16_t *pal, uint32_t keep, int flip, uint32_t q,
                                      const sc_art_lay *l)   // (l: its backpack layer, or 0)
{
    const int32_t k = 1 << s, bx0 = (b.x0 - ox) * k, by0 = SC_ART_TOP + (b.y0 - oy) * k, stride = (sw + 1) / 2;
    const uint32_t inv = q && q != 256u ? 65536u / q : 256u;   /* source px a world px, Q8 */
    int32_t x, y, x0 = bx0 > r.x0 ? bx0 : r.x0, x1 = bx0 + (b.x1 - b.x0) * k, y0 = by0 > r.y0 ? by0 : r.y0;
    int32_t y1 = by0 + (b.y1 - b.y0) * k;
    if (x1 > r.x1) x1 = r.x1;
    if (y1 > r.y1) y1 = r.y1;
    if (x0 >= x1 || keep == 0u)
        return;
    for (y = y0; y < y1; y++) {
        uint32_t v = ((uint32_t)((y - by0) >> s) * inv) >> 8;
        const uint8_t *row, *bay = SC_ART_BAYER + (y & 3) * 4;
        uint16_t *d = dst + (y - r.y0) * (r.x1 - r.x0) - r.x0;
        if (v >= (uint32_t)sh) v = (uint32_t)sh - 1u;
        row = px + v * (uint32_t)stride;
        for (x = x0; x < x1; x++) {
            uint32_t u = ((uint32_t)((x - bx0) >> s) * inv) >> 8, c;
            if (u >= (uint32_t)sw) u = (uint32_t)sw - 1u;
            c = sc_art_lay_px(row, l, flip ? (uint32_t)sw - 1u - u : u, v);
            if (c && (keep >= 16u || bay[x & 3] < keep)) d[x] = pal[c];
        }
    }
}
static inline void sc_art_px4_world(uint16_t *dst, sc_art_rect r, sc_art_rect b, int32_t sw, int32_t sh, const uint8_t *px,
                                    int32_t ox, int32_t oy, uint32_t s, const uint16_t *pal, uint32_t keep, int flip, uint32_t q)
{
    sc_art_px4_world_l(dst, r, b, sw, sh, px, ox, oy, s, pal, keep, flip, q, 0);
}
static inline void sc_art_sprite_v(uint16_t *dst, sc_art_rect r, uint32_t f, int32_t ox, int32_t oy, uint32_t s,
                                   const uint16_t *pal, uint32_t keep)   // mirrored by SC_ART_FLIP, about its idle
{
    const sc_art_frame a = sc_art_frame_at(f);   /* (its own: off 0 in its slot; HOME's: its offset in HOME's clip) */
    const uint32_t chr = sc_art_frame_chr(f) % SC_ART_CHARS;
    const sc_art_lay l = sc_art_lay_of(f);
    if (sc_art_slot_px)
        sc_art_px4_world_l(dst, r, sc_art_box(f), a.w, a.h, sc_art_slot_px + SC_ART_SLOT[chr] + a.off, ox, oy, s, pal, keep,
                           sc_art_flipped(f), sc_art_cs[chr], &l);
}
static inline void sc_art_sprite(uint16_t *dst, sc_art_rect r, uint32_t f) { sc_art_sprite_v(dst, r, f, 0, SC_ART_TOP, 0, SC_ART_PAL, 16u); }
// the next band of a step's dirty rect r from row y: as many rows as keep it within SC_ART_REDRAW_PX (one at least)
static inline sc_art_rect sc_art_band(sc_art_rect r, int32_t y)
{
    int32_t w = r.x1 - r.x0, n = w > 0 ? (int32_t)SC_ART_REDRAW_PX / w : 1;
    r.y0 = y;
    if (n < 1) n = 1;
    if (r.y1 > y + n) r.y1 = y + n;
    return r;
}
// the order the cast is drawn in, back to front: the NPCs right to left (they face south-east, their faces on their
// right: each in front of its right-hand neighbour's back, at 1:1 they overlap), Player1 last, in front of all
static inline void sc_art_order(const uint8_t frame[SC_ART_CHARS], uint8_t o[SC_ART_CHARS])
{
    uint32_t i, j;
    for (i = 0; i < SC_ART_CHARS; i++) o[i] = (uint8_t)i;
    for (i = 1; i < SC_ART_PLAYER1; i++)
        for (j = i; j > 0 && sc_art_frame_x(frame[o[j]]) > sc_art_frame_x(frame[o[j - 1]]); j--) {
            const uint8_t t = o[j]; o[j] = o[j - 1]; o[j - 1] = t;
        }
}
// the whole cast over dst (screen rect r), back to front (sc_art_order)
static inline void sc_art_cast(uint16_t *dst, sc_art_rect r, const uint8_t frame[SC_ART_CHARS])
{
    uint8_t o[SC_ART_CHARS];
    uint32_t i;
    sc_art_order(frame, o);
    for (i = 0; i < SC_ART_CHARS; i++) sc_art_sprite(dst, r, frame[o[i]]);
}

/* ---- the camera. A view: the world point at screen (0, SC_ART_TOP) and world px a screen px, both Q16 (1x 65536,
 * 2x 32768). The shots are fixed windows on the one art (FM-Dub's viewport pages: ideas only, no code); moves between
 * them, and their 16.16 sampling, are adapted from Bass Something 2's Knob Zoom (MPL-2.0, CREDITS.md). */
#define SC_ART_WIN_W 120       // a 2x window fills the stage: 240 x 166
#define SC_ART_WIN_H 83
#define SC_ART_CREW_Y ((int32_t)SC_ART_HUD_Y - SC_ART_WIN_H)   // the crew's window: world x 0..119, y 115..197
_Static_assert(SC_ART_WIN_W * 2 == SC_ART_W && SC_ART_WIN_H * 2 == SC_ART_STAGE_H, "a 2x window fills rows 32..197");
_Static_assert(SC_ART_CREW_Y >= SC_ART_TOP && SC_ART_CREW_Y + SC_ART_WIN_H == (int32_t)SC_ART_HUD_Y, "the crew's window");
typedef struct { int32_t x16, y16, step; } sc_art_view;
/* effect objects (fx_art.h: records, blasts, sparks, apart from the characters' clips): frame f with its anchor at
 * world (x, y), mirrored or not; drawn in the scene's world over the cast (so through the camera), or over a scene's
 * bands as an overlay (app.c: a screen effect) */
#define SC_ART_FX_MAX 6u
typedef struct { uint8_t f, flip; int16_t x, y; } sc_art_fx_at;
typedef struct { uint8_t frame[SC_ART_CHARS], keep[SC_ART_CHARS], dim, flash; int16_t p1_dx; int8_t hit_dx; uint8_t hit_who; sc_art_fx_at fx[SC_ART_FX_MAX]; uint8_t nfx; } sc_art_scene;   // keep: 16
// a hit's flash (arcade style: the character white for a moment, its outlines kept, its darks light grey)
static const uint16_t SC_ART_PAL_FLASH[16] = { 0, 0, 6342, 6342, 65535, 6342, 65535, 65535, 65535, 65535, 65535, 6342, 65535,
                                                65535, 65535, 65535 };
static inline int32_t sc_art_dx_of(const sc_art_scene *sc, uint32_t i)   // character i drawn this far right (Player1:
{                                                                         // its offset; one hit: its knock-back)
    return (i == SC_ART_PLAYER1 ? (int32_t)sc->p1_dx : 0) + (sc->hit_who == i + 1u ? (int32_t)sc->hit_dx : 0);
}
static inline const uint16_t *sc_art_pal_of(const sc_art_scene *sc, uint32_t i)   // character i's palette in the scene
{
    return sc->flash >> i & 1u ? SC_ART_PAL_FLASH : sc->dim >> i & 1u ? SC_ART_PAL_DIM : SC_ART_PAL;
}
             // whole, 0 not drawn, between: dithered; dim: a bit each, on SC_ART_PAL_DIM; p1_dx: Player1 that far right
/* Player1's walk-in: HOME's (home_art.h WALKING_NW, art.h sc_home_walk_dx, SC_HOME_WALK_MS a step): the stage put up
 * with no clash on, Player1 from SC_HOME_WALK_DX0 px right of its place (off the screen's edge) slid smoothly in by the
 * clock, then its idle (no turn: the turn-around is its attack). app.c stage_walk_at */
/* Player1's footwork at home (the camera wide, at rest; no walk, attack or fade): 0, -L, 0, then out to +R (the room
 * it has on the right, in two steps) and back, a phase each of its idle's steps, then a dwell of SC_ART_SWAY_MS + a
 * random part up to SC_ART_SWAY_RND before the next */
#ifndef SC_ART_SWAY_ON
#define SC_ART_SWAY_ON 0         // Player1's footwork at home (off: HOME's walk-in, then its idle looping, as asked 2026-12-26)
#endif
#define SC_ART_SWAY_L 4
#define SC_ART_SWAY_R 12
#define SC_ART_SWAY_PHASES 7u
#define SC_ART_SWAY_MS 1500u
#define SC_ART_SWAY_RND 2048u                    // a power of two
static inline int32_t sc_art_sway_dx(uint32_t phase)   // phase 0 (still) .. SC_ART_SWAY_PHASES - 1
{
    static const int8_t DX[SC_ART_SWAY_PHASES] = {0, -SC_ART_SWAY_L, 0, SC_ART_SWAY_R / 2, SC_ART_SWAY_R, SC_ART_SWAY_R / 2, 0};
    return DX[phase < SC_ART_SWAY_PHASES ? phase : 0u];
}
static inline uint32_t sc_art_rand(uint32_t *rng)   // xorshift32
{
    uint32_t x = *rng ? *rng : 0x9E3779B9u;
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    return *rng = x;
}
static inline uint32_t sc_art_sway_dwell(uint32_t *rng) { return SC_ART_SWAY_MS + (sc_art_rand(rng) & (SC_ART_SWAY_RND - 1u)); }
/* at each end (-L, +R) a random hold, SC_ART_HOLD_MS + up to SC_ART_HOLD_RND, its idle playing on */
#define SC_ART_HOLD_MS 400u
#define SC_ART_HOLD_RND 512u                     // a power of two
static inline uint32_t sc_art_sway_end(uint32_t phase) { return sc_art_sway_dx(phase) == -SC_ART_SWAY_L || sc_art_sway_dx(phase) == SC_ART_SWAY_R; }
static inline uint32_t sc_art_sway_hold(uint32_t *rng) { return SC_ART_HOLD_MS + (sc_art_rand(rng) & (SC_ART_HOLD_RND - 1u)); }
static inline sc_art_rect sc_art_shift(sc_art_rect r, int32_t dx) { r.x0 += dx, r.x1 += dx; return r; }
static const uint16_t SC_ART_EXP2N[17] = { 65535, 62757, 60097, 57549, 55109, 52773, 50535, 48393, 46341, 44376,
                                          42495, 40693, 38968, 37316, 35734, 34219, 32768 }; static inline int32_t sc_art_lstep(int32_t l)   // a zoom's log level (0 1x, 256 2x, 512 4x) as a view's step (Q16)
{
    const int32_t i = (l & 255) >> 4;
    return (l & 255) ? (SC_ART_EXP2N[i] + ((SC_ART_EXP2N[i + 1] - SC_ART_EXP2N[i]) * (l & 15) >> 4)) >> (l >> 8) : 65536 >> (l >> 8);
}
enum { SC_ART_SHOT_WIDE, SC_ART_SHOT_CREW, SC_ART_SHOT_KO };   // SC_ART_SHOT_KO + i: character i's full body (its
                                                                 // knock-out's lock, its trick's zoom: sc_art_body_box)
#define SC_ART_SHOT_P1 (SC_ART_SHOT_KO + SC_ART_PLAYER1)         // ...Player1's (its ATTACK1)
#define SC_ART_SHOT_FACE (SC_ART_SHOT_KO + SC_ART_CHARS)         // + i: the clash's winner, a ~3x close-up on its face
#define SC_ART_FACE_L 256                                        // (its zoom: 2^(256/256) 2x, a log level as the tween's)
#define SC_ART_SHOT_SPOT (SC_ART_SHOT_FACE + SC_ART_CHARS)       // the venue's focal point (CLASH entered: the camera
                                                                 // starts on it, then pans back wide), at the face's zoom
static int16_t sc_art_spot_x = 120, sc_art_spot_y = 120;         // that point, world px (app.c: its venue's, as loaded)
#ifndef SC_ART_ZOOM_L
#define SC_ART_ZOOM_L 150                                        // the close-ups' (on an NPC, the crew, Player1): 2^(150/256) ~ 1.5x
#endif
#define SC_ART_FACE_DX (-16)                                        // its centre this far right of the idle's
#define SC_ART_P1_FACE_DX 16                                       // Player1's (standing, facing out: HOME's; measured)
#define SC_ART_P1_FACE_DY 48
static int16_t sc_art_p1_cdx;                                    // Player1 moved this far right on the stage (its walk to
                                                                 // centre stage, the match won: <= 0), the face shot's too
#define SC_ART_FACE_DY 33                                        // ...and this far under the idle's top
static inline int32_t sc_art_clamp(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline sc_art_rect sc_art_clip_box(uint32_t clip)   // a baked clip's frames, all of them
{
    const sc_art_clip *c = &SC_ART_CLIP[clip % SC_ART_CLIPS];
    sc_art_rect r = sc_art_box(SC_ART_SEQ[c->seq]);
    uint32_t k;
    for (k = 1; k < c->frame_count; k++) r = sc_art_join(r, sc_art_box(SC_ART_SEQ[c->seq + k]));
    return r;
}
static inline sc_art_rect sc_art_idle_box(uint32_t chr) { return sc_art_clip_box(SC_ART_IDLE[chr % SC_ART_CHARS]); }
/* Player1's combo attacks, a zoom (2x) on it each: Attack1..3 by side A's hype tier in an active round (base + 0,
 * 1, 2 and up: SC_ART_COMBO_BASE, as three pull-ups are all a round has), each tier once a round, one combo at a
 * time, from the wide shot at rest (a jump in hype plays the tier it reached); the window on all three's frames */
#define SC_ART_COMBO_BASE 1u
static inline uint32_t sc_art_combo_tier(uint32_t hype, uint32_t base)   // 0: none, 1..3: Attack1..3
{
    return hype < base ? 0u : hype - base >= 2u ? 3u : hype - base + 1u;
}
static inline sc_art_rect sc_art_combo_box(void)
{
    return sc_art_join(sc_art_join(sc_art_clip_box(SC_ART_PLAYER1_ATTACK1), sc_art_clip_box(SC_ART_PLAYER1_ATTACK2)),
                       sc_art_join(sc_art_clip_box(SC_ART_PLAYER1_ATTACK3), sc_art_clip_box(SC_ART_PLAYER1_ATTACK4)));
}
/* a character's full body for its trick (ATTACK1, a single: its FM-1 raised and tapped): its idle's frames and its
 * ATTACK1's, where it stands now (moved, sized: sc_art_box). NPC i's ATTACK1 is its idle's clip + 1 */
static sc_art_rect sc_art_p1_body;       // Player1's full body when it plays other frames (app.c: FOREST SOUND's HOME
                                          // poses where it put them; x1 0: its own)
static inline sc_art_rect sc_art_body_box(uint32_t chr)
{
    const uint32_t c = chr % SC_ART_CHARS, a1 = c == SC_ART_PLAYER1 ? (uint32_t)SC_ART_PLAYER1_ATTACK1 : SC_ART_IDLE[c] + 1u;
    if (c == SC_ART_PLAYER1 && sc_art_p1_body.x1) return sc_art_p1_body;
    sc_art_rect r = sc_art_idle_box(c);
    if (SC_ART_CLIP[a1 % SC_ART_CLIPS].baked && SC_ART_CLIP[a1 % SC_ART_CLIPS].chr == c) r = sc_art_join(r, sc_art_clip_box(a1));
    return r;
}
#define SC_ART_BODY_M 6                                          // its margin each way (world px)
/* Player1's trick's sound waves (fx_art.h SC_FX_PULSE, two rings a tap out of its backpack's speakers, moving 14 px
 * right, 8 up): tap k's anchor (0 the upper speaker, 1 the lower) from its idle box o; their scale on the screen is the
 * shot's (sc_art_pulse_box: a check that the rings at a scale q, Q8, stay off the HUD and the header) */
static inline void sc_art_p1_pulse_at(sc_art_rect o, uint32_t k, int32_t *x, int32_t *y)
{
    *x = o.x1 - 18 - (int32_t)(k & 1u) * 4, *y = o.y0 + 8 + (int32_t)(k & 1u) * 26;
}
/* a pulse's travel: SC_ART_PULSE_DX px toward the opponent (dir +1 right, -1 left: mirrored), SC_ART_PULSE_DY up */
#define SC_ART_PULSE_DX 16
#define SC_ART_PULSE_DY 8
static inline sc_art_rect sc_art_pulse_box_d(int32_t x, int32_t y, int32_t dir, uint32_t q)   // its frames' boxes over
{                                                                                             // its path, at q (Q8)
    sc_art_rect r = { 240, 240, -240, -240 };
    for (uint32_t f = 4u; f < 8u; f++) {     /* (SC_FX_PULSE's: SC_FX_KIND[SC_FX_PULSE]) */
        const sc_art_frame *a = &SC_FX_FRAME[f];
        const int32_t dx0 = ((int32_t)a->x - 128) * (int32_t)q / 256, dy0 = ((int32_t)a->y - 128) * (int32_t)q / 256;
        const int32_t w = (int32_t)a->w * (int32_t)q / 256, h = (int32_t)a->h * (int32_t)q / 256;
        const int32_t bx0 = dir < 0 ? x - dx0 - w : x + dx0;   /* (mirrored about its anchor, as sc_art_fx_box) */
        const sc_art_rect b = { bx0 + (dir < 0 ? -SC_ART_PULSE_DX : 0), y - SC_ART_PULSE_DY + dy0, bx0 + w + (dir < 0 ? 0 : SC_ART_PULSE_DX), y + dy0 + h };
        r = sc_art_join(r, b);
    }
    return r;
}
static inline sc_art_rect sc_art_pulse_box(int32_t x, int32_t y, uint32_t q) { return sc_art_pulse_box_d(x, y, 1, q); }
/* the pulse's anchor row kept so its rings (all their path) stay inside the rows the shot shows (v: the shot it is
 * fired in), at the stage's own size; rings taller than the window (a closer zoom than ~1.5x): centred, their ends
 * trimmed by the window alike. Returns the rows trimmed (0: all seen) */
static inline int32_t sc_art_pulse_fit(int32_t x, int32_t *y, int32_t dir, sc_art_view v)
{
    const int32_t w0 = v.y16 >> 16, w1 = (v.y16 + SC_ART_STAGE_H * v.step) >> 16;
    const sc_art_rect b = sc_art_pulse_box_d(x, *y, dir, 256u);
    const int32_t bh = b.y1 - b.y0, wh = w1 - w0;
    if (bh > wh) { *y += (w0 + w1) / 2 - (b.y0 + b.y1) / 2; return bh - wh; }
    if (b.y0 < w0) *y += w0 - b.y0;
    else if (b.y1 > w1) *y -= b.y1 - w1;
    return 0;
}
// the close-ups' window (world px; it fills the stage's 240 x 166 screen px at the zoom's step)
static inline int32_t sc_art_zoom_step(void) { return sc_art_lstep(SC_ART_ZOOM_L); }
static inline int32_t sc_art_win_w(void) { return (int32_t)(((int64_t)SC_ART_W * sc_art_zoom_step()) >> 16); }
static inline int32_t sc_art_win_h(void) { return (int32_t)(((int64_t)SC_ART_STAGE_H * sc_art_zoom_step()) >> 16); }
// the NPCs standing (ko: those knocked out) fit the crew's close-up window (SC_ART_WIN_W x SC_ART_WIN_H world px), clear of Player1
static inline int sc_art_crew_fits(uint32_t ko)
{
    sc_art_rect u = { 240, 240, 0, 0 };
    uint32_t i, any = 0;
    for (i = 0; i < SC_ART_PLAYER1; i++) if (!(ko >> i & 1u)) u = sc_art_join(u, sc_art_idle_box(i)), any = 1;
    if (!any) u.x0 = u.x1 = 0, u.y0 = u.y1 = 0;   /* (none standing: the window from the left, still clear of Player1) */
    return u.x1 - u.x0 <= sc_art_win_w() && u.y1 - u.y0 <= sc_art_win_h() && u.x0 + sc_art_win_w() <= sc_art_idle_box(SC_ART_PLAYER1).x0;
}
// a shot's view; ko: the NPCs knocked out (the crew's window left on the first one standing, Player1 kept out of it)
static inline sc_art_view sc_art_shot(uint32_t shot, uint32_t ko)
{
    sc_art_view v = { 0, SC_ART_TOP << 16, 65536 };
    if (shot == SC_ART_SHOT_CREW) {
        uint32_t i;
        for (i = 0; i < SC_ART_PLAYER1 && (ko >> i & 1u); i++) {}
        if (!sc_art_crew_fits(ko)) return v;   /* (the cast at 1:1: the crew's 2x window too small for it, the wide shot) */
        if (i < SC_ART_PLAYER1)
            v.x16 = sc_art_clamp(sc_art_idle_box(i).x0, 0, sc_art_idle_box(SC_ART_PLAYER1).x0 - sc_art_win_w()) << 16;
        v.y16 = ((int32_t)SC_ART_HUD_Y - sc_art_win_h()) << 16, v.step = sc_art_zoom_step();
    } else if (shot == SC_ART_SHOT_SPOT) {  // the venue's focal point: the window centred on it, inside the world's stage rows
        v.step = sc_art_lstep(SC_ART_FACE_L);
        v.x16 = sc_art_clamp(((int32_t)sc_art_spot_x << 16) - 120 * v.step, 0, (SC_ART_W << 16) - SC_ART_W * v.step);
        v.y16 = sc_art_clamp(((int32_t)sc_art_spot_y << 16) - SC_ART_STAGE_H / 2 * v.step, SC_ART_TOP << 16,
                             ((int32_t)SC_ART_HUD_Y << 16) - SC_ART_STAGE_H * v.step);
    } else if (shot >= SC_ART_SHOT_FACE) {  // the face: the window on the idle's top, inside the world's stage rows
        const uint32_t who = (shot - SC_ART_SHOT_FACE) % SC_ART_CHARS;   /* (Player1: standing, facing out) */
        sc_art_rect b = who == SC_ART_PLAYER1 ? sc_art_shift(sc_art_box(SC_ART_FRAMES + SC_HOME_STANDING), sc_art_p1_cdx)
                                              : sc_art_idle_box(who);
        v.step = sc_art_lstep(SC_ART_FACE_L);   // (the window in world px: 240 and 166 screen px at step)
        const int32_t fx = who == SC_ART_PLAYER1 ? SC_ART_P1_FACE_DX : SC_ART_FACE_DX, fy = who == SC_ART_PLAYER1 ? SC_ART_P1_FACE_DY : SC_ART_FACE_DY;
        v.x16 = sc_art_clamp((((b.x0 + b.x1) / 2 + fx) << 16) - 120 * v.step, 0, (SC_ART_W << 16) - SC_ART_W * v.step);
        v.y16 = sc_art_clamp(((b.y0 + fy) << 16) - SC_ART_STAGE_H / 2 * v.step, SC_ART_TOP << 16,
                             ((int32_t)SC_ART_HUD_Y << 16) - SC_ART_STAGE_H * v.step);
    } else if (shot >= SC_ART_SHOT_KO) {    // the character's full body (its margin round it), as close as that lets, up
                                             // to the close-ups' zoom; the window centred on it, inside the world's stage rows
        const sc_art_rect b = sc_art_body_box(shot - SC_ART_SHOT_KO);
        const int32_t bw = b.x1 - b.x0 + 2 * SC_ART_BODY_M, bh = b.y1 - b.y0 + 2 * SC_ART_BODY_M;
        int32_t st = sc_art_zoom_step(), sw = (int32_t)(((int64_t)bw << 16) / SC_ART_W), sh = (int32_t)(((int64_t)bh << 16) / SC_ART_STAGE_H);
        if (sw > st) st = sw;
        if (sh > st) st = sh;
        if (st >= 65536) return v;           /* (too big to zoom: wide) */
        v.step = st;
        v.x16 = sc_art_clamp((((b.x0 + b.x1) / 2) << 16) - 120 * st, 0, (SC_ART_W << 16) - SC_ART_W * st);
        v.y16 = sc_art_clamp((((b.y0 + b.y1) / 2) << 16) - SC_ART_STAGE_H / 2 * st, SC_ART_TOP << 16,
                             ((int32_t)SC_ART_HUD_Y << 16) - SC_ART_STAGE_H * st);
    }
    return v;
}
static inline int32_t sc_art_view_shift(sc_art_view v)   // 0 or 1 for an integer view, else -1
{
    if ((v.x16 | v.y16) & 0xFFFF) return -1;
    return v.step == 65536 ? 0 : v.step == 32768 ? 1 : -1;
}
static inline int32_t sc_art_ease(int32_t u) { return u * u * (768 - 2 * u) >> 16; }   // smoothstep, Q8 to Q8
  // 2^(-i/16), Q16
// between views a (e 0) and b (e 256): the zoom in log steps, the window's centre straight across, kept in the world
static inline int32_t sc_art_step_l(int32_t step)   // a view's step as its log level (sc_art_lstep's inverse, 0..512)
{
    int32_t lo = 0, hi = 512;
    if (step >= 65536) return 0;
    while (lo < hi) { const int32_t m = (lo + hi) / 2; if (sc_art_lstep(m) > step) lo = m + 1; else hi = m; }
    return lo;
}
static inline sc_art_view sc_art_tween(sc_art_view a, sc_art_view b, int32_t e)
{
    sc_art_view v;
    const int32_t la = sc_art_step_l(a.step), lb = sc_art_step_l(b.step);   /* (any shot's: wide, a body, a close-up, the face) */
    int32_t l = la + (lb - la) * e / 256;
    if (e <= 0) return a;                    /* (its ends: the shots themselves, not their levels' steps) */
    if (e >= 256) return b;
    int32_t cax = a.x16 + 120 * a.step, cay = a.y16 + SC_ART_STAGE_H / 2 * a.step;
    int32_t cx = cax + ((b.x16 + 120 * b.step - cax) >> 8) * e, cy = cay + ((b.y16 + SC_ART_STAGE_H / 2 * b.step - cay) >> 8) * e;
    v.step = sc_art_lstep(l);
    v.x16 = sc_art_clamp(cx - 120 * v.step, 0, (SC_ART_W << 16) - SC_ART_W * v.step);
    v.y16 = sc_art_clamp(cy - SC_ART_STAGE_H / 2 * v.step, SC_ART_TOP << 16, ((int32_t)SC_ART_HUD_Y << 16) - SC_ART_STAGE_H * v.step);
    return v;
}
// a world box on the screen through an integer view, clipped to the stage (x0 >= x1: off it)
static inline sc_art_rect sc_art_fx_box(const sc_art_fx_at *e)   // an effect's world box
{
    const sc_art_frame *a = &SC_FX_FRAME[e->f % SC_FX_FRAMES];
    const int32_t dx = (int32_t)a->x - 128, x0 = e->flip ? e->x - dx - (int32_t)a->w : e->x + dx, y0 = e->y + (int32_t)a->y - 128;
    sc_art_rect r = { x0, y0, x0 + a->w, y0 + a->h };
    return r;
}
// an effect over dst (screen rect r) through view (ox, oy, s): drawn in code (fx_draw.h), clipped, mirrored about its
// anchor; each canvas row worked out once (a rolling three: the outline's neighbours), only the rows r shows
static inline void sc_art_fx_v(uint16_t *dst, sc_art_rect r, const sc_art_fx_at *e, int32_t ox, int32_t oy, uint32_t s)
{
    const sc_art_rect b = sc_art_fx_box(e);
    const sc_art_frame a = SC_FX_FRAME[e->f % SC_FX_FRAMES];
    const int32_t k = 1 << s, w = a.w, h = a.h;
    uint8_t row[3][SC_FX_ROW + 2];
    sc_fx_ctx c;
    uint32_t q = 0;
    int32_t j, j0, j1, i, cx0, cy0, cw, chh, have = -9;
    if (b.y0 < 0 || b.y1 > 240) return;      /* (rows off the world: not drawn) */
    while (q + 1u < SC_FX_KINDS && e->f % SC_FX_FRAMES >= SC_FX_KIND[q + 1u].first) q++;
    c.kind = q, c.f = (e->f % SC_FX_FRAMES - SC_FX_KIND[q].first) & 3u;
    cw = SC_FX_CANVAS[q].w, chh = SC_FX_CANVAS[q].h;
    cx0 = SC_FX_CANVAS[q].ax + (int32_t)a.x - 128, cy0 = SC_FX_CANVAS[q].ay + (int32_t)a.y - 128;   /* the box's top left
                                                                                                    * on the canvas */
    j0 = (r.y0 - SC_ART_TOP) / k + oy - b.y0, j1 = (r.y1 - 1 - SC_ART_TOP) / k + oy - b.y0 + 1;
    if (j0 < 0) j0 = 0;
    if (j1 > h) j1 = h;
    if (j0 >= j1 || w > (int32_t)SC_FX_ROW) return;
    {   /* (the frame's values once, not a band: kept till the next frame or kind) */
        static sc_fx_ctx last;
        static uint8_t have_last;
        if (!have_last || last.kind != c.kind || last.f != c.f) { last.kind = c.kind, last.f = c.f; sc_fx_prep(&last, cw); have_last = 1; }
        c = last;
    }
    for (j = j0; j < j1; j++) {
        const int32_t sy = SC_ART_TOP + (b.y0 + j - oy) * k;
        int32_t n;
        for (n = j - 1; n <= j + 1; n++) {   /* (rows j - 1 .. j + 1 worked out, each once) */
            uint8_t *o = row[(n + 3) % 3];
            const int32_t cy = cy0 + n;
            if (n <= have) continue;
            for (i = -1; i <= w; i++)
                o[i + 1] = (uint8_t)(cy >= 0 && cy < chh && cx0 + i >= 0 && cx0 + i < cw ? sc_fx_px(&c, cx0 + i, cy) : 0u);
            have = n;
        }
        {
            const uint8_t *up = row[(j + 2) % 3], *mid = row[(j + 3) % 3], *dn = row[(j + 4) % 3];
            for (i = 0; i < w; i++) {
                const int32_t si = e->flip ? w - 1 - i : i, sx = (b.x0 + i - ox) * k;
                uint32_t col = mid[si + 1], yy, xx;
                if (!col && (up[si] | up[si + 1] | up[si + 2] | mid[si] | mid[si + 2] | dn[si] | dn[si + 1] | dn[si + 2]))
                    col = FXC_K;             /* (the arcade outline) */
                if (!col || sx + k <= r.x0 || sx >= r.x1) continue;
                for (yy = (uint32_t)(sy > r.y0 ? sy : r.y0); (int32_t)yy < sy + k && (int32_t)yy < r.y1; yy++)
                    for (xx = (uint32_t)(sx > r.x0 ? sx : r.x0); (int32_t)xx < sx + k && (int32_t)xx < r.x1; xx++)
                        dst[((int32_t)yy - r.y0) * (r.x1 - r.x0) + (int32_t)xx - r.x0] = SC_ART_PAL[col];
            }
        }
    }
}
static inline sc_art_rect sc_art_on_screen(sc_art_rect b, sc_art_view v)
{
    sc_art_rect r = { ((b.x0 << 16) - v.x16) / v.step, SC_ART_TOP + ((b.y0 << 16) - v.y16) / v.step,   // (any step: rounded out)
                      ((b.x1 << 16) - v.x16 + v.step - 1) / v.step, SC_ART_TOP + ((b.y1 << 16) - v.y16 + v.step - 1) / v.step };
    r.x0 = sc_art_clamp(r.x0, 0, SC_ART_W), r.x1 = sc_art_clamp(r.x1, 0, SC_ART_W);
    r.y0 = sc_art_clamp(r.y0, SC_ART_TOP, (int32_t)SC_ART_HUD_Y), r.y1 = sc_art_clamp(r.y1, SC_ART_TOP, (int32_t)SC_ART_HUD_Y);
    if (r.y0 >= r.y1) r.x1 = r.x0;
    return r;
}
#ifndef SC_ART_PROF
#define SC_ART_PROF(slot, call) call     // (a dev image's timing probe: app.c APP_MON; slot 0-2 at 1x, 3-5 zoomed)
#endif
#ifndef SC_ART_PROF_FX
#define SC_ART_PROF_FX(f, n, call) call  // (...each zoomed effect's draw: its frame, the effects up)
#endif
#ifndef SC_ART_COUNT
#define SC_ART_COUNT(slot) ((void)0)     // (...its call counts: 0 zoomed bands, 1 their effects passes run, 2 skipped)
#endif
static inline void sc_art_scene_v(uint16_t *dst, sc_art_rect r, const sc_art_scene *sc, int32_t ox, int32_t oy, uint32_t s)
{
    uint32_t i, k;
    uint8_t o[SC_ART_CHARS];
    if (!sc_art_bg_skip) SC_ART_PROF(0, sc_art_bg_v(dst, r, SC_ART_PAL, ox, oy, s));
    if (sc_art_bg_post) sc_art_bg_post(dst, r);
    sc_art_order(sc->frame, o);
    SC_ART_PROF(1, for (k = 0; k < SC_ART_CHARS; k++) {
        i = o[k];
        sc_art_sprite_v(dst, r, sc->frame[i], ox - sc_art_dx_of(sc, i), oy, s,
                        sc_art_pal_of(sc, i), sc->keep[i]);
    });
    if (sc_art_fg_post) sc_art_fg_post(dst, r);
    SC_ART_PROF(2, for (i = 0; i < sc->nfx && i < SC_ART_FX_MAX; i++) sc_art_fx_v(dst, r, &sc->fx[i], ox, oy, s));   /* the effects over the cast */
}
// a cast frame straight onto the screen through any view (v), at its own size and the view's together: each screen
// px of its box read from the frame's own pixels (16.16), so a close-up shows the art's pixels, not the world's
// (a 1 / 1.5 NPC at the 1.5x close-up: its art 1:1). Clipped to r, index 0 clear, dithered by keep, flip: mirrored
static inline void sc_art_sprite_view(uint16_t *dst, sc_art_rect r, uint32_t f, int32_t p1dx, sc_art_view v,
                                      const uint16_t *pal, uint32_t keep)
{
    const sc_art_frame a = sc_art_frame_at(f);
    const uint32_t chr = sc_art_frame_chr(f) % SC_ART_CHARS, q = sc_art_cs[chr] ? sc_art_cs[chr] : 256u;
    const sc_art_rect b = sc_art_shift(sc_art_box(f), p1dx);   /* (as sc_art_scene_v's ox - p1_dx) */
    const uint8_t *px;
    const int flip = sc_art_flipped(f);
    const sc_art_lay l = sc_art_lay_of(f);
    sc_art_rect sb;
    int32_t x, y, x0, x1, y0, y1, stride;
    if (!sc_art_slot_px || keep == 0u || a.w == 0 || a.h == 0) return;
    px = sc_art_slot_px + SC_ART_SLOT[chr] + a.off, stride = (a.w + 1) / 2;
    sb = sc_art_on_screen(b, v);
    x0 = sb.x0 > r.x0 ? sb.x0 : r.x0, x1 = sb.x1 < r.x1 ? sb.x1 : r.x1;
    y0 = sb.y0 > r.y0 ? sb.y0 : r.y0, y1 = sb.y1 < r.y1 ? sb.y1 : r.y1;
    if (x0 >= x1 || y0 >= y1) return;
    {
        const uint32_t inv = 65536u / q;                 /* the frame's px a world px, Q8 */
        for (y = y0; y < y1; y++) {
            const int32_t wy = v.y16 + (y - SC_ART_TOP) * v.step - (b.y0 << 16);
            uint32_t vv;
            const uint8_t *row, *bay = SC_ART_BAYER + (y & 3) * 4;
            uint16_t *d = dst + (y - r.y0) * (r.x1 - r.x0) - r.x0;
            if (wy < 0) continue;
            vv = ((uint32_t)wy >> 8) * inv >> 16;
            if (vv >= (uint32_t)a.h) continue;
            row = px + vv * (uint32_t)stride;
            for (x = x0; x < x1; x++) {
                const int32_t wx = v.x16 + x * v.step - (b.x0 << 16);
                uint32_t u, c;
                if (wx < 0) continue;
                u = ((uint32_t)wx >> 8) * inv >> 16;
                if (u >= (uint32_t)a.w) continue;
                c = sc_art_lay_px(row, &l, flip ? (uint32_t)a.w - 1u - u : u, vv);
                if (c && (keep >= 16u || bay[x & 3] < keep)) d[x] = pal[c];
            }
        }
    }
}
// screen rect r (stage rows) through any view by sampling: the backdrop's world rect under it drawn 1:1 into tmp
// (room for tmp_px, at least (w + 1) x (h + 1)), each screen px read from it, 16.16 (after Bass Something 2's
// zoom_blow); the cast then straight at the screen's size (sc_art_sprite_view); the effects through tmp again, over it
#define SC_ART_KEY 0x0120u                       /* (tmp's clear for the effects: no art colour) */
static inline void sc_art_scene_sampled(uint16_t *dst, sc_art_rect r, const sc_art_scene *sc, sc_art_view v, uint16_t *tmp, uint32_t tmp_px)
{
    sc_art_rect w = { (v.x16 + r.x0 * v.step) >> 16, (v.y16 + (r.y0 - SC_ART_TOP) * v.step) >> 16, 0, 0 };
    int32_t x, y, sw;
    uint32_t i, k;
    uint8_t o[SC_ART_CHARS];
    w.x1 = ((v.x16 + (r.x1 - 1) * v.step) >> 16) + 1, w.y1 = ((v.y16 + (r.y1 - 1 - SC_ART_TOP) * v.step) >> 16) + 1;
    sw = w.x1 - w.x0;
    if ((uint32_t)(sw * (w.y1 - w.y0)) > tmp_px)
        return;                                  /* (cannot happen with step <= 1x: tmp holds a band's rect and more) */
    if (!sc_art_bg_skip) SC_ART_PROF(3, {
    SC_ART_COUNT(0);
    sc_art_bg_v(tmp, w, SC_ART_PAL, 0, SC_ART_TOP, 0);
    for (y = r.y0; y < r.y1; y++) {
        const uint16_t *row = tmp + (((v.y16 + (y - SC_ART_TOP) * v.step) >> 16) - w.y0) * sw;
        uint16_t *d = dst + (y - r.y0) * (r.x1 - r.x0);
        int32_t xs = v.x16 + r.x0 * v.step - (w.x0 << 16);
        for (x = 0; x < r.x1 - r.x0; x++, xs += v.step) d[x] = row[xs >> 16];
    }
    });
    if (sc_art_bg_post) sc_art_bg_post(dst, r);
    sc_art_order(sc->frame, o);
    SC_ART_PROF(4, for (k = 0; k < SC_ART_CHARS; k++) {
        i = o[k];
        sc_art_sprite_view(dst, r, sc->frame[i], sc_art_dx_of(sc, i), v,
                           sc_art_pal_of(sc, i), sc->keep[i]);
    });
    if (sc_art_fg_post) sc_art_fg_post(dst, r);
    if (!sc->nfx) return;
    {   /* the effects' world boxes met by this band's world rect (an effect draws only inside its box): only those
         * cleared, drawn and sampled; none: no pass (the whole band's clear and second sampling were most of a zoomed
         * band's time, 2026-12-28) */
        sc_art_rect u = {0, 0, 0, 0};
        for (i = 0; i < sc->nfx && i < SC_ART_FX_MAX; i++) {
            sc_art_rect b = sc_art_fx_box(&sc->fx[i]);
            if (b.y0 < 0 || b.y1 > 240) continue;   /* (as sc_art_fx_v: not drawn) */
            if (b.x0 < w.x0) b.x0 = w.x0;
            if (b.y0 < w.y0) b.y0 = w.y0;
            if (b.x1 > w.x1) b.x1 = w.x1;
            if (b.y1 > w.y1) b.y1 = w.y1;
            if (b.x0 >= b.x1 || b.y0 >= b.y1) continue;
            u = u.x0 < u.x1 ? sc_art_join(u, b) : b;
        }
        if (u.x0 >= u.x1) { SC_ART_COUNT(2); return; }
        SC_ART_COUNT(1);
        SC_ART_PROF(5, {
        for (y = u.y0; y < u.y1; y++)
            for (x = u.x0; x < u.x1; x++) tmp[(y - w.y0) * sw + (x - w.x0)] = SC_ART_KEY;
        for (i = 0; i < sc->nfx && i < SC_ART_FX_MAX; i++) SC_ART_PROF_FX(sc->fx[i].f, sc->nfx, sc_art_fx_v(tmp, w, &sc->fx[i], 0, SC_ART_TOP, 0));
        for (y = r.y0; y < r.y1; y++) {
            const int32_t wy = (v.y16 + (y - SC_ART_TOP) * v.step) >> 16;
            if (wy < u.y0 || wy >= u.y1) continue;
            const uint16_t *row = tmp + (wy - w.y0) * sw;
            uint16_t *d = dst + (y - r.y0) * (r.x1 - r.x0);
            int32_t xa = (((u.x0 << 16) - v.x16) / v.step) - 1;   /* (the screen columns over u, a column spare) */
            int32_t xb = (((u.x1 << 16) - v.x16) / v.step) + 2;
            if (xa < r.x0) xa = r.x0;
            if (xb > r.x1) xb = r.x1;
            for (x = xa; x < xb; x++) {
                const int32_t wx = (v.x16 + x * v.step) >> 16;
                if (wx < u.x0 || wx >= u.x1) continue;
                const uint16_t c = row[wx - w.x0];
                if (c != SC_ART_KEY) d[x - r.x0] = c;
            }
        }
        });
    }
}
static inline void sc_art_draw(uint16_t *dst, sc_art_rect r, const sc_art_scene *sc, sc_art_view v, uint16_t *tmp, uint32_t tmp_px)
{
    if (sc_art_view_shift(v) == 0) sc_art_scene_v(dst, r, sc, v.x16 >> 16, v.y16 >> 16, 0);   /* 1x: the world as it is */
    else sc_art_scene_sampled(dst, r, sc, v, tmp, tmp_px);   /* a zoom: the cast at the screen's size */
}

/* The camera's shots, by the clash: side A wide (1x), side B on the crew (2x: those standing). Each side A round win
 * (sc_clash: ties and side B's wins knock no one out) takes the next NPC standing (Speaker, Selector, MC): the camera
 * locks on it, it dims, then dithers away (16, 12, 8, 4, 0), and stays hidden in every shot; the third ends the clash.
 * A rematch (side A's wins back to 0) brings the crew back and resets the camera, a cut. A move eases
 * over SC_ART_CAM_MS, a frame a stage repaint: a slow repaint gives fewer frames, a stalled one a cut. 12 B. */
#define SC_ART_CAM_MS 450u
#define SC_ART_FADE_MS 120u
#define SC_ART_KO_HOLD_MS 600u
#define SC_ART_FADE_GONE 5u
static const uint8_t SC_ART_FADE_KEEP[SC_ART_FADE_GONE + 1u] = { 16, 16, 12, 8, 4, 0 };   // step 1 on: SC_ART_PAL_DIM
typedef struct {
    uint8_t from, to;          // shots: the camera moving while they differ
    uint8_t ko;                // the NPCs knocked out, a bit each
    uint8_t wins;              // side A's wins seen
    uint8_t fade, lvl;         // the NPC going (1 + its index; 0: none) and its step
    uint8_t u;                 // the move's progress for the frame drawn (Q8)
    uint8_t want_ko;           // the caller's: the NPCs beaten, a bit each (the one to fade); 0: the next standing
    uint32_t t;                // the move's start; at rest, the fade's last step
} sc_art_cam;
_Static_assert(sizeof(sc_art_cam) <= 16u, "the camera's state");
enum { SC_ART_CAM_IDLE, SC_ART_CAM_FRAME, SC_ART_CAM_FADE };
static inline sc_art_view sc_art_cam_view(const sc_art_cam *c)
{
    sc_art_view v = c->from == c->to ? sc_art_shot(c->to, c->ko)
                                     : sc_art_tween(sc_art_shot(c->from, c->ko), sc_art_shot(c->to, c->ko), sc_art_ease(c->u));
    if ((sc_art_nudge_x16 | sc_art_nudge_y16) && v.step < (1 << 16)) {   // (zoomed only: kept on the world, as a shot)
        v.x16 = sc_art_clamp(v.x16 + sc_art_nudge_x16, 0, (SC_ART_W << 16) - SC_ART_W * v.step);
        v.y16 = sc_art_clamp(v.y16 + sc_art_nudge_y16, SC_ART_TOP << 16, ((int32_t)SC_ART_HUD_Y << 16) - SC_ART_STAGE_H * v.step);
    }
    return v;
}
enum { SC_ART_HOLD_NONE, SC_ART_HOLD_WIDE, SC_ART_HOLD_P1, SC_ART_HOLD_FACE };   // Player1's attacks: wide (a round win),
                                     // on it (a combo); FACE + i: the clash's winner, close up
#define SC_ART_HOLD_SPOT (SC_ART_HOLD_FACE + SC_ART_CHARS)   // the venue's focal point (SC_ART_SHOT_SPOT): CLASH entered
#define SC_ART_HOLD_BODY (SC_ART_HOLD_SPOT + 1u)            // + i: character i's trick (ATTACK1), its full body (sc_art_cam_rule)
static inline int sc_art_hold_major(uint32_t hold) { return hold >= SC_ART_HOLD_FACE && hold <= SC_ART_HOLD_SPOT; }
static inline uint32_t sc_art_cam_want(const sc_art_cam *c, uint32_t side, uint32_t hold)
{   // side: 0 A (wide), 1 B (the crew), 2 + i: B with NPC i dubbing (the camera on it)
    if (hold >= SC_ART_HOLD_BODY)            // a trick: on its actor (a knock-out's lock first)
        return c->fade ? SC_ART_SHOT_KO + c->fade - 1u : SC_ART_SHOT_KO + (hold - SC_ART_HOLD_BODY) % SC_ART_CHARS;
    return hold >= SC_ART_HOLD_FACE ? SC_ART_SHOT_FACE + hold - SC_ART_HOLD_FACE   // (the winner's face first: a
                                                                                 // knock-out fades off the shot)
                   : c->fade ? SC_ART_SHOT_KO + c->fade - 1u
                   : hold == SC_ART_HOLD_P1 ? SC_ART_SHOT_P1
                   : hold || !side ? SC_ART_SHOT_WIDE : side >= 2u ? SC_ART_SHOT_KO + side - 2u : SC_ART_SHOT_CREW;
}
static inline void sc_art_cam_cut(sc_art_cam *c, uint32_t side)   // the stage put up: no move, a fade done
{
    if (c->fade) c->ko |= (uint8_t)(1u << (c->fade - 1u)), c->fade = 0;
    c->from = c->to = (uint8_t)sc_art_cam_want(c, side, 0);
}
// a pass with nothing pending: FRAME (draw the stage whole: a move's frame, or its end), FADE (the NPC's box), IDLE.
// hold (SC_ART_HOLD_*): Player1's attack, pending or playing: the camera wide or on it; a new knock-out waits for it
static inline uint32_t sc_art_cam_tick(sc_art_cam *c, uint32_t side, uint32_t wins_a, uint32_t hold, uint32_t now)
{
    uint32_t i, want;
    if (wins_a < c->wins) {                  // a new clash: the crew back, a cut
        c->wins = (uint8_t)wins_a, c->ko = 0, c->fade = 0;
        c->from = c->to = (uint8_t)sc_art_cam_want(c, side, 0);
        return SC_ART_CAM_FRAME;
    }
    if (!c->fade && (!hold || sc_art_hold_major(hold)) && wins_a > c->wins) {   // side B lost a round: the next one
                                             // standing goes (under the winner's close-up too: off the shot)
        c->wins++;
        const uint32_t beaten = c->want_ko & ~c->ko & ((1u << SC_ART_PLAYER1) - 1u);   // the one who lost it, if told
        for (i = 0; i < SC_ART_PLAYER1 && (beaten ? !(beaten >> i & 1u) : (c->ko >> i & 1u)); i++) {}
        if (i < SC_ART_PLAYER1) c->fade = (uint8_t)(i + 1u), c->lvl = 0;
    }
    want = sc_art_cam_want(c, side, hold);
    if (want != c->to && want == c->from && c->from != c->to) {   // back where it came from, mid-move: the move reversed
        const uint32_t done = (now - c->t) >= SC_ART_CAM_MS ? SC_ART_CAM_MS : now - c->t;   // (from the view it is at: no jump)
        c->from = c->to, c->to = (uint8_t)want, c->t = now - (SC_ART_CAM_MS - done), c->u = (uint8_t)(256u - done * 256u / (SC_ART_CAM_MS ? SC_ART_CAM_MS : 1u));
        return SC_ART_CAM_FRAME;
    }
    if (want != c->to) {                     // a new shot: from the last one (a move cut short goes on from its end)
        c->from = c->to, c->to = (uint8_t)want, c->t = now, c->u = 0;
        if (!SC_ART_CAM_MS) c->from = c->to;
        return SC_ART_CAM_FRAME;
    }
    if (c->from != c->to) {
        i = (now - c->t) * 256u / (SC_ART_CAM_MS ? SC_ART_CAM_MS : 1u);
        if (i >= 256u) c->from = c->to, c->t = now;
        else c->u = (uint8_t)i;
        return SC_ART_CAM_FRAME;
    }
    if (c->fade && now - c->t >= (c->lvl < SC_ART_FADE_GONE ? SC_ART_FADE_MS : SC_ART_KO_HOLD_MS)) {
        c->t = now;
        if (c->lvl < SC_ART_FADE_GONE) {
            if (++c->lvl == SC_ART_FADE_GONE) c->ko |= (uint8_t)(1u << (c->fade - 1u));
            return SC_ART_CAM_FADE;
        }
        c->fade = 0;                         // held: back to the side's shot, the next pass
    }
    return SC_ART_CAM_IDLE;
}
/* The stage's camera rules (CLASH, ARP; BOOT and HOME have no zooms): wide by default. A trick (ATTACK1, a single), by
 * an NPC or Player1, zooms on its actor's full body (SC_ART_SHOT_KO + i) and back out when it ends; a second trick by the
 * same actor while still in keeps the zoom (no out-and-in). A combo (ATTACK2..4) owed or playing is wide at once: it
 * cancels a zoom in, or one under way, from where the camera is (sc_art_cam_tick reverses a move mid-way). Between a
 * zoom's end and the next zoom in at least SC_ART_ZOOM_COOL_MS: a trick inside it plays wide, so back-to-back tricks and
 * combos never jitter in and out. The trick zooms never wait on the bars' fade (app.c bars_turn: they cut to black at
 * once and stay till the cooldown is over); the major moves (a knock-out, the winner's face, the venue's spot) keep it.
 * 8 B */
#define SC_ART_ZOOM_COOL_MS (SC_ART_CAM_MS + 400u)
typedef struct { uint8_t on, who; uint16_t _pad; uint32_t t; } sc_art_trick;   // the trick zoom: on, its actor; its end
// who: the actor of a trick owed or playing (-1: none); combo: a combo owed or playing. -> the hold (SC_ART_HOLD_*)
static inline uint32_t sc_art_cam_rule(sc_art_trick *z, int32_t who, int combo, uint32_t now)
{
    if (combo || who < 0 || (z->on && z->who != (uint32_t)who)) {   // wide: a combo's, or the trick over (or another's)
        if (z->on) z->on = 0, z->t = now ? now : 1u;   // (0: no zoom yet)
        if (combo) return SC_ART_HOLD_WIDE;
        if (who < 0) return SC_ART_HOLD_NONE;
    }
    if (!z->on && z->t && now - z->t < SC_ART_ZOOM_COOL_MS) return SC_ART_HOLD_NONE;   // cooling down: played wide
    z->on = 1, z->who = (uint8_t)who;
    return SC_ART_HOLD_BODY + (uint32_t)who;
}
static inline int sc_art_trick_cool(const sc_art_trick *z, uint32_t now)   // the cooldown on (the bars kept dark)
{
    return z->on || (z->t && now - z->t < SC_ART_ZOOM_COOL_MS);
}
/* The crew's groove: on their own turn (side B) those standing play their idle cycle; on side A's they hold its frame
 * 0 (a stare-down) until side A's hype this round (its pull-ups) reaches
 * SC_ART_HYPE_UNLOCK. No clash on (idle, done): they groove. Player1 always plays. */
#define SC_ART_HYPE_UNLOCK 2u
/* The attacks: Player1's Attack1 on each side A round win (the camera wide first, at rest; the knock-out after it),
 * side B's NPC dubbing's on each of its tricks (app.c npc_turn; the camera at rest on it). Each plays once, then the
 * idle again: never started on a pass a move or cut draws. */
static inline uint32_t sc_art_crew_groove(uint32_t live, uint32_t side, uint32_t pulls)
{
    return !live || side || pulls >= SC_ART_HYPE_UNLOCK;
}
static inline void sc_art_cam_scene(const sc_art_cam *c, sc_art_scene *sc)   // keep and dim, by the knock-outs
{
    uint32_t i;
    sc->dim = sc->flash = 0, sc->hit_dx = 0, sc->hit_who = 0;
    sc->nfx = 0;                             /* (the app adds its effects after) */
    for (i = 0; i < SC_ART_CHARS; i++) sc->keep[i] = c->ko >> i & 1u ? 0u : 16u;
    if (c->fade) {
        sc->keep[c->fade - 1u] = SC_ART_FADE_KEEP[c->lvl];
        if (c->lvl) sc->dim = (uint8_t)(1u << (c->fade - 1u));
    }
}

/* The Home scene (home_art.h): the redwood clearing (opaque, a 240 x 240 image: rows 0..SC_ART_TOP - 1 the sky under
 * the header, drawn dimmed; SC_ART_TOP .. 239 the scene, 1:1) and Player1 V2 in it, stepping through its clips (app.c
 * home_turn). In flash deflate-packed (engine/inflate.c): unpacked into an sc_home_mem in the pool, the backdrop once,
 * a clip when Player1 steps into it (a few ms in the main loop); drawn from there, 4 bits a pixel. 1:1, no camera. */
typedef struct {
    uint8_t img[SC_HOME_IMG_BYTES];      // the backdrop unpacked (or BOOT's, while the opening scene shows)
    uint8_t clip[SC_HOME_CLIP_BUF];      // the clip Player1 is in, unpacked: its frames' boxes, one after another
    uint8_t img_ok, clip_at;             // img holds HOME's backdrop (1), BOOT's (2) or a CLASH venue's (3 +: app.c); clip holds this clip (+ 1; 0: none)
    uint16_t bad;                        // streams that did not unpack whole (a corrupt image: drawn as black)
} sc_home_mem;
static inline int sc_art_unpack_z(uint8_t *dst, uint32_t cap, const sc_art_pack *p, const uint8_t *z)   // z: its streams
{
    const int32_t n = p->len <= cap ? sc_inflate(dst, p->len, z + p->z, p->zlen) : -1;
    if (n == (int32_t)p->len) return 1;
    for (uint32_t i = 0; i < cap; i++) dst[i] = 0;
    return 0;
}
static inline int sc_art_unpack(uint8_t *dst, uint32_t cap, const sc_art_pack *p) { return sc_art_unpack_z(dst, cap, p, SC_HOME_Z); }   // 1: whole; else dst zeroed
static inline void sc_home_load(sc_home_mem *m, uint32_t clip)   // the backdrop and this clip unpacked (if not already)
{
    if (m->img_ok != 1u) { m->bad += !sc_art_unpack(m->img, sizeof m->img, &SC_HOME_PACK[0]); m->img_ok = 1; }
    if (clip < SC_HOME_CLIPS + SC_BOOT_PACKS && m->clip_at != clip + 1u) {   // (RAISE and PLAYING: BOOT's streams)
        m->bad += !sc_art_unpack(m->clip, sizeof m->clip, &SC_HOME_PACK[1u + clip]);
        m->clip_at = (uint8_t)(clip + 1u);
    }
}
/* The opening scene (app.c intro): BOOT's backdrop and Player1's clips there (home_art.h SC_BOOT_FRAME), a frame
 * placed by the caller: its box at the anchor (ax, ay) + its (dx, dy). Its clip is a stream of SC_HOME_PACK (IDLE is
 * HOME's STANDING), unpacked into the same clip buffer */
static inline void sc_boot_load(sc_home_mem *m, uint32_t clip)
{
    if (m->img_ok != 2u) { m->bad += !sc_art_unpack(m->img, sizeof m->img, &SC_BOOT_PACK); m->img_ok = 2; }
    if (clip < SC_HOME_CLIPS + SC_BOOT_PACKS && m->clip_at != clip + 1u) {
        m->bad += !sc_art_unpack(m->clip, sizeof m->clip, &SC_HOME_PACK[1u + clip]);
        m->clip_at = (uint8_t)(clip + 1u);
    }
}
// frame f's box at anchor (ax, ay), unclipped; flip: mirrored about the anchor's column (a box dx..dx + w right of it
// lands -dx - w..-dx: the figure facing the other way where it stood)
static inline sc_art_rect sc_boot_box_f(uint32_t f, int32_t ax, int32_t ay, int flip)
{
    const sc_boot_frame *b = &SC_BOOT_FRAME[f % SC_BOOT_FRAMES];
    const int32_t x0 = sc_art_mirror_x(ax + b->dx, b->w, 2 * ax, flip);
    sc_art_rect r = { x0, ay + b->dy, x0 + b->w, ay + b->dy + b->h };
    return r;
}
static inline sc_art_rect sc_boot_box(uint32_t f, int32_t ax, int32_t ay) { return sc_boot_box_f(f, ax, ay, 0); }
_Static_assert(SC_ART_TOP + SC_HOME_BG_H == 240u && SC_HOME_SKY_H == (uint32_t)SC_ART_TOP
               && SC_HOME_IMG_BYTES == 240u * 240u / 2u,
               "the Home backdrop and the boot screen: the whole screen, the sky's rows under the header");
#ifndef SC_HOME_FLIP
#define SC_HOME_FLIP 0           // 1: Player1 mirrored at home, about the screen's centre column (the walk-in from the left)
#endif
// a frame's left column on the screen, dx right of where it was drawn (the walk-in's slide; mirrored: dx to the left)
static inline int32_t sc_home_x(const sc_art_frame *a, int32_t dx)
{
    return sc_art_mirror_x(a->x, a->w, SC_ART_W, SC_HOME_FLIP) + (SC_HOME_FLIP ? -dx : dx);
}
static inline sc_art_rect sc_home_box_d(uint32_t pos, int32_t dx)   // Player1's frame at step pos, on the screen (clipped to it)
{
    const sc_art_frame *a = &SC_HOME_FRAME[SC_HOME_SEQ[pos % SC_HOME_SEQ_LEN]];
    const int32_t x = sc_home_x(a, dx);
    sc_art_rect b = { sc_art_clamp(x, 0, SC_ART_W), a->y, sc_art_clamp(x + a->w, 0, SC_ART_W), a->y + a->h };
    return b;
}
static inline sc_art_rect sc_home_box(uint32_t pos) { return sc_home_box_d(pos, 0); }
/* Player1's clips (home_art.h SC_HOME_SEQ, in order): WALKING_NW (in from the screen's right to its centre), TURNAROUND,
 * STANDING (the idle, looped while there is no music), SITDOWN, SITTING (looped while the music plays), SIT_PUSHBUTTON.
 * A step each frame. The walk-in and the turn play once, music or not; STANDING loops in silence (at SC_HOME_IDLE_MS a
 * step: no clock to keep), *held set once its first loop is done; the music takes it on to SITDOWN from the loop's
 * first frame (SITDOWN's first frame is STANDING's first pose, left out): music mid-loop, the loop finished first.
 * SITDOWN goes on into SITTING, or back up in silence (reversed), into STANDING's loop again. SITTING: a knob or button touched within the last second (touched) plays SIT_PUSHBUTTON once,
 * then SITTING again (once more if still touched); silence finishes SITTING's loop, then stands up (SITDOWN reversed).
 * Each clip's last frame leads into the next's first (the converter's frame choice). *held is the caller's: 0 at the
 * walk-in, kept between steps.
 * The keys played (keys: one held, or let go within the last second; app.c HOME_KEYS_MS): standing, Player1 raises the
 * melodica (RAISE, the FM-1 put away) and plays it (PLAYING looped); sitting, it stands up first (SITDOWN reversed; SITTING's
 * loop finished, SIT_PUSHBUTTON's first). The keys stopped: RAISE reversed (the melodica lowered), then STANDING's first
 * frame, held: in silence it stays; with the music it sits (SITDOWN, SITTING) */
static inline uint32_t sc_home_next_k(uint32_t pos, int audible, int touched, int keys, uint8_t *held)
{
    if (pos >= SC_HOME_SEQ_LEN) { *held = 0; return 0; }
    if (pos < SC_HOME_STANDING) { *held = 0; return pos + 1u; }
    if (pos < SC_HOME_SITDOWN) {
        if (keys) { *held = 0; return SC_HOME_RAISE; }   // the melodica up
        if (pos == SC_HOME_STANDING && *held && audible) { *held = 0; return SC_HOME_SITDOWN; }   // the music: sat down
        if (pos + 1u < SC_HOME_SITDOWN) return pos + 1u;
        *held = 1;                                   // the loop's end: its first frame again (the idle loops on)
        return SC_HOME_STANDING;
    }
    *held = 0;
    if (pos < SC_HOME_SITTING) {
        if (audible && !keys) return pos + 1u;
        if (pos > SC_HOME_SITDOWN) return pos - 1u;
        *held = 1;                                   // stood up: into STANDING's loop again
        return SC_HOME_STANDING;
    }
    if (pos < SC_HOME_SIT_PUSHBUTTON) {
        if (!audible || keys) return pos + 1u < SC_HOME_SIT_PUSHBUTTON ? pos + 1u : SC_HOME_SITTING - 1u;
        if (touched) return SC_HOME_SIT_PUSHBUTTON;
        return pos + 1u < SC_HOME_SIT_PUSHBUTTON ? pos + 1u : SC_HOME_SITTING;
    }
    if (pos < SC_HOME_RAISE)
        return pos + 1u < SC_HOME_RAISE ? pos + 1u : keys ? SC_HOME_SITTING - 1u : audible && touched ? SC_HOME_SIT_PUSHBUTTON : SC_HOME_SITTING;
    if (pos < SC_HOME_PLAYING) {             // RAISE: up while the keys play (into PLAYING), else back down
        if (keys) return pos + 1u;
        if (pos > SC_HOME_RAISE) return pos - 1u;
        *held = 1;                           // lowered: STANDING's first frame, held (the music: on to SITDOWN)
        return SC_HOME_STANDING;
    }
    if (keys) return pos + 1u < SC_HOME_SEQ_LEN ? pos + 1u : SC_HOME_PLAYING;
    return SC_HOME_PLAYING - 1u;             // the keys stopped: RAISE reversed
}
static inline uint32_t sc_home_next(uint32_t pos, int audible, int touched, uint8_t *held) { return sc_home_next_k(pos, audible, touched, 0, held); }
// the clip step pos is in: 0 WALKING_NW, 1 TURNAROUND, 2 STANDING, 3 SITDOWN, 4 SITTING, 5 SIT_PUSHBUTTON; RAISE and
// PLAYING BOOT's (SC_HOME_RAISE_CLIP, SC_HOME_PLAYING_CLIP)
static inline uint32_t sc_home_clip(uint32_t pos)
{
    return pos < SC_HOME_TURNAROUND ? 0u : pos < SC_HOME_STANDING ? 1u : pos < SC_HOME_SITDOWN ? 2u : pos < SC_HOME_SITTING ? 3u
         : pos < SC_HOME_SIT_PUSHBUTTON ? 4u : pos < SC_HOME_RAISE ? 5u : pos < SC_HOME_PLAYING ? SC_HOME_RAISE_CLIP : SC_HOME_PLAYING_CLIP;
}
/* the stage's cast into buf (HOME's clip buffer, SC_HOME_CLIP_BUF B): each character's frame now unpacked into its slot,
 * if the slot holds another (key: each slot's, the caller's: its frame + 1, HOME's clip 0x100 + clip; 0 nothing), as
 * HOME's sc_home_load does its clip. Returns the streams that did not unpack whole (that slot zeroed: drawn as nothing) */
_Static_assert(SC_ART_SLOTS_BYTES <= SC_HOME_CLIP_BUF, "the stage's cast: its slots in HOME's clip buffer");
static inline uint32_t sc_art_stage_load(uint8_t *buf, uint16_t key[SC_ART_CHARS], const uint8_t frame[SC_ART_CHARS])
{
    uint32_t i, bad = 0;
    for (i = 0; i < SC_ART_CHARS; i++) {
        const uint32_t f = frame[i];
        const uint32_t k = sc_art_from_home(f) ? 0x100u + sc_home_clip(sc_art_home_step(f)) : f + 1u;
        if (key[i] == k) continue;
        const sc_art_pack *hp = &SC_HOME_PACK[1u + (k - 0x100u) % (SC_HOME_CLIPS + SC_BOOT_PACKS)];
        bad += sc_art_from_home(f) ? (hp->len <= SC_ART_SLOT_LEN[i] ? !sc_art_unpack(buf + SC_ART_SLOT[i], SC_ART_SLOT_LEN[i], hp)
                                      : sc_inflate_head(buf + SC_ART_SLOT[i], SC_ART_SLOT_LEN[i], SC_HOME_Z + hp->z, hp->zlen)
                                        != (int32_t)SC_ART_SLOT_LEN[i])   /* (HOME's PLAYING, longer than the slot: its
                                                                           * head, the frames that fit: FOREST SOUND's) */
                                   : !sc_art_unpack_z(buf + SC_ART_SLOT[i], SC_ART_SLOT_LEN[i], &SC_ART_FPACK[f % SC_ART_FRAMES], SC_ART_Z);
        key[i] = (uint16_t)k;
    }
    sc_art_slot_px = buf;
    return bad;
}
/* ...tied to the tempo: SITTING once in two beats, its step locked to the clock's tick (24 a beat), while the music plays
 * untouched; the other clips' steps as long as SITTING's (2 beats / 4: 250 ms at 120 BPM), held to 80 .. 320 ms; the walk-in
 * and the turn at their own pace (SC_HOME_WALK_MS: the stride 8 or 9 px) */
#define SC_HOME_LOOP_TICKS (2u * 24u)
#define SC_HOME_WALK_MS 120u
/* ---- the melodica's bob, played by the notes (BOOT's theme, HOME's keys), not a clock. PLAY's 9 frames: 0 at rest,
 * the head dipping in 1 and 2 (its lowest), rising and swaying back through 3..8 into 0. A note-on starts the dip at
 * once (at rest, or rising from 3 on: a note mid-dip rides it); the dip takes SC_BOB_DIP_MS a frame, the rise the gap
 * since the last note shared over its 7 steps (SC_BOB_MIN_MS..SC_BOB_MAX_MS a frame: a fast run rides the dips, a
 * slow one sways), then it rests on 0 until the next note. 12 B. */
#define SC_BOB_FRAMES 9u
#define SC_BOB_DIP_MS 70u
#define SC_BOB_MIN_MS 45u
#define SC_BOB_MAX_MS 150u
typedef struct { uint32_t due, last; uint16_t gap; uint8_t f, run; } sc_bob;
static inline int sc_bob_note(sc_bob *b, uint32_t now)   // a note-on: 1 if the frame changed
{
    uint32_t g = b->last ? now - b->last : 600u;
    b->gap = (uint16_t)(g < 200u ? 200u : g > 1200u ? 1200u : g), b->last = now | 1u;
    if (b->f != 0u && b->f < 3u) return 0;   /* (mid-dip: it rides it) */
    b->f = 1u, b->run = 1u, b->due = now + SC_BOB_DIP_MS;
    return 1;
}
static inline int sc_bob_tick(sc_bob *b, uint32_t now)   // each pass: 1 if the frame changed
{
    if (!b->run || (int32_t)(now - b->due) < 0) return 0;
    b->f = (uint8_t)((b->f + 1u) % SC_BOB_FRAMES);
    if (b->f == 0u) { b->run = 0u; return 1; }   /* at rest till the next note */
    uint32_t ms = b->f < 3u ? SC_BOB_DIP_MS : (b->gap - 2u * SC_BOB_DIP_MS) / 7u;
    b->due = now + (ms < SC_BOB_MIN_MS ? SC_BOB_MIN_MS : ms > SC_BOB_MAX_MS ? SC_BOB_MAX_MS : ms);
    return 1;
}
// the walk-in's slide: how far right of its place Player1 is at step pos, ms into it. Smooth (a pixel at a time, by the
// clock), not a stride a step: SC_HOME_WALK_DX0 at its start, 0 as the turn starts
static inline int32_t sc_home_walk_dx(uint32_t pos, uint32_t ms)
{
    const int32_t len = (int32_t)(SC_HOME_TURNAROUND * SC_HOME_WALK_MS);
    if (pos >= SC_HOME_TURNAROUND) return 0;
    const int32_t prog = (int32_t)(pos * SC_HOME_WALK_MS + (ms < SC_HOME_WALK_MS ? ms : SC_HOME_WALK_MS));
    return (int32_t)SC_HOME_WALK_DX0 * (len - prog) / len;
}
// a loop of frames once in beats at the tempo: one frame's ms (bpm_x100 > 0, frames > 0). Shared by HOME's clips and
// the stage's idles and grooves (SC_ART_LOOP_BEATS)
static inline uint32_t sc_art_beat_step_ms(uint32_t bpm_x100, uint32_t frames, uint32_t beats)
{
    return beats * 60u * 100000u / (bpm_x100 * (frames ? frames : 1u));
}
#define SC_ART_LOOP_BEATS 2u      // the stage's idle / groove loops: once in two beats (HOME's too)
#define SC_ART_LOOP_MS_MIN 80u
#define SC_ART_LOOP_MS_MAX 400u   // (5 frames at 60 BPM)
static inline uint32_t sc_home_step_ms(uint32_t bpm_x100)
{
    const uint32_t ms = bpm_x100 ? sc_art_beat_step_ms(bpm_x100, SC_HOME_SIT_PUSHBUTTON - SC_HOME_SITTING, SC_ART_LOOP_BEATS) : SC_HOME_FRAME_MS;
    return ms < 80u ? 80u : ms > 320u ? 320u : ms;
}
#define SC_HOME_IDLE_MS 260u     // STANDING's step in silence (the idle's own pace: four frames, about a second)
static inline uint32_t sc_home_due_idle(uint32_t pos, uint32_t bpm_x100, int audible);
#define SC_HOME_SIT_MS 110u      // SITDOWN's step, down or back up: a move of its own, not the beat's (at reggae's tempos
                                 // the loop pace's 320 ms cap: 1.3 s a move at 3 fps, slow and choppy: user)
static inline uint32_t sc_home_due_ms(uint32_t pos, uint32_t bpm_x100)   // how long step pos shows (timer-driven)
{
    if (pos >= SC_HOME_SITDOWN && pos < SC_HOME_SITTING) return SC_HOME_SIT_MS;
    return pos < SC_HOME_STANDING || pos >= SC_HOME_RAISE ? SC_HOME_WALK_MS : sc_home_step_ms(bpm_x100);   // (RAISE, PLAYING: the keys' pace)
}
static inline uint32_t sc_home_due_idle(uint32_t pos, uint32_t bpm_x100, int audible)   // ...STANDING in silence: its own pace
{
    return !audible && pos >= SC_HOME_STANDING && pos < SC_HOME_SITDOWN ? SC_HOME_IDLE_MS : sc_home_due_ms(pos, bpm_x100);
}
// SITTING's step at this tick while it plays on (untouched, audio on); else SC_HOME_SEQ_LEN
static inline uint32_t sc_home_loop_at(uint32_t pos, uint32_t tick, int audible, int touched)
{
    const uint32_t ph = tick % SC_HOME_LOOP_TICKS;
    if (!audible || touched || pos < SC_HOME_SITTING || pos >= SC_HOME_SIT_PUSHBUTTON) return SC_HOME_SEQ_LEN;
    return SC_HOME_SITTING + ph * (SC_HOME_SIT_PUSHBUTTON - SC_HOME_SITTING) / SC_HOME_LOOP_TICKS;
}
_Static_assert(SC_HOME_WALKING_NW == 0u && SC_HOME_WALKING_NW < SC_HOME_TURNAROUND && SC_HOME_TURNAROUND < SC_HOME_STANDING
               && SC_HOME_STANDING < SC_HOME_SITDOWN && SC_HOME_SITDOWN < SC_HOME_SITTING && SC_HOME_SITTING < SC_HOME_SIT_PUSHBUTTON
               && SC_HOME_SIT_PUSHBUTTON < SC_HOME_RAISE && SC_HOME_RAISE < SC_HOME_PLAYING && SC_HOME_PLAYING < SC_HOME_SEQ_LEN,
               "Player1's clips: the walk-in, the turn, STANDING, SITDOWN, SITTING, SIT_PUSHBUTTON, RAISE, PLAYING last");
static inline void sc_home_draw_d(sc_home_mem *m, uint16_t *dst, sc_art_rect r, uint32_t pos, const uint16_t *pal, int32_t dx)   // r: stage rows; dx: the slide
{
    const sc_art_frame *a = &SC_HOME_FRAME[SC_HOME_SEQ[pos % SC_HOME_SEQ_LEN]];
    sc_home_load(m, sc_home_clip(pos % SC_HOME_SEQ_LEN));
    if (!sc_home_bg_skip) sc_art_px4_v(dst, r, 0, 0, SC_ART_W, 240, m->img, pal, 1);
    if (sc_home_bg_post) sc_home_bg_post(dst, r);   // (app.c: DUB VISION behind Player1, FOREST SOUND unlocked)
    if (sc_home_zoom > 256u) {               // (zoomed, as FOREST SOUND's camera: about its feet, slid to sc_home_zoom_cx)
        const int32_t x0 = sc_home_x(a, dx), q = sc_home_zoom, w = a->w * q / 256, h = a->h * q / 256;
        const int32_t cx = sc_home_zoom_cx >= 0 ? sc_home_zoom_cx : x0 + a->w / 2, by = a->y + a->h;
        const sc_art_rect b = {cx - w / 2, by - h, cx - w / 2 + w, by};
        sc_art_px4_world(dst, r, b, a->w, a->h, m->clip + a->off, 0, SC_ART_TOP, 0, pal, 16u, SC_HOME_FLIP, (uint32_t)q);
    } else
        sc_art_px4_vf(dst, r, sc_home_x(a, dx), a->y, a->w, a->h, m->clip + a->off, pal, 0, SC_HOME_FLIP);
}
static inline void sc_home_draw(sc_home_mem *m, uint16_t *dst, sc_art_rect r, uint32_t pos, const uint16_t *pal)
{
    sc_home_draw_d(m, dst, r, pos, pal, 0);
}
static inline void sc_boot_draw_f(sc_home_mem *m, uint16_t *dst, sc_art_rect r, uint32_t f, int32_t ax, int32_t ay,
                                  const uint16_t *pal, int flip)   // r: screen rows; pal: SC_ART_PAL, or faded; flip: mirrored
{
    const sc_boot_frame *b = &SC_BOOT_FRAME[f % SC_BOOT_FRAMES];
    const sc_art_rect bx = sc_boot_box_f(f, ax, ay, flip);
    sc_boot_load(m, b->clip);
    sc_art_px4_v(dst, r, 0, 0, SC_ART_W, 240, m->img, pal, 1);
    sc_art_px4_vf(dst, r, bx.x0, bx.y0, b->w, b->h, m->clip + b->off, pal, 0, flip);
}
static inline void sc_boot_draw(sc_home_mem *m, uint16_t *dst, sc_art_rect r, uint32_t f, int32_t ax, int32_t ay,
                                const uint16_t *pal)
{
    sc_boot_draw_f(m, dst, r, f, ax, ay, pal, 0);
}
static inline void sc_home_sky(sc_home_mem *m, uint16_t *dst, sc_art_rect r, const uint16_t *pal)   // r: screen rows 0..SC_HOME_SKY_H - 1
{
    sc_home_load(m, 0xFFu);                  // (the backdrop only: no clip. SC_HOME_CLIPS was BOOT's first since BOOT's streams
                                             // joined the pack: each header unpacked it over Player1's, ~33 KB, then Player1's again)
    sc_art_px4_v(dst, r, 0, 0, SC_ART_W, (int32_t)SC_HOME_SKY_H, m->img, pal, 1);
}
#endif
