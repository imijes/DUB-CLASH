#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Soundclash's package identity: FM-1_24 + the version, two digits each for major, minor and patch, as
base/tools/build.py writes it (dev builds: FM-1_2400; 0.1: FM-1_24000100; 1.2.3: FM-1_24010203), 8 digits as Bass Something 2's.

  tools/check_identity.py                     fm1.toml keeps the prefix, and the scheme holds (tests/run_tests.sh)
  tools/check_identity.py PKG.fwsc [X.Y[.Z]]  the package says the identity for that version, or the dev one
"""
import re
import sys
import tomllib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "base" / "tools"))
import fm1_install  # noqa: E402  (product_of: the identity in a package's first 20 blocks)

PREFIX = "FM-1_24"     # Soundclash's own (thefirmwarehub.com's catalog, Dec 2026): never change it after a release
VERSION_RE = r"(\d{1,2})\.(\d{1,2})(?:\.(\d{1,2}))?(-[A-Za-z0-9]+)?"   # base/tools/build.py --release


def expected(version=None):
    """the identity build.py gives a release of version, or a dev build (None)"""
    if version is None:
        return PREFIX + "00"
    m = re.fullmatch(VERSION_RE, version)
    if not m:
        sys.exit(f"check_identity: version {version!r}: X.Y[.Z][-suffix], up to two digits each")
    return PREFIX + "%02d%02d%02d" % (int(m[1]), int(m[2]), int(m[3] or 0))


def check_config():
    prefix = tomllib.loads((ROOT / "app" / "fm1.toml").read_text())["id_prefix"]
    if prefix != PREFIX:
        sys.exit(f"check_identity: app/fm1.toml id_prefix {prefix!r}, not Soundclash's {PREFIX!r}")
    for v, want in ((None, "FM-1_2400"), ("0.1", "FM-1_24000100"), ("1.2.3", "FM-1_24010203"),
                    ("0.9.6-beta", "FM-1_24000906"), ("99.99.99", "FM-1_24999999")):
        got = expected(v)
        if got != want or len(got) > 20:        # fm1pkg: 20 characters at most
            sys.exit(f"check_identity: {v or 'dev'} -> {got}, expected {want}")
    print(f"  ok   identity {PREFIX}: dev {expected()}, 0.1 -> {expected('0.1')}")


def check_package(pkg, version=None):
    got = fm1_install.product_of(Path(pkg).read_bytes())
    want = expected(version)
    if got != want:
        sys.exit(f"check_identity: {pkg} says {got}, expected {want}")
    print(f"  ok   {pkg}: identity {got}")


if __name__ == "__main__":
    check_config()
    if len(sys.argv) > 1:
        check_package(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
