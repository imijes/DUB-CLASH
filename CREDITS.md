# Credits

Soundclash is MPL-2.0. These are the parts it is built on, and their authors.

- **fm1-base** by Charles Vestal (MPL-2.0): the platform, in `base/` (submodule, never edited).
- **felucca-bsp** by hugelton / Hügelton Instruments (MPL-2.0): the board support package, in `base/bsp/`.
- **Optimist** Bluetooth stack by Henri David: base's `bt/`. Offered as `GPL-3.0-only OR MPL-2.0` and taken under
  MPL-2.0. Its dual SPDX lines are kept.

## Samples

- **Record backspin** (bank slot `REWIND`, the pull-up's scratch): "backspin" by **il112** on Freesound
  (<https://freesound.org/s/182316/>), CC0 1.0 (public domain dedication). Trimmed to 0.755 s, mixed to mono,
  resampled to 16 kHz and stored 8-bit with TPDF dither by a local staging script (numpy); not committed, baked
  locally by `tools/bake_riddims.py` (`"bits": 8`). It replaces the earlier synthesized rewind
  (`.staging/gen_rewind_sfx.py`, Soundclash's own).

## Artwork

- **Clash stage background and its cast** (the Speaker, the Selector, the MC and Player1; `app/ui/clash_art.h`):
  generated with PixelLab (<https://pixellab.ai>) for Soundclash by imijes, then cropped, scaled (the NPCs at half
  size) and mapped to one 15-colour palette by local scripts. The scripts and the source images are not committed.
- **Home scene** (the bedroom sound system backdrop and Player1's SQUAT, SPIN, BOB (the GROOVIN loop) and DUB clips at the desk; `app/ui/home_art.h`): generated
  with PixelLab for Soundclash by imijes, then cropped and mapped to the stage's palette by a local script (not
  committed, nor are the source images).

## The Clash stage's camera (`app/ui/art.h`)

- The moves between shots (a zoom in log steps along an eased curve, the window's centre carried across) and the
  16.16 sampling of a window drawn 1:1 first, are adapted from **Bass Something 2**'s Knob Zoom (`zoom_ease`,
  `zoom_step`, `zoom_blow` in `bs2/app.c`), MPL-2.0, Copyright (C) 2026 Charles Vestal and John Brown.
- The fixed shots as windows on one picture, runs drawn straight through the camera as 2 x 2 spans, and a dither
  keyed to the screen's pixels are ideas from **FM-Dub** (`ui_soundsystem.c`'s viewport page). FM-Dub is GPL-3.0:
  no code was copied; Soundclash's are its own.

## A2DP sink (receiver build only: `tools/rx_build.sh`, docs/BT_SBC_LIFT.md)

- **FM-1 Audio Router** by MAX RAVE, `maxravedj/fm1-audio-router` v0.7.2 (`db71f370`), MPL-2.0. It is the source of
  `platform/receiver/bt_receiver_*` (SBC-only subset, Soundclash edits marked inline) and of the hunks in
  `platform/0004..0008`.
- **SBC decoder** by Open Interface North America / The Android Open Source Project (Apache-2.0). This is base's
  reference copy at `tests/bt/ref/sbc_dec/`, with the donor's two marked changes (`platform/0003`). Its copyright
  headers, README and `LICENSES/Apache-2.0.txt` are kept.
- `platform/receiver/bt_receiver_pcm.c`, `app/engine/btin.*`, `asrc.*` and `btin_feed.*` are Soundclash's own
  (MPL-2.0).
- `app/engine/preamp.*` (Stage A HPF + isolator) and its `fx.h` filter/meter helpers are Soundclash's own (MPL-2.0).
- `app/engine/echo.*` (Stage B1 Space Echo: tape), `tank.*` (the RE-201 spring tank: the echo's and the reverb's SPRING), `reverb.*` (Stage B2 MIX REVERB) and `fmath.h`
  are ported 1:1 from Bass Something 2 (John Brown, MPL-2.0): `bs2/bs2_se.c` (Space Something 201, after the Roland
  RE-201) and `bs2/bs2_fx.c` / `bs2/app.c` (the reverb's five types). Its sources, as there: V. Välimäki, J. Parker and
  J. S. Abel, "Parametric spring reverberation effect", JAES 58(7/8), 2010, and the RE-201 measurement notes in its
  `docs/RE201_ROADMAP.md`. `fmath.h` uses fm1-base's `include/fastmath.h` (Charles Vestal, MPL-2.0).
  `fx_tab.c`, `fx.h`'s `sc_tanh16` and `hb.h` are Soundclash's own (MPL-2.0), their tables computed from closed forms.
  The 11-position stepped high-pass follows the corner layout of the passive studio high-pass filters used in 1970s
  Kingston dub mixing (King Tubby's); no code, schematic or recording is taken from anyone.

Nothing GPL-only is used. FM-Dub, Felucca GPL code and Ableton Link are not used.

## The dub-plate press (app/web/dubplate/) and dub plates (app/engine/patrec.h)

Written for SOUNDCLASH (MPL-2.0). The page's MIDI reading, General MIDI roles, chord hearing and completion, key and
mode inference (diatonic fit, circle-of-fifths proximity), voicings and backing line are its own; it finds the FM-1
with fm1-base's `web/fm1ports.js` (Charles Vestal, Chris Farrell; MPL-2.0), imported as the site serves it, not
copied. No MIDI file is part of SOUNDCLASH: the tests write their own. A plate made from someone's file carries the
terms its maker gives in the package's manifest (`.dubplate.json`), never in the firmware or this repository.


## HOME gestures

The HOME-mode gesture names, combos and building-block icons (`app/engine/gesture.c`, `app/ui/gest_art.h`, 8 x 8
1-bit) are original to SOUNDCLASH. The combo names nod to King Tubby, Lee Perry (the Black Ark) and the sound-system
wheel-up tradition as lineage tags only; no code, art or audio from them or anyone else is used.

## Speech callouts (`app/engine/speech.c`)

The LPC voice is original to Soundclash (MPL-2.0); no Speak37 code or data is used. Its coding tables (energy,
pitch, K1..K10, chirp) are the TI TMS5220's as MAME documents them, `src/devices/sound/tms5110r.hxx`
(BSD-3-Clause; copyright-holders Frank Palazzolo, Couriersud, Jonathan Gevaryahu). Callout words are spoken offline
by espeak-ng (its output only; the program is not linked or shipped) and LPC-encoded by our own encoder.
