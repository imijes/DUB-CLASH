#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""DUB CLASH's site to GitHub Pages: the built site (tools/make_site.py) as one commit on this repository's
gh-pages branch, pushed to origin, as Bass Something 2 publishes its site. The working tree and main are untouched.

  python3 tools/publish_pages.py VERSION [SITE_DIR]   (SITE_DIR: build/site)

Then https://imijes.github.io/DUB-CLASH/ (emu/, install/, dubplate/, companion/, manual/). It pushes: run it only
when a release's site is meant to go live (CLAUDE.md section 7)."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def git(*args, env=None):
    return subprocess.run(["git", "-C", str(ROOT), *args], check=True, capture_output=True, text=True,
                          env=env).stdout.strip()


def main(version, site=None):
    site = Path(site) if site else ROOT / "build" / "site"
    for need in ("index.html", "emu/index.html", "install/index.html"):
        if not (site / need).exists():
            sys.exit(f"{site}: no {need}; make the site first: python3 tools/make_site.py ... {version}")
    with tempfile.TemporaryDirectory() as tmp:        # an index of its own: the site's files, nothing of main's
        env = dict(os.environ, GIT_INDEX_FILE=str(Path(tmp) / "index"))
        git("--work-tree", str(site), "add", "-A", ".", env=env)
        tree = git("write-tree", env=env)
    git("fetch", "-q", "origin")
    parent = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "-q", "--verify", "origin/gh-pages"],
                            capture_output=True, text=True).stdout.strip()
    msg = f"Site for DUB CLASH {version} (from {git('rev-parse', '--short', 'HEAD')})"
    commit = git("commit-tree", tree, "-m", msg, *(["-p", parent] if parent else []))
    git("push", "-q", "origin", f"{commit}:refs/heads/gh-pages")
    print(f"gh-pages: {commit[:7]} {msg}")


if __name__ == "__main__":
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    main(*sys.argv[1:])
