#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Bake riddim/MC samples into SOUNDCLASH's flash bank (v1: deterministic, capped).

CLI:
  bake_riddims.py SRC [--out DIR] [--max-bytes N] [--check]
    SRC          folder of 8- or 16-bit PCM WAV files, normally under .staging/ (ignored, never committed);
                 optional SRC/manifest.json: {"samples": [{"file": "a.wav", "name": "A", "loop": false, "bits": 8}, ...]}
                 sets order, names, loop flags and storage ("bits": 8 stores signed 8-bit frames, half the flash;
                 default 16); without it every *.wav is baked in name order, no loop, 16-bit
    --out        where riddims.bin, riddims.h and riddims.inc go (default app/engine; app.c embeds riddims.inc)
    --max-bytes  bank cap; default and upper bound SC_MC_BANK_BYTES from app/engine/budgets.h
    --check      validate (the contract; with SRC, also the bake and its size) and write nothing
    --seam-max   loop hygiene: warn when a loop's end-to-start step |s[0] - s[-1]| exceeds N LSB (default 1024)
    --seam-fade  N > 0: blend each loop's last N samples toward its first (integer, deterministic); off by default,
                 never touches non-loop samples
    --strict-seams  a seam still over --seam-max (after any fade) is an error, exit 1
    --normalize  scale each sample so its peak sits at about -1 dBFS (integer, deterministic) before any seam fade;
                 off by default. Engine headroom (SC_RIDDIM_PRE_Q15) is unchanged either way

Output schema, version 1 (SCHEMA_VERSION), little-endian:
  riddims.bin  header: magic "SCRB", u16 schema, u16 count, u32 total_bytes (the whole file)
               then count entries: u32 offset (from file start), u32 frames, u16 rate_hz, u16 flags (bit0 loop,
               bit1 PCM8) then mono sample data, int16 (or int8 with PCM8), each sample 4-byte aligned (zero pad);
               total_bytes <= --max-bytes
  riddims.h    SC_RIDDIM_SCHEMA, SC_RIDDIM_COUNT, SC_RIDDIM_BYTES and one SC_RIDDIM_<NAME> index per sample
  riddims.inc  riddims.bin's bytes as a C initializer list (app.c: an aligned const array, in flash)
Stereo is downmixed to mono as floor((L + R) / 2). Same input, same bytes: no timestamps, sorted order.
Loop seams: the player wraps with no crossfade, so a big end-to-start step clicks every pass; trim the loop to
zero crossings (both ends near 0) or use --seam-fade. Level: a sample whose source peak is below -6 dBFS
(PEAK_WARN) gets a warning, since the engine's fixed pre-gain leaves it quiet in the mix; re-export it hotter or pass
--normalize. Warnings go to stderr and do not change the output.

