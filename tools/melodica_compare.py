#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""The melodica (app/engine/synth.c) against reference recordings of a melodica: the same takes played in the host
build and measured side by side, as tools of this kind do for an organ (levels against a reference take in each set,
the harmonics' shape, the attack and release, breath, the reed's noise), with A/B files to tune by ear.

The references are a folder of WAVs (key_42.wav .. key_96.wav, vel20_C4.wav, mw64_C4.wav, swell_60.wav, ...), each a
take as below, with a little silence before its first note, recorded at one fixed gain. They are never part of the
firmware or this repository: pass their folder. Takes it does not find are skipped.

Ours are played over MIDI on the synth's channel (OMNI as made): notes, the mod wheel (CC 1) and the trimmers
(CC 44 picks one, CC 45 sets it: synth.h SC_MELO_T_*, 64 as made); FREQ, Q, BREATH and LEVEL are set on GLO SYNTH's knobs. The takes recorded
with the breath on the mod wheel ("mw", velocity ignored there) are played at BREATH 10 and velocity 1; the "open"
takes with FILTER FREQ and BREATH at full and Q at its least.

After ./build.sh --host:
    python3 tools/melodica_compare.py REFS                           # every stage
    python3 tools/melodica_compare.py REFS --only keys --only attack
    python3 tools/melodica_compare.py REFS --trim BODY_G=72 --trim NOISE=56 --ab OUT   # try trimmers, A/B files
    python3 tools/melodica_compare.py REFS --open OPEN_REFS --only open                # the filter-open takes
