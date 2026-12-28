#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""DUB CLASH effect objects (records, blasts, sparks: app/ui/fx_art.h), apart from the characters' clips: small
looping frames in the stage's 16-colour palette (app/ui/clash_art.h SC_ART_PAL), run-length coded as the stage's
sprites (art.h sc_art_rle_vf: per row a 2-byte offset, then runs of (length - 1) << 4 | colour, colour 0 clear).
The app moves, flips and times them (app.c fx_fire); the art is only the frames.

  tools/convert_fx.py [--ms 60] NAME=DIR_OR_GLOB [NAME=...]   each a kind: its PNGs in name order, alpha < 128 clear
  tools/convert_fx.py --coded                                 the NPCs' and Player1's attack effects, drawn in code (below)
  tools/convert_fx.py --coded --procedural                    ...their boxes only: app/ui/fx_draw.h draws them (shipped)

Writes app/ui/fx_art.h (--out to change). A kind's own ms: NAME=DIR@MS. Frames are cropped to their lit box and
centred on the kind's first frame's centre (the anchor the app positions)."""
import argparse
import glob
import math
import os
import re
import sys
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent


def palette():
    """SC_ART_PAL's 16 colours as RGB (its RGB565 values byte-swapped, as the app keeps them)"""
    src = (ROOT / "app/ui/clash_art.h").read_text()
    vals = [int(v) for v in re.search(r"SC_ART_PAL\[16\] = \{([^}]*)\}", src).group(1).split(",")]
    out = []
    for v in vals:
        v = (v & 255) << 8 | v >> 8
        out.append(((v >> 11) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31))
    return out


def index_of(rgba, pal):
    """the nearest palette colour (1..15: 0 is clear; black is 1), or 0 for a clear pixel"""
    r, g, b, a = rgba
    if a < 128:
        return 0
    return 1 + min(range(15), key=lambda i: (pal[i + 1][0] - r) ** 2 + (pal[i + 1][1] - g) ** 2 + (pal[i + 1][2] - b) ** 2)


def rle(px, w, h):
    """a frame's rows: the offset table (2 bytes a row, from the frame's start), then each row's runs"""
    rows = []
    for y in range(h):
        runs, x = [], 0
        while x < w:
            c, n = px[y * w + x], 1
            while x + n < w and n < 16 and px[y * w + x + n] == c:
                n += 1
            runs.append((n - 1) << 4 | c)
            x += n
        rows.append(bytes(runs))
    out, off = bytearray(), 2 * h
    for r in rows:
        out += bytes((off & 255, off >> 8))
        off += len(r)
    for r in rows:
        out += r
    return bytes(out)


