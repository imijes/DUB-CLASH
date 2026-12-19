#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Bake riddim/MC samples into SOUNDCLASH's flash bank (stub: contract locked, baking not implemented).

CLI (locked):
  bake_riddims.py SRC [--out DIR] [--max-bytes N] [--check]
    SRC          folder of mono or stereo WAV files, normally under .staging/ (ignored, never committed)
    --out        where riddims.bin and riddims.h go (default app/engine)
    --max-bytes  bank cap; default and upper bound SC_MC_BANK_BYTES from app/engine/budgets.h
    --check      validate the contract (cap readable, flags sane) and exit 0 without baking

Output schema, version 1 (SCHEMA_VERSION), little-endian:
  riddims.bin  header: magic "SCRB", u16 schema, u16 count, u32 total_bytes
               then count entries: u32 offset, u32 frames, u16 rate_hz, u16 flags (bit0 loop)
               then int16 mono sample data, 4-byte aligned; total_bytes <= --max-bytes
  riddims.h    SC_RIDDIM_SCHEMA, SC_RIDDIM_COUNT and one SC_RIDDIM_<NAME> index per sample

Exit codes: 0 ok (--check), 1 over the cap or bad input, 2 not implemented.
Use only material you have the rights to; record credits in CREDITS.md.
"""
import argparse
import pathlib
import re
import sys

SCHEMA_VERSION = 1
MAGIC = b"SCRB"
ROOT = pathlib.Path(__file__).resolve().parent.parent


def bank_cap() -> int:
    """SC_MC_BANK_BYTES from budgets.h (SC_KIB(n) or a plain integer), so the cap lives in one place."""
    text = (ROOT / "app/engine/budgets.h").read_text()
    m = re.search(r"#define\s+SC_MC_BANK_BYTES\s+(?:SC_KIB\((\d+)\)|(\d+)u?)", text)
    if not m:
        raise SystemExit("bake_riddims: SC_MC_BANK_BYTES not found in app/engine/budgets.h")
    return int(m.group(1)) * 1024 if m.group(1) else int(m.group(2))


def main() -> int:
    cap = bank_cap()
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("src", nargs="?", help="folder of WAV files (e.g. .staging/riddims)")
    ap.add_argument("--out", default="app/engine", help="where riddims.bin/riddims.h go")
    ap.add_argument("--max-bytes", type=int, default=cap, help=f"bank cap (<= {cap})")
    ap.add_argument("--check", action="store_true", help="validate the contract and exit")
    a = ap.parse_args()
    if not 0 < a.max_bytes <= cap:
        print(f"bake_riddims: --max-bytes must be 1..{cap}", file=sys.stderr)
        return 1
    if a.check:
        print(f"ok   bake_riddims contract: schema {SCHEMA_VERSION}, cap {a.max_bytes} B")
        return 0
    if not a.src:
        ap.error("SRC is required unless --check")
    print("bake_riddims: not implemented yet", file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main())