"""
import argparse
import math
import pathlib
import subprocess
import sys
import tempfile
import wave

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parent.parent
HOST = ROOT / "app" / "build" / "host" / "dubclash_host"
TRIM = ["BODY_F", "BODY_G", "BODY_Q", "NASAL_F", "NASAL_G", "LOW_F", "TOP_F", "RISE", "BLOOM", "SETTLE", "REL",
        "NOISE", "SCATTER", "BRIGHT", "VEL", "GAIN", "KEY", "BRT_F", "DUTY", "LIVE", "GAP", "SMEAR"]   # synth.h's SC_MELO_T_*: CC 44 picks, CC 45 sets
KNOB = {"FREQ": ("K1", 49), "Q": ("K2", 10), "BREATH": ("K3", 6), "LEVEL": ("K4", 10)}   # GLO SYNTH, as made
SR = 44100


def takes():
    """{name: (mode, [(ms, kind, a, b)], length ms)}: mode "vel" (velocity the breath), "mw" (the mod wheel's, its
    CC 1 set first: ("cc1", v)), "open" (the filter open, breath full); kind "on" / "off" (note, velocity), "cc" (cc, v)"""
    t = {}

    def hold(notes, ms, vel=100):
        return [(0, "on", n, vel) for n in notes] + [(ms, "off", n, 0) for n in notes]
    for n in range(42, 97):
        t["key_%d" % n] = ("vel", hold([n], 1000), 1350)
    for n, nm in ((48, "48"), (84, "84")):
        for v in (20, 64, 100, 127):
            t["vel%d_%s" % (v, nm)] = ("vel", hold([n], 1200, v), 1600)
    t["long_C4"] = ("vel", hold([60], 6000), 6600)
    for v in (20, 45, 70, 100, 127):
        t["vel%d_C4" % v] = ("vel", hold([60], 1500, v), 2000)
    t["stac_C4"] = ("vel", sum(([(i * 370, "on", 60, 100), (i * 370 + 120, "off", 60, 0)] for i in range(6)), []), 2600)
    t["legato_C4E4G4"] = ("vel", [(0, "on", 60, 100), (800, "on", 64, 100), (850, "off", 60, 0), (1600, "on", 67, 100),
                                  (1650, "off", 64, 0), (2400, "off", 67, 0)], 3200)
    t["chord_C4E4G4"] = ("vel", hold([60, 64, 67], 2500), 3500)
    t["release_C4"] = ("vel", hold([60], 800), 3000)
    for w in (16, 40, 64, 90, 127):
        t["mw%d_C4" % w] = (("mw", w), hold([60], 1500, 1), 1600)
    ramp = list(range(0, 128, 3)) + list(range(127, -1, -3))
    for n in (48, 60, 84):
        t["swell_%d" % n] = (("mw", 0), hold([n], 4600, 1) + [(200 + i * 50, "cc", 1, v) for i, v in enumerate(ramp)], 5000)
    t["wobble8hz_C4"] = (("mw", 110), hold([60], 2500, 1) + [(300 + i * 62.5, "cc", 1, 110 if i % 2 else 40) for i in range(32)], 2800)
    for n in range(42, 97):
        t["open_%d" % n] = ("open", hold([n], 1000), 1350)
    return t


def render(names, out, trims, knobs):
    """The takes in the host, as out/<name>.wav: {name: path}"""
    T = takes()
    lines = ["wait 600", "jack in", "tap GLO", "wait 30"]   # (the headphones: the speaker's EQ out of it; GLO SYNTH's knobs)
    for k, v in trims.items():
        lines += ["midi B0 2C %02X" % TRIM.index(k), "midi B0 2D %02X" % v]
    cur = {k: d for k, (_, d) in KNOB.items()}

    def knob(want):
        for k, v in want.items():
            if v != cur[k]:
                lines.extend(["turn %s %d" % (KNOB[k][0], v - cur[k]), "wait 20",
                              "expect sc_mel%s %d" % (KNOB[k][0][1], v)])   # (the synth has it: else the run fails)
                cur[k] = v
    for n in names:
        mode, ev, ms = T[n]
        want = dict(knobs)
        if mode == "open":
            want.update(FREQ=53, Q=3, BREATH=10)
        elif mode != "vel":
            want.update(BREATH=10)
        knob(want)
        cc1 = 127 if mode == "open" else mode[1] if mode != "vel" else 0
        lines += ["midi B0 01 %02X" % cc1, "wait 300", "wav %s.wav" % n, "wait 100"]
        now = 0
        for at, kind, a, b in sorted(ev, key=lambda e: e[0]):
            at = int(round(at))
            if at > now:
                lines.append("wait %d" % (at - now))
                now = at
            if kind == "cc":
                lines.append("midi B0 %02X %02X" % (a, b))
            else:
                lines.append("midi %s %02X %02X" % ("90" if kind == "on" else "80", a, b))
        lines += ["wait %d" % (ms - now + 100), "wavstop", "midi B0 7B 00", "midi B0 01 00", "wait 200"]
    script = out / "melodica.txt"
    script.write_text("\n".join(lines) + "\n")
    r = subprocess.run([str(HOST), str(script), str(out)], capture_output=True, text=True)
    if r.returncode:
        sys.exit("the host run failed:\n" + (r.stdout + r.stderr)[-2000:])
    return {n: out / ("%s.wav" % n) for n in names}


def read(path):
    """(samples, mono, -1..1), 16- or 24-bit"""
    with wave.open(str(path)) as w:
        sw, ch, sr, b = w.getsampwidth(), w.getnchannels(), w.getframerate(), w.readframes(w.getnframes())
    if sr != SR:
        sys.exit("%s: %d Hz (44.1 kHz wanted)" % (path, sr))
    if sw == 2:
        x = np.frombuffer(b, np.int16) / 32768.0
    else:
        a = np.frombuffer(b, np.uint8).reshape(-1, 3).astype(np.int32)
        v = a[:, 0] | a[:, 1] << 8 | a[:, 2] << 16
        x = np.where(v >= 1 << 23, v - (1 << 24), v) / float(1 << 23)
    return x.reshape(-1, ch).mean(1)


def onset(m):
    e = np.abs(m)
    floor = np.median(e[: SR // 20]) if len(e) > SR // 20 else 0.0
    return int(np.argmax(e > max(10 * floor, 0.02 * e.max(), 1e-4)))


def take(path):
    m = read(path)
    return m[max(onset(m) - SR // 500, 0):]   # (2 ms before: the attack whole)


def db(v):
    return 20 * math.log10(max(v, 1e-9))


def rms(x):
    return float(np.sqrt(np.mean(x * x))) if len(x) else 0.0


def seg(m, a, b):
    return m[int(a * SR): int(b * SR)]


def note_hz(n):
    return 440.0 * 2 ** ((n - 69) / 12)


def harmonics(x, hz, k_max=24):
    """(f0 found, cents off hz, [dB of harmonic k = 1.. under 16 kHz, each against the harmonics' total])"""
    w = np.hanning(len(x))
    X = np.abs(np.fft.rfft(x * w))
    f = np.fft.rfftfreq(len(x), 1 / SR)

    def peak(c, rel):
        rel = max(rel, 1.5 * SR / len(x) / c)   # (at least a bin and a half each side: low notes)
        s = (f > c * (1 - rel)) & (f < c * (1 + rel))
        if not s.any():
            return c, 0.0
        i = np.flatnonzero(s)[np.argmax(X[s])]
        if 0 < i < len(X) - 1:   # (parabolic: the peak between bins)
            a, b, g = np.log(X[i - 1] + 1e-12), np.log(X[i] + 1e-12), np.log(X[i + 1] + 1e-12)
            d = 0.5 * (a - g) / (a - 2 * b + g) if a - 2 * b + g else 0.0
            return (i + d) * SR / len(x), float(X[i])
        return f[i], float(X[i])
    f0, _ = peak(hz, 0.03)
    amp = [peak(k * f0, 0.012)[1] for k in range(1, k_max + 1) if k * f0 < 16000]
    tot = math.sqrt(sum(a * a for a in amp)) or 1e-12
    return f0, 1200 * math.log2(f0 / hz), [db(a / tot) for a in amp]


def shape_err(rh, oh, floor=-45.0):
    d = [abs(r - o) for r, o in zip(rh, oh) if r > floor]
    return sum(d) / len(d) if d else 0.0


def centroid(x):
    X = np.abs(np.fft.rfft(x * np.hanning(len(x)))) ** 2
    f = np.fft.rfftfreq(len(x), 1 / SR)
    return float((X * f).sum() / max(X.sum(), 1e-12))


def env_db(m, ms=2.0, win=12.0):
    """the level in dB every ms, each a win-ms RMS centred there (longer than a low note's period: no ripple)"""
    n, w = int(SR * ms / 1000), int(SR * win / 1000)
    p = np.concatenate([np.zeros(w // 2), m * m, np.zeros(w // 2)])
    c = np.concatenate([[0.0], np.cumsum(p)])
    k = len(m) // n
    return np.array([db(math.sqrt(max(c[i * n + w] - c[i * n], 0.0) / w)) for i in range(k)]), ms / 1000


def zone(n):
    for lo, hi in ((42, 55), (56, 58), (59, 61), (62, 64), (65, 67), (68, 70), (71, 73), (74, 76), (77, 79), (80, 82), (83, 96)):
        if lo <= n <= hi:
            return "%d-%d" % (lo, hi)
    return "?"


# ---- the stages: each prints its table and returns its score (lower is closer), or None without its takes
def stage_keys(ref, ours, pre="key"):
    keys = [n for n in range(42, 97) if "%s_%d" % (pre, n) in ref]
    base = "%s_60" % pre
    if not keys or base not in ref:
        return None
    rb, ob = rms(seg(ref[base], 0.6, 0.95)), rms(seg(ours[base], 0.6, 0.95))
    print("%-6s %7s %7s %6s  %6s %6s  %s" % ("key", "ref dB", "ours", "diff", "cents", "ours", "shape err dB (harmonics)"))
    tot_l, tot_s, zones = [], [], {}
    for n in keys:
        nm = "%s_%d" % (pre, n)
        r, o = seg(ref[nm], 0.6, 0.95), seg(ours[nm], 0.6, 0.95)
        lr, lo = db(rms(r) / rb), db(rms(o) / ob)
        _, cr, hr = harmonics(r, note_hz(n))
        _, co, ho = harmonics(o, note_hz(n))
        se = shape_err(hr, ho)
        tot_l.append(abs(lo - lr)); tot_s.append(se)
        zones.setdefault(zone(n), []).append((lo - lr, se))
        print("%-6d %+7.1f %+7.1f %+6.1f  %+6.0f %+6.0f  %4.1f  %s" % (n, lr, lo, lo - lr, cr, co, se,
              " ".join("%+.0f" % (o_ - r_) for r_, o_ in zip(hr[:10], ho[:10]))))
    print("by zone:", "  ".join("%s %+.1f/%.1f" % (z, np.mean([a for a, _ in v]), np.mean([b for _, b in v])) for z, v in zones.items()))
    print("mean |level diff| %.2f dB, mean shape err %.2f dB" % (np.mean(tot_l), np.mean(tot_s)))
    return float(np.mean(tot_l) + np.mean(tot_s))


def stage_open(ref, ours):
    return stage_keys(ref, ours, "open")


def stage_vel(ref, ours):
    rows = [(nm, b) for b, ks in (("vel100_C4", ("vel20_C4", "vel45_C4", "vel70_C4", "vel100_C4", "vel127_C4")),
                                  ("vel100_48", ("vel20_48", "vel64_48", "vel100_48", "vel127_48")),
                                  ("vel100_84", ("vel20_84", "vel64_84", "vel100_84", "vel127_84"))) for nm in ks
            if nm in ref and b in ref]
    if not rows:
        return None
    print("%-11s %8s %8s %6s  %8s %8s" % ("take", "ref dB", "ours", "diff", "ref cntr", "ours"))
    err = []
    for nm, b in rows:
        a0, a1 = (0.7, 1.15) if "C4" not in nm else (0.8, 1.4)
        lr = db(rms(seg(ref[nm], a0, a1)) / rms(seg(ref[b], a0, a1)))
        lo = db(rms(seg(ours[nm], a0, a1)) / rms(seg(ours[b], a0, a1)))
        cr, co = centroid(seg(ref[nm], a0, a1)), centroid(seg(ours[nm], a0, a1))
        err.append(abs(lo - lr) + abs(math.log2(co / cr)) * 6)
        print("%-11s %+8.1f %+8.1f %+6.1f  %8.0f %8.0f" % (nm, lr, lo, lo - lr, cr, co))
    return float(np.mean(err))


def stage_breath(ref, ours):
    rows = [nm for nm in ("mw16_C4", "mw40_C4", "mw64_C4", "mw90_C4", "mw127_C4", "mw127_vel40_C4", "mw127_vel127_C4")
            if nm in ref]
    if "mw127_C4" not in ref:
        return None
    rb, ob = rms(seg(ref["mw127_C4"], 0.8, 1.4)), rms(seg(ours["mw127_C4"], 0.8, 1.4))
    print("%-15s %8s %8s %6s  %8s %8s" % ("take", "ref dB", "ours", "diff", "ref cntr", "ours"))
    err = []
    for nm in rows:
        r, o = seg(ref[nm], 0.8, 1.4), seg(ours[nm], 0.8, 1.4)
        lr, lo = db(rms(r) / rb), db(rms(o) / ob)
        cr, co = centroid(r), centroid(o)
        err.append(abs(lo - lr) + abs(math.log2(co / cr)) * 6)
        print("%-15s %+8.1f %+8.1f %+6.1f  %8.0f %8.0f" % (nm, lr, lo, lo - lr, cr, co))
    for nm in ("swell_48", "swell_60", "swell_84", "wobble8hz_C4"):
        if nm not in ref:
            continue
        er, _ = env_db(ref[nm], 50.0)
        eo, _ = env_db(ours[nm], 50.0)
        k = min(len(er), len(eo), 92)
        er, eo = er[4:k] - er[4:k].max(), eo[4:k] - eo[4:k].max()
        live = er > -40
        d = float(np.sqrt(np.mean((eo[live] - er[live]) ** 2))) if live.any() else 0.0
        err.append(d)
        q = np.linspace(0, k - 5, 7).astype(int)
        print("%-15s level curve rms diff %.1f dB; ref %s / ours %s" % (nm, d, " ".join("%.0f" % er[i] for i in q),
              " ".join("%.0f" % eo[i] for i in q)))
    return float(np.mean(err))


def attack(m, off_s=None):
    e, h = env_db(m, 2.0)
    st = float(np.mean(e[int(0.6 / h): int(0.95 / h)])) if len(e) > int(0.95 / h) else float(e.max())
    rise = next((i * h for i, v in enumerate(e) if v > st - 3), 0.0)
    w = e[: int(0.3 / h)]
    pk = int(np.argmax(w))
    settle = next((i * h for i in range(pk, len(e)) if e[i] < st + 1), 0.0)
    rel = None
    if off_s:
        i0 = int(off_s / h)
        rel = next(((i - i0) * h for i in range(i0, len(e)) if e[i] < st - 40), None)
    return rise, float(w[pk] - st), pk * h, settle, rel


def stage_attack(ref, ours):
    rows = [nm for nm in ("key_48", "key_60", "key_72", "key_84", "vel20_C4", "vel127_C4", "stac_C4") if nm in ref]
    if not rows:
        return None
    print("%-10s  %15s  %17s  %15s  %15s" % ("take", "rise ms ref/ours", "bloom dB ref/ours", "peak ms ref/ours", "settle ms"))
    err = []
    for nm in rows:
        r, o = attack(ref[nm]), attack(ours[nm])
        err.append(abs(o[0] - r[0]) * 100 + abs(o[1] - r[1]) + abs(o[3] - r[3]) * 4)
        print("%-10s  %7.0f %7.0f  %8.1f %8.1f  %7.0f %7.0f  %7.0f %7.0f" % (nm, r[0] * 1e3, o[0] * 1e3, r[1], o[1],
              r[2] * 1e3, o[2] * 1e3, r[3] * 1e3, o[3] * 1e3))
    if "release_C4" in ref:
        r, o = attack(ref["release_C4"], 0.8), attack(ours["release_C4"], 0.8)
        print("release_C4: to -40 dB in %s / %s ms" % tuple("%.0f" % (v[4] * 1e3) if v[4] is not None else "-" for v in (r, o)))
        if r[4] is not None and o[4] is not None:
            err.append(abs(o[4] - r[4]) * 100)
    return float(np.mean(err))


def stage_noise(ref, ours):
    if "long_C4" not in ref:
        return None
    out = []
    for m in (ref["long_C4"], ours["long_C4"]):
        x = seg(m, 1.0, 5.0)
        f0, _, _ = harmonics(x, note_hz(60))
        X = np.abs(np.fft.rfft(x * np.hanning(len(x)))) ** 2
        f = np.fft.rfftfreq(len(x), 1 / SR)
        band = (f > 200) & (f < 10000)
        k = np.round(f / f0)
        near = np.abs(f - k * f0) < 0.03 * f0
        out.append(10 * math.log10(max(X[band & ~near].sum(), 1e-20) / max(X[band].sum(), 1e-20)))
        e, h = env_db(x, 50.0)
        out.append(float(e.max() - e.min()))
    print("noise between the harmonics (200 Hz-10 kHz): ref %.1f dB, ours %.1f dB; level swing over 4 s: ref %.1f, ours %.1f dB"
          % (out[0], out[2], out[1], out[3]))
    return abs(out[2] - out[0]) / 3


def stage_chord(ref, ours):
    rows = [nm for nm in ("chord_C4E4G4", "legato_C4E4G4") if nm in ref]
    if not rows or "key_60" not in ref:
        return None
    rb, ob = rms(seg(ref["key_60"], 0.6, 0.95)), rms(seg(ours["key_60"], 0.6, 0.95))
    err = []
    for nm in rows:
        r, o = seg(ref[nm], 0.6, 2.0), seg(ours[nm], 0.6, 2.0)
        lr, lo = db(rms(r) / rb), db(rms(o) / ob)
        err.append(abs(lo - lr))
        print("%-14s against key_60: ref %+.1f dB, ours %+.1f dB" % (nm, lr, lo))
    return float(np.mean(err))


STAGES = {"keys": stage_keys, "vel": stage_vel, "breath": stage_breath, "attack": stage_attack, "noise": stage_noise,
          "chord": stage_chord, "open": stage_open}


def write_ab(ref, ours, names, out):
    """out/ab_<name>.wav: the reference, a pause, ours, at one gain (key_60's levels matched): to listen"""
    out.mkdir(parents=True, exist_ok=True)
    g = 1.0
    if "key_60" in ref:
        g = rms(seg(ref["key_60"], 0.6, 0.95)) / max(rms(seg(ours["key_60"], 0.6, 0.95)), 1e-9)
    for n in names:
        x = np.concatenate([ref[n], np.zeros(SR // 3), ours[n] * g])
        x = np.clip(x / max(1.0, np.abs(x).max() / 0.98), -1, 1)
        with wave.open(str(out / ("ab_%s.wav" % n)), "wb") as w:
            w.setnchannels(1); w.setsampwidth(2); w.setframerate(SR)
            w.writeframes((x * 32767).astype(np.int16).tobytes())
    print("A/B: %d files in %s (reference first)" % (len(names), out))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("refs", help="the folder of reference WAVs")
    ap.add_argument("--open", help="a folder of the filter-open takes (open_42.wav ..), if apart")
    ap.add_argument("--only", choices=sorted(STAGES), action="append", help="these stages only")
    ap.add_argument("--trim", action="append", default=[], help="NAME=0..127 (%s; 64 as made)" % ", ".join(TRIM))
    ap.add_argument("--set", action="append", default=[], help="FREQ=0..53, Q=3..90, BREATH=0..10, LEVEL=0..20")
    ap.add_argument("--ab", help="write A/B files (the reference, then ours) into this folder")
    ap.add_argument("--keep", help="render into this folder (else a temporary one)")
    a = ap.parse_args()
    trims = {}
    for s in a.trim:
        k, v = s.split("=")
        if k.upper() not in TRIM:
            sys.exit("no trimmer %s" % k)
        trims[k.upper()] = max(0, min(127, int(v)))
    knobs = {}
    for s in a.set:
        k, v = s.split("=")
        if k.upper() not in KNOB:
            sys.exit("no knob %s" % k)
        knobs[k.upper()] = int(v)
    if not HOST.exists():
        sys.exit("no host build: ./build.sh --host first")
    dirs = [pathlib.Path(a.refs)] + ([pathlib.Path(a.open)] if a.open else [])
    ref_path = {}
    for n in takes():
        for d in dirs:
            if (d / ("%s.wav" % n)).exists():
                ref_path[n] = d / ("%s.wav" % n)
                break
    stages = a.only or [s for s in STAGES if s != "open" or a.open]
    if not ref_path:
        sys.exit("no reference takes in %s" % ", ".join(map(str, dirs)))
    out = pathlib.Path(a.keep or tempfile.mkdtemp())
    out.mkdir(parents=True, exist_ok=True)
    names = sorted(ref_path)
    paths = render(names, out, trims, knobs)
    ref = {n: take(p) for n, p in ref_path.items()}
    ours = {n: take(p) for n, p in paths.items()}
    scores = {}
    for s in stages:
        print("\n== %s" % s)
        v = STAGES[s](ref, ours)
        if v is not None:
            scores[s] = v
    print("\nscores (lower is closer): " + "  ".join("%s %.2f" % kv for kv in scores.items()))
    if a.ab:
        pick = [n for n in ("key_48", "key_60", "key_72", "key_84", "vel20_C4", "vel127_C4", "stac_C4", "legato_C4E4G4",
                            "chord_C4E4G4", "swell_60", "release_C4") if n in ref]
        write_ab(ref, ours, pick, pathlib.Path(a.ab))


if __name__ == "__main__":
    main()
