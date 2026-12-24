#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""DUB CLASH's site: fm1-base's (base/tools/make_site.py: the front page, installer, emulator, manual, words,
companion), then DUB CLASH's own pages beside them, which base's site has no place for yet
(platform/site-app-pages.md), then every page in DUB CLASH's colours (app/site/theme.css) with the section tabs on
top, as Bass Something 2's site does (Home, Emulator, Install, Riddims, Backup, Manual):

  dubplate/       the MIDI riddims importer, the dub-plate press (app/web/dubplate/: index.html, dubplate.js)
  backup/         base's backup page, the Backup tab (fm1.toml backup = true, app.h APP_BACKUP_OBJS): the settings
                  and the preset bank in one file, a restore confirmed on the FM-1, with DUB CLASH's notes
  companion/      base's companion page (not a tab): the settings alone as a file, for older settings-only backups; its
                  restore's result said plainly. The preset bank is not there: only backup/ restores it
  fm1ports.js     fm1-base's port finder (base/web/fm1ports.js) at the site's top, which the press imports; copied
                  only when base's site did not put it there (it does with companion = true)

The package must be a release build (./build.sh --release X.Y) and the emulator built (./build.sh --web).

CLI (as base's): make_site.py APP_DIR PKG VERSION OUT
"""
import pathlib
import re
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
PAGES = ("dubplate",)
TABS = (("", "Home"), ("emu/", "Emulator"), ("install/", "Install"), ("dubplate/", "Riddims"),
        ("backup/", "Backup"), ("manual/", "Manual"))
URL = "https://imijes.github.io/DUB-CLASH/"
META = {
    "": ("DUB CLASH: a dub sound-system clash for the M-VAVE FM-1",
         "DUB CLASH is firmware for the M-VAVE FM-1: a dub sound-system clash with riddims, a Space Echo, spring "
         "reverb, a Dub Preamp and three NPC sound systems to beat."),
    "install/": ("Install · DUB CLASH", "Install DUB CLASH on the M-VAVE FM-1 from Chrome or Edge, over USB."),
    "backup/": ("Backup · DUB CLASH", "Back up DUB CLASH's settings and 32-slot preset bank from the M-VAVE FM-1, "
                   "and put them back, from Chrome or Edge, over USB."),
    "manual/": ("Manual · DUB CLASH", "The manual for DUB CLASH on the M-VAVE FM-1: the pages and controls, SAVE "
                "and the preset bank, the clash, callouts, MIDI and the dub FX."),
}
INSTALL_NOTES = """<section class="dc-notes">
  <h2>Which image is this?</h2>
  <p>This page installs the <b>plain release image</b> (identity FM-1_24 and six digits). It carries no spoken
  callouts: every callout is silent, and the CC 43 audition is off. The SFX (air horn, ricochet, backspin) play.</p>
  <p>The <b>receiver image</b> (Bluetooth audio in, callouts baked in) is built locally with
  <code>tools/rx_build.sh</code> and installed with <code>python3 base/tools/fm1_install.py</code>; it is not
  offered here. See the manual's section 10.</p>
</section>
"""
COMPANION_NOTES = """<section class="dc-notes">
  <h2>Older settings-only backups</h2>
  <p>This page puts back a <b>settings</b> file, from a backup made before DUB CLASH had a full backup. It does not
  hold or restore the preset bank: for that, use the <a href="../backup/">Backup</a> page, which the FM-1 confirms
  (SEL yes, HOME no). A restore here never locks an NPC preset again.</p>
</section>
"""
BACKUP_NOTES = """<section class="dc-notes">
  <h2>What a DUB CLASH backup holds</h2>
  <p>One file with the <b>settings</b> (the active preset's knobs, the GLO channels, BPM SYNC) and the <b>preset
  bank</b> (your slots 1 to 29, their names, the active slot) and the NPC unlocks. The NPCs' slots 30 to 32 come with
  the firmware.</p>
  <p>A restore is checked whole first, then the FM-1 asks <b>RESTORE FROM USB?</b>: press <b>SEL</b> to restore,
  <b>HOME</b> to keep what it has. Only then is anything changed, all of it or none. The FM-1 then shows
  <b>RESTORED</b>, and this page says so. Stop playing first (no sound, no round on): the FM-1 says STOP FIRST
  otherwise.</p>
  <p>A restore never locks an NPC preset again: the unlocks are only ever added to.</p>
</section>
"""


# base's companion page reports "N files sent, M already the same": DUB CLASH's says whether a restore was done
RESTORE_OLD = 'return `Restored from ${file.name}: ${sent} file${sent === 1 ? "" : "s"} sent` + (only ? `, ${same} already the same.` : ".");'
RESTORE_NEW = ('return sent ? `Restore done: ${sent} file${sent === 1 ? "" : "s"} from ${file.name} written to the FM-1`'
               ' + (same ? `, ${same} already the same` : "") + ". The FM-1 shows RESTORED." : same ? `Nothing restored:'
               ' the FM-1 already has ${same === 1 ? "this file" : "these files"} from ${file.name}. Untick \u201conly what'
               ' changed\u201d to send ${same === 1 ? "it" : "them"} anyway.` : `Nothing restored from ${file.name}: see the list'
               ' below.`;')


def tabs(here, up):
    cur = ' aria-current="page"'
    items = "".join(f'<li><a href="{up + p or "./"}"{cur if p == here else ""}>{t}</a></li>' for p, t in TABS)
    return f'<nav aria-label="Site"><ul class="dc-tabs">{items}</ul></nav>\n'


def esc(s):
    return s.replace("&", "&amp;").replace('"', "&quot;")


def meta(html, here):
    if here not in META:
        return html
    title, desc = (esc(x) for x in META[here])
    html = re.sub(r"<title>.*?</title>", f"<title>{title}</title>", html, count=1, flags=re.S)
    html = re.sub(r'<meta name="description"[^>]*>\n?', "", html)
    tags = (f'<meta name="description" content="{desc}">\n<meta property="og:type" content="website">\n'
            f'<meta property="og:site_name" content="DUB CLASH">\n<meta property="og:title" content="{title}">\n'
            f'<meta property="og:description" content="{desc}">\n<meta property="og:url" content="{URL}{here}">\n'
            f'<meta property="og:image" content="{URL}manual/img/screen-playing.png">\n')
    return html.replace("</title>", "</title>\n" + tags.rstrip("\n"), 1)


def theme(page, here, css, extra=""):
    html = page.read_text(encoding="utf-8")
    if html.count("</head>") != 1:
        sys.exit(f"{page}: no </head> to put the theme before")
    html = meta(html.replace("</head>", f"<style>\n{css}</style>\n</head>"), here)
    nav = tabs(here, "../" * here.count("/"))
    if '<div class="page">' in html:                  # the front page and the manual (base's manual_html.py)
        html = html.replace('<div class="page">', '<div class="page">\n' + nav, 1)
    else:                                             # the installer, the companion, the press
        html, n = re.subn(r"<body[^>]*>\n?", lambda m: m.group(0) + nav, html, count=1)
        if n != 1:
            sys.exit(f"{page}: no <body> for the tabs")
    if here == "companion/":                          # the restore's result said plainly
        if html.count(RESTORE_OLD) != 1:
            sys.exit(f"{page}: base's restore message changed: update RESTORE_OLD in tools/make_site.py")
        html = html.replace(RESTORE_OLD, RESTORE_NEW)
    if extra:                                         # DUB CLASH's notes, before the footer or at the end
        html, n = re.subn(r"<footer", lambda m: extra + m.group(0), html, count=1)
        if n != 1:
            html = html.replace("</body>", extra + "</body>", 1)
    page.write_text(html, encoding="utf-8")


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
    css = (app / "site" / "theme.css").read_text(encoding="utf-8")
    extras = {"install/": INSTALL_NOTES, "backup/": BACKUP_NOTES, "companion/": COMPANION_NOTES}
    for here in [p for p, _ in TABS] + ["companion/"]:
        if here != "emu/" and (out / here / "index.html").exists():   # (the emulator brings its own page)
            theme(out / here / "index.html", here, css, extras.get(here, ""))
    print(f"site: {out}: + {', '.join(p + '/' for p in PAGES)} (DUB CLASH's own), fm1ports.js, tabs and theme")


if __name__ == "__main__":
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    main(*sys.argv[1:5])