Exit codes: 0 ok, 1 over the cap or bad input (nothing written).
Use only material you have the rights to; record credits in CREDITS.md.
"""
import argparse
import json
import math
import pathlib
import re
import struct
import sys
import wave

SCHEMA_VERSION = 1
SEAM_MAX = 1024        # LSB: about -30 dBFS, a step the ear hears as a tick
SEAM_FADE_MAX = 256
PEAK_WARN = 16423      # -6 dBFS: 32768 * 10^(-6/20); quieter sources warn
NORM_PEAK = 29205      # -1 dBFS: 32768 * 10^(-1/20), the --normalize target
MAGIC = b"SCRB"
HEADER = struct.Struct("<4sHHI")
ENTRY = struct.Struct("<IIHH")
FLAG_LOOP = 1
FLAG_PCM8 = 2
ROOT = pathlib.Path(__file__).resolve().parent.parent


class BakeError(Exception):
    pass


def bank_cap() -> int:
    """SC_MC_BANK_BYTES from budgets.h (SC_KIB(n) or a plain integer), so the cap lives in one place."""
    text = (ROOT / "app/engine/budgets.h").read_text()
    m = re.search(r"#define\s+SC_MC_BANK_BYTES\s+(?:SC_KIB\((\d+)\)|(\d+)u?)", text)
    if not m:
        raise SystemExit("bake_riddims: SC_MC_BANK_BYTES not found in app/engine/budgets.h")
    return int(m.group(1)) * 1024 if m.group(1) else int(m.group(2))


def c_name(s: str) -> str:
    n = re.sub(r"[^A-Z0-9]+", "_", s.upper()).strip("_")
    if not n or n[0].isdigit():
        raise BakeError(f"bad sample name {s!r}")
    return n


def entries(src: pathlib.Path):
    man = src / "manifest.json"
    if man.exists():
        try:
            items = json.loads(man.read_text())["samples"]
            out = [(src / i["file"], c_name(i.get("name", pathlib.Path(i["file"]).stem)), bool(i.get("loop")),
                    int(i.get("bits", 16))) for i in items]
            if any(b not in (8, 16) for *_, b in out):
                raise BakeError(f"{man}: bits must be 8 or 16")
            return out
        except (ValueError, KeyError, TypeError) as e:
            raise BakeError(f"{man}: {e}")
    return [(p, c_name(p.stem), False, 16) for p in sorted(src.glob("*.wav"))]


def read_mono(path: pathlib.Path):
    try:
        with wave.open(str(path), "rb") as w:
            ch, width, rate, frames = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
            raw = w.readframes(frames)
    except (OSError, wave.Error, EOFError) as e:
        raise BakeError(f"{path}: {e}")
    if width not in (1, 2) or ch not in (1, 2) or not 0 < rate <= 0xFFFF or frames == 0:
        raise BakeError(f"{path}: need 8- or 16-bit mono/stereo PCM, rate 1..65535, >0 frames")
    s = struct.unpack(f"<{frames * ch}h", raw) if width == 2 else [(b - 128) << 8 for b in raw]   # (8-bit WAV: unsigned)
    if ch == 2:
        s = [(s[i] + s[i + 1]) >> 1 for i in range(0, len(s), 2)]
    return rate, s


def seam_fade(s: list, n: int) -> list:
    """Blend the last n samples toward s[0]: x += (s0 - x) * (k + 1) // (n + 1). Convex, so it stays int16."""
    n = min(n, len(s) - 1)
    out = list(s)
    for k in range(n):
        i = len(s) - n + k
        out[i] = s[i] + (s[0] - s[i]) * (k + 1) // (n + 1)
    return out


def dbfs(peak: int) -> float:
    return 20 * math.log10(peak / 32768) if peak else float("-inf")


