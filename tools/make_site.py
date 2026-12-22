#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""SOUNDCLASH's site: fm1-base's (base/tools/make_site.py: the front page, installer, emulator, manual, words), then
SOUNDCLASH's own pages beside them, which base's site has no place for yet (platform/site-app-pages.md):

  dubplate/       the dub-plate press (app/web/dubplate/: index.html, dubplate.js)
  fm1ports.js     fm1-base's port finder (base/web/fm1ports.js) at the site's top, which the press imports; copied
                  only when base's site did not put it there (it does with companion = true)

CLI (as base's): make_site.py APP_DIR PKG VERSION OUT
"""
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
PAGES = ("dubplate",)


def main(app, pkg, version, out):
    subprocess.run([sys.executable, str(ROOT / "base" / "tools" / "make_site.py"), app, pkg, version, out], check=True)
    out, app = pathlib.Path(out), pathlib.Path(app)
    for page in PAGES:
        src = app / "web" / page
        if not (src / "index.html").exists():
            sys.exit(f"no {src}/index.html")
        shutil.copytree(src, out / page, dirs_exist_ok=True)
    if not (out / "fm1ports.js").exists():
        shutil.copy(ROOT / "base" / "web" / "fm1ports.js", out / "fm1ports.js")
    print(f"site: {out}: + {', '.join(p + '/' for p in PAGES)} (SOUNDCLASH's own), fm1ports.js")


if __name__ == "__main__":
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    main(*sys.argv[1:5])
