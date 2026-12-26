#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""DUB CLASH effect objects (fireballs, bursts, sparks: app/ui/fx_art.h), apart from the characters' clips: small
looping frames in the stage's 16-colour palette (app/ui/clash_art.h SC_ART_PAL), run-length coded as the stage's
sprites (art.h sc_art_rle_vf: per row a 2-byte offset, then runs of (length - 1) << 4 | colour, colour 0 clear).
The app moves, flips and times them (app.c fx_fire); the art is only the frames.

  tools/convert_fx.py [--ms 60] NAME=DIR_OR_GLOB [NAME=...]   each a kind: its PNGs in name order, alpha < 128 clear
  tools/convert_fx.py --placeholder                           a coded FIREBALL stand-in (until PixelLab's arrives)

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


def placeholder():
    """FIREBALL: a white-hot core, yellow and orange round it, a red flickering tail to the left (4 frames)"""
    frames = []
    pal = palette()
    want = [(255, 242, 238), (255, 238, 32), (255, 161, 0), (255, 0, 74)]   # SC_ART_PAL 14, 10, 9, 15
    for f in range(4):
        im = Image.new("RGBA", (22, 14), (0, 0, 0, 0))
        for y in range(14):
            for x in range(22):
                dx, dy = (x - 15) / 6.0, (y - 6.5) / 5.0
                d = math.hypot(dx * (0.55 if x < 15 else 1.0), dy)
                d += 0.18 * math.sin(f * 1.7 + y * 1.3 + x * 0.6) * (1.0 if x < 15 else 0.3)
                if d < 1.0:
                    im.putpixel((x, y), want[min(3, int(d * 4))] + (255,))
        frames.append(im)
    return [("FIREBALL", frames, 50)]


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
    ap.add_argument("--placeholder", action="store_true")
    ap.add_argument("--out", default=str(ROOT / "app/ui/fx_art.h"))
    a = ap.parse_args()
    kinds = (placeholder() if a.placeholder else []) + [load(k, a.ms) for k in a.kinds]
    if not kinds:
        sys.exit("convert_fx: no kinds (NAME=DIR, or --placeholder)")
    pal = palette()
    blob, frames, ktab, names = bytearray(), [], [], []
    for name, ims, ms in kinds:
        assert re.fullmatch(r"[A-Z0-9_]+", name), name
        boxes = [im.getbbox() or (0, 0, 1, 1) for im in ims]
        cx, cy = (boxes[0][0] + boxes[0][2]) // 2, (boxes[0][1] + boxes[0][3]) // 2
        ktab.append((len(frames), len(ims), max(1, min(255, ms))))
        names.append(name)
        for im, (x0, y0, x1, y1) in zip(ims, boxes):
            w, h = x1 - x0, y1 - y0
            assert w <= 255 and h <= 255, f"{name}: a frame over 255 px"
            px = [index_of(im.getpixel((x, y)), pal) for y in range(y0, y1) for x in range(x0, x1)]
            # x, y: the frame's top left from the anchor, + 128 (sc_art_frame's are unsigned)
            frames.append((x0 - cx + 128, y0 - cy + 128, w, h, len(blob)))
            blob += rle(px, w, h)
    out = ["// SPDX-License-Identifier: MPL-2.0",
           "// Generated by tools/convert_fx.py: DUB CLASH's effect objects (fireballs, bursts, sparks), apart from the",
           "// characters' clips; in the stage's palette, run-length coded as its sprites. Do not edit: re-run it.",
           "#pragma once",
           f"#define SC_FX_KINDS {len(ktab)}u",
           f"#define SC_FX_FRAMES {len(frames)}u",
           "enum { " + ", ".join(f"SC_FX_{n}" for n in names) + " };",
           "typedef struct { uint8_t first, n, ms; } sc_fx_kind;   // its frames first.. (n, looped), ms each",
           "static const sc_fx_kind SC_FX_KIND[SC_FX_KINDS] = { " + ", ".join("{%d,%d,%d}" % k for k in ktab) + " };",
           "// each frame's box: x, y its top left from the kind's anchor + 128, its size, its first byte in SC_FX_SPR",
           "static const sc_art_frame SC_FX_FRAME[SC_FX_FRAMES] = { " + ", ".join("{%d,%d,%d,%d,%d}" % f for f in frames) + " };",
           f"static const uint8_t SC_FX_SPR[{len(blob)}] = {{ " + ", ".join(str(b) for b in blob) + " };",
           ""]
    Path(a.out).write_text("\n".join(out))
    print(f"convert_fx: {len(ktab)} kinds, {len(frames)} frames, {len(blob)} B -> {a.out}")


if __name__ == "__main__":
    main()