def normalize(s: list, peak: int) -> list:
    """Scale so |max| = NORM_PEAK, rounding half away from zero; integer only, so the bake stays deterministic."""
    out = []
    for x in s:
        q = (abs(x) * NORM_PEAK + peak // 2) // peak
        out.append(q if x >= 0 else -q)
    return out


def bake(src: pathlib.Path, cap: int, seam_max: int = SEAM_MAX, fade: int = 0, strict: bool = False,
         norm: bool = False):
    """Returns (bin bytes, header text, level + seam warnings) or raises BakeError."""
    items = entries(src)
    if not items or len(items) > 0xFFFF:
        raise BakeError(f"{src}: no samples (or too many)")
    names = [n for _, n, _, _ in items]
    if len(set(names)) != len(names):
        raise BakeError("duplicate sample names")
    off = HEADER.size + ENTRY.size * len(items)
    off = (off + 3) & ~3
    table, data = [], bytearray()
    warns, seams = [], []
    for path, name, loop, bits in items:
        rate, s = read_mono(path)
        peak = max(abs(min(s)), max(s))
        kind = "loop" if loop else "sample"
        if peak < PEAK_WARN:
            fix = "normalized to -1.0 dBFS" if norm and peak else "re-export hotter or pass --normalize"
            warns.append(f"{kind} {name}: source peak {dbfs(peak):.1f} dBFS ({peak} LSB) < -6 dBFS; {fix}")
        if norm and peak:
            s = normalize(s, peak)
        if loop:
            if fade:
                s = seam_fade(s, fade)
            d = abs(s[0] - s[-1])
            if d > seam_max:
                seams.append(f"loop {name}: seam step {d} LSB > {seam_max} (ends {s[-1]} -> {s[0]}); "
                             "trim to zero crossings or --seam-fade")
        flags = (FLAG_LOOP if loop else 0) | (FLAG_PCM8 if bits == 8 else 0)
        table.append(ENTRY.pack(off + len(data), len(s), rate, flags))
        if bits == 8:                                # round to the nearest 8-bit step (an 8-bit source: exact)
            data += struct.pack(f"<{len(s)}b", *(max(-128, min(127, (x + 128) >> 8)) for x in s))
        else:
            data += struct.pack(f"<{len(s)}h", *s)
        data += b"\0" * (-len(data) & 3)
    head = HEADER.pack(MAGIC, SCHEMA_VERSION, len(items), 0) + b"".join(table)
    head += b"\0" * (-len(head) & 3)
    total = len(head) + len(data)
    if total > cap:
        raise BakeError(f"bank is {total} B, over the {cap} B cap")
    if strict and seams:
        raise BakeError("; ".join(seams))
    warns += seams
    blob = HEADER.pack(MAGIC, SCHEMA_VERSION, len(items), total) + head[HEADER.size:] + bytes(data)
    h = ["// SPDX-License-Identifier: MPL-2.0", "// Generated by tools/bake_riddims.py; do not edit.",
         "#pragma once", f"#define SC_RIDDIM_SCHEMA {SCHEMA_VERSION}u", f"#define SC_RIDDIM_COUNT {len(items)}u",
         f"#define SC_RIDDIM_BYTES {total}u"]
    h += [f"#define SC_RIDDIM_{n} {i}u" for i, n in enumerate(names)]
    return blob, "\n".join(h) + "\n", warns


def inc(blob: bytes) -> str:
    rows = (", ".join(f"0x{b:02x}" for b in blob[i:i + 16]) for i in range(0, len(blob), 16))
    return "/* Generated by tools/bake_riddims.py from riddims.bin; do not edit. */\n" + ",\n".join(rows) + "\n"


def main() -> int:
    cap = bank_cap()
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("src", nargs="?", help="folder of WAV files (e.g. .staging/riddims)")
    ap.add_argument("--out", default="app/engine", help="where riddims.bin/riddims.h go")
    ap.add_argument("--max-bytes", type=int, default=cap, help=f"bank cap (<= {cap})")
    ap.add_argument("--check", action="store_true", help="validate and write nothing")
    ap.add_argument("--seam-max", type=int, default=SEAM_MAX, help="loop seam warning threshold, LSB")
    ap.add_argument("--seam-fade", type=int, default=0, help=f"blend loop tails toward their start (0..{SEAM_FADE_MAX})")
    ap.add_argument("--strict-seams", action="store_true", help="a loop seam over --seam-max fails the bake")
    ap.add_argument("--normalize", action="store_true", help="offline peak-normalize each sample to ~-1 dBFS first")
    a = ap.parse_args()
    if not 0 < a.max_bytes <= cap:
        print(f"bake_riddims: --max-bytes must be 1..{cap}", file=sys.stderr)
        return 1
    if not a.src:
        if a.check:
            print(f"ok   bake_riddims contract: schema {SCHEMA_VERSION}, cap {a.max_bytes} B")
            return 0
        ap.error("SRC is required unless --check")
    try:
        if not 0 <= a.seam_fade <= SEAM_FADE_MAX or not 0 <= a.seam_max <= 65535:
            raise BakeError(f"--seam-fade must be 0..{SEAM_FADE_MAX}, --seam-max 0..65535")
        blob, hdr, warns = bake(pathlib.Path(a.src), a.max_bytes, a.seam_max, a.seam_fade, a.strict_seams,
                                a.normalize)
    except BakeError as e:
        print(f"bake_riddims: {e}", file=sys.stderr)
        return 1
    for w in warns:
        print(f"bake_riddims: warning: {w}", file=sys.stderr)
    if not a.check:
        out = pathlib.Path(a.out)
        out.mkdir(parents=True, exist_ok=True)
        (out / "riddims.bin").write_bytes(blob)
        (out / "riddims.h").write_text(hdr)
        (out / "riddims.inc").write_text(inc(blob))
    print(f"ok   bake_riddims: {struct.unpack_from('<H', blob, 6)[0]} samples, {len(blob)} of {a.max_bytes} B")
    return 0


if __name__ == "__main__":
    sys.exit(main())