def coded():
    """the NPCs' attack effects, drawn here (no bitmap source), arcade style (a black outline round every effect, hot
    colours, white cores), each 4 frames looped:
    DUBPLATE  TUBBY-BOT's thrown record: a spinning dubplate, light rim, rasta label, a fire trail behind it
    PULSE     the sound waves out of a speaker stack (ATTACK1): thick rings, white to gold to orange, moving out
    BLAST     ARK-201's sound-wave blast: a hadouken-like ball of blue energy, white core, flame tail, rings round it
    SHOCK     PROF-SCI's bass drop: a wall of fire rolling along the ground, a white crest, dust thrown up
    HIT       the spark where an attack lands: a starburst, white then gold then orange, burning out
    ZAP       an NPC's ATTACK1 (its FM-1 pushing the sound system): electricity crackling in the air round it, three
              jagged bolts from a hot point (white cores, blue glow), sparks off them; each frame its own (ZAP_V, ZAP_D:
              fixed vertices, fx_draw.h's the same)"""
    C = {k: v for k, v in zip("KNGgRYVWwBbLlOD", [(0, 0, 0), (24, 40, 82), (90, 85, 74), (131, 117, 156), (255, 0, 74),
         (255, 238, 32), (0, 230, 49), (255, 242, 238), (197, 194, 197), (41, 174, 255), (24, 40, 82), (255, 206, 172),
         (255, 161, 0), (255, 161, 0), (172, 80, 49)])}
    def new(w, h): return Image.new("RGBA", (w, h), (0, 0, 0, 0))
    def put(im, x, y, c):
        x, y = int(round(x)), int(round(y))
        if 0 <= x < im.width and 0 <= y < im.height: im.putpixel((x, y), C[c] + (255,))
    def outline(im):                         # the arcade outline: black round every lit pixel (8 neighbours)
        o = im.copy(); w, h = im.size; px = im.load()
        for y in range(h):
            for x in range(w):
                if px[x, y][3]: continue
                if any(0 <= x + dx < w and 0 <= y + dy < h and px[x + dx, y + dy][3]
                       for dx in (-1, 0, 1) for dy in (-1, 0, 1)):
                    o.putpixel((x, y), C["K"] + (255,))
        return o
    def blob(im, cx, cy, rx, ry, bands, wob=0.0, ph=0.0):   # an ellipse in bands (core first), its edge wobbling
        for y in range(im.height):
            for x in range(im.width):
                dx, dy = (x - cx) / rx, (y - cy) / ry
                a = math.atan2(dy, dx)
                d = math.hypot(dx, dy) / (1 + wob * math.sin(5 * a + ph) + wob * 0.6 * math.sin(9 * a - 2 * ph))
                for r, c in bands:
                    if d < r: put(im, x, y, c); break
    out = []
    fr = []                                  # DUBPLATE: 54 x 22, the record at the front (right), its trail behind
    for f in range(4):
        im = new(54, 22)
        for y in range(22):                  # the fire trail: a tapering flame, hotter near the record, flickering
            for x in range(4, 42):
                t = (42 - x) / 38.0          # 0 at the record, 1 at the tail's end
                half = 7.5 * (1 - t) ** 0.7 * (0.85 + 0.15 * math.sin(f * 1.9 + x * 0.7))
                if abs(y - 11) <= half:
                    u = abs(y - 11) / max(half, 0.5)
                    put(im, x, y, "W" if t < 0.25 and u < 0.5 else "Y" if t < 0.5 and u < 0.8 else "O" if t < 0.8 else "R")
        for y in range(22):
            for x in range(54):
                dx, dy = (x - 42) / 11.0, (y - 11) / 7.5
                d = math.hypot(dx, dy)
                if d >= 1.0: continue
                a = (math.degrees(math.atan2(dy, dx)) - f * 90) % 360
                c = ("K" if d < 0.1 else "RYV"[int(a // 120) % 3]) if d < 0.38 else \
                    ("W" if (a < 60 or 180 <= a < 240) else "w") if d > 0.8 else "N" if int(d * 10) % 2 else "K"
                put(im, x, y, c)
        fr.append(outline(im))
    out.append(("DUBPLATE", fr, 40))
    fr = []                                  # PULSE: 54 x 100, two thick rings moving out 5 px a frame (a whole stack's)
    for f in range(4):
        im = new(54, 100)
        for k in range(2):
            r = 10 + 20 * k + 5 * f
            cs = "WWYO" if r < 24 else "YYOR" if r < 40 else "OORR"
            for t in range(-116, 117, 1):
                for w, c in zip((0, 1, 2, 3), cs):
                    rr = r + w
                    put(im, 2 + rr * math.cos(math.radians(t / 2)), 50 + rr * math.sin(math.radians(t / 2)) * 1.2, c)
        fr.append(outline(im))
    out.append(("PULSE", fr, 60))
    fr = []                                  # BLAST: 64 x 48, the ball at the front, its flame tail, a ring
    for f in range(4):
        im = new(64, 48)
        for k in range(10):                  # the tail: tongues of blue flame behind
            y0 = 24 + ((k * 7 + f * 5) % 21) - 10
            L = 14 + (k * 11 + f * 7) % 16
            for x in range(40 - L, 40):
                t = (40 - x) / L
                for dy in range(-3, 4):
                    if abs(dy) <= 3.5 * (1 - t): put(im, x, y0 + dy, "W" if t < 0.25 and abs(dy) < 2 else "B" if t < 0.7 else "N")
        blob(im, 44, 24, 15, 13, [(0.42, "W"), (0.72, "B"), (1.0, "N")], 0.08, f * 1.6)
        r = 16 + 2 * f                       # the ring round it, rolling
        for t in range(-70, 71, 1):
            put(im, 44 + r * math.cos(math.radians(t)) * 0.9, 24 + r * math.sin(math.radians(t)) * 1.25, "W" if f % 2 else "B")
        fr.append(outline(im))
    out.append(("BLAST", fr, 50))
    fr = []                                  # SHOCK: 70 x 40, a wall of fire on the ground, its base the bottom row
    for f in range(4):
        im = new(70, 40)
        for x in range(70):
            h = 30 * math.exp(-((x - 48) / 11.0) ** 2) + 9 * math.exp(-((x - 22) / 14.0) ** 2)
            h *= 0.82 + 0.18 * math.sin(f * 1.7 + x * 0.55)
            for y in range(int(h) + 1):
                u = y / max(h, 1)
                c = "W" if u > 0.86 and x > 34 else "Y" if u > 0.55 else "O" if u > 0.22 else "R"
                put(im, x, 39 - y, c)
        for k in range(9):                   # dust and embers off the crest
            put(im, 30 + (k * 9 + f * 7) % 30, 39 - 30 - (k * 5 + f * 3) % 9, "Y" if k % 3 else "W")
        fr.append(outline(im))
    out.append(("SHOCK", fr, 50))
    fr = []                                  # HIT: 48 x 48, a starburst growing then burning out
    for f in range(4):
        im = new(48, 48)
        R = [12, 23, 23, 22][f]
        inner = [0, 3, 8, 15][f]
        cs = ["W", "W", "Y", "O"][f]
        for k in range(10):                  # ten spikes, every other long
            a = math.radians(k * 36 + 18 * (f % 2))
            L = R if k % 2 == 0 else R * 0.62
            for t in range(int(inner), int(L)):
                w = max(0, int(4.5 * (1 - t / L)))
                for q in range(-w, w + 1):
                    put(im, 24 + t * math.cos(a) - q * math.sin(a), 24 + t * math.sin(a) + q * math.cos(a),
                        cs if t < L * 0.6 else "Y" if cs == "W" else "R")
        if f < 3: blob(im, 24, 24, [7, 9, 8][f], [7, 9, 8][f], [(0.6, "W"), (1.0, "Y" if f < 2 else "O")])
        fr.append(outline(im))
    out.append(("HIT", fr, 80))
    fr = []                                  # ZAP: 44 x 44, per pixel as fx_draw.h (sc_fx_zap): bolts, sparks, a core
    for f in range(4):
        im = new(44, 44)
        for y in range(44):
            for x in range(44):
                c = zap_px(f, x, y)
                if c: put(im, x, y, c)
        fr.append(outline(im))
    out.append(("ZAP", fr, 60))
    return out


ZAP_V = [[[(22, 22), (20, 26), (23, 31), (18, 34), (21, 39)], [(22, 22), (22, 18), (17, 17), (18, 13), (13, 12)], [(22, 22), (25, 24), (29, 21), (31, 27), (36, 23)]], [[(22, 22), (19, 23), (18, 28), (13, 27), (14, 33)], [(22, 22), (22, 17), (17, 15), (19, 10), (13, 8)], [(22, 22), (26, 24), (30, 19), (34, 25), (38, 21)]], [[(22, 22), (23, 17), (17, 15), (22, 9), (16, 7)], [(22, 22), (24, 26), (29, 22), (30, 28), (36, 24)], [(22, 22), (18, 24), (19, 29), (14, 31), (16, 36)]], [[(22, 22), (26, 20), (23, 14), (31, 13), (28, 8)], [(22, 22), (23, 26), (28, 27), (26, 32), (32, 33)], [(22, 22), (18, 21), (15, 26), (10, 22), (8, 28)]]]
ZAP_D = [[(7, 33), (39, 27), (20, 31), (30, 30), (26, 13), (9, 15)], [(31, 21), (8, 30), (30, 33), (37, 26), (23, 8), (30, 14)], [(28, 28), (23, 13), (22, 34), (28, 16), (9, 26), (35, 11)], [(7, 21), (18, 14), (35, 12), (34, 10), (12, 30), (34, 31)]]


def zap_px(f, x, y):
    """ZAP's pixel on frame f: a bolt's segment within 0.75 px white, 1.6 blue; a spark white, its cross blue; the hot
    point white on even frames (the flicker)"""
    best = 99.0
    for b in ZAP_V[f]:
        for (x0, y0), (x1, y1) in zip(b, b[1:]):
            dx, dy = x1 - x0, y1 - y0
            t = ((x - x0) * dx + (y - y0) * dy) / float(dx * dx + dy * dy)
            t = 0.0 if t < 0.0 else 1.0 if t > 1.0 else t
            ex, ey = x - (x0 + t * dx), y - (y0 + t * dy)
            best = min(best, ex * ex + ey * ey)
    if best < 0.5625: return "W"
    for sx, sy in ZAP_D[f]:
        if x == sx and y == sy: return "W"
        if abs(x - sx) + abs(y - sy) == 1: return "B"
    if f % 2 == 0 and (x - 22) ** 2 + (y - 22) ** 2 < 6.25: return "W"
    if best < 2.56: return "B"
    return None


def load(spec, ms):
    name, src = spec.split("=", 1)
    if "@" in src:
        src, ms = src.rsplit("@", 1)
        ms = int(ms)
    files = sorted(glob.glob(os.path.join(src, "*.png")) if os.path.isdir(src) else glob.glob(src))
    if not files:
        sys.exit(f"convert_fx: {name}: no PNGs at {src}")
    return name.upper(), [Image.open(p).convert("RGBA") for p in files], ms


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("kinds", nargs="*")
    ap.add_argument("--ms", type=int, default=60)
    ap.add_argument("--coded", action="store_true")
    ap.add_argument("--procedural", action="store_true", help="the boxes and canvases only: app/ui/fx_draw.h draws them")
    ap.add_argument("--out", default=str(ROOT / "app/ui/fx_art.h"))
    a = ap.parse_args()
    kinds = (coded() if a.coded else []) + [load(k, a.ms) for k in a.kinds]
    if not kinds:
        sys.exit("convert_fx: no kinds (NAME=DIR, or --coded)")
    pal = palette()
    blob, frames, ktab, names, canv = bytearray(), [], [], [], []
    for name, ims, ms in kinds:
        assert re.fullmatch(r"[A-Z0-9_]+", name), name
        boxes = [im.getbbox() or (0, 0, 1, 1) for im in ims]
        cx, cy = (boxes[0][0] + boxes[0][2]) // 2, (boxes[0][1] + boxes[0][3]) // 2
        ktab.append((len(frames), len(ims), max(1, min(255, ms))))
        canv.append((cx, cy, ims[0].width, ims[0].height))
        names.append(name)
        for im, (x0, y0, x1, y1) in zip(ims, boxes):
            w, h = x1 - x0, y1 - y0
            assert w <= 255 and h <= 255, f"{name}: a frame over 255 px"
            px = [index_of(im.getpixel((x, y)), pal) for y in range(y0, y1) for x in range(x0, x1)]
            # x, y: the frame's top left from the anchor, + 128 (sc_art_frame's are unsigned)
            frames.append((x0 - cx + 128, y0 - cy + 128, w, h, len(blob)))
            if not a.procedural: blob += rle(px, w, h)
    out = ["// SPDX-License-Identifier: MPL-2.0",
           "// Generated by tools/convert_fx.py: DUB CLASH's effect objects (records, blasts, sparks), apart from the",
           "// characters' clips; in the stage's palette, run-length coded as its sprites. Do not edit: re-run it.",
           "#pragma once",
           f"#define SC_FX_KINDS {len(ktab)}u",
           f"#define SC_FX_FRAMES {len(frames)}u",
           "enum { " + ", ".join(f"SC_FX_{n}" for n in names) + " };",
           "typedef struct { uint8_t first, n, ms; } sc_fx_kind;   // its frames first.. (n, looped), ms each",
           "static const sc_fx_kind SC_FX_KIND[SC_FX_KINDS] = { " + ", ".join("{%d,%d,%d}" % k for k in ktab) + " };",
           "// each frame's box: x, y its top left from the kind's anchor + 128, its size, its first byte in SC_FX_SPR",
           "static const sc_art_frame SC_FX_FRAME[SC_FX_FRAMES] = { " + ", ".join("{%d,%d,%d,%d,%d}" % f for f in frames) + " };",
           ]
    if a.procedural:
        out[2] = "// characters' clips; drawn in code at run time (app/ui/fx_draw.h, its shapes these): only their boxes here."
        out += ["// each kind's canvas (as convert_fx.py draws it): its anchor in it, its size",
                "typedef struct { uint8_t ax, ay, w, h; } sc_fx_canvas;",
                "static const sc_fx_canvas SC_FX_CANVAS[SC_FX_KINDS] = { " + ", ".join("{%d,%d,%d,%d}" % c for c in canv) + " };",
                "#define SC_FX_ROW %du   // the widest frame box (fx_draw's row buffer)" % max(f[2] for f in frames), ""]
    else:
        out += [f"static const uint8_t SC_FX_SPR[{len(blob)}] = {{ " + ", ".join(str(b) for b in blob) + " };", ""]
    Path(a.out).write_text("\n".join(out))
    print(f"convert_fx: {len(ktab)} kinds, {len(frames)} frames, {len(blob)} B -> {a.out}")


if __name__ == "__main__":
    main()
