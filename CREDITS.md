# Credits

Soundclash is MPL-2.0. These are the parts it is built on, and their authors.

- **fm1-base** by Charles Vestal (MPL-2.0): the platform, in `base/` (submodule, never edited).
- **felucca-bsp** by hugelton / Hügelton Instruments (MPL-2.0): the board support package, in `base/bsp/`.
- **Optimist** Bluetooth stack by Henri David: base's `bt/`. Offered as `GPL-3.0-only OR MPL-2.0` and taken under
  MPL-2.0. Its dual SPDX lines are kept.

## Samples

- **Record-rewind SFX** (bank slot `REWIND`, v2 slice 5): Soundclash's own, synthesized procedurally by the local
  staging script `.staging/gen_rewind_sfx.py` (stdlib Python, fixed seed, no source recordings). It is not
  committed: like the rest of the MC/riddim bank it is baked locally by `tools/bake_riddims.py`.

## Artwork

- **Clash stage background and its cast** (the Speaker, the Selector, the MC and Player1; `app/ui/clash_art.h`):
  generated with PixelLab (<https://pixellab.ai>) for Soundclash by imijes, then cropped, scaled (the NPCs at half
  size) and mapped to one 15-colour palette by local scripts. The scripts and the source images are not committed.
- **Home scene** (the bedroom sound system backdrop and Player1's idle at the desk; `app/ui/home_art.h`): generated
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
- `app/engine/echo.*` (Stage B1 Space Echo), `fx_tab.c` and `fx.h`'s `sc_tanh16` are Soundclash's own (MPL-2.0),
  written from published descriptions and measurements only: no code from any tape-echo emulation was read or used
  (ChowTape, JE-201 and Dub-1-RND are GPL-3.0 and were not opened as code). Sources: V. Välimäki, J. Parker and J. S.
  Abel, "Parametric spring reverberation effect", JAES 58(7/8), 2010; J. Parker, "Efficient dispersion generation
  structures for spring reverb emulation", EURASIP JASP, 2011; J. Chowdhury, "Real-time physical modelling for analog
  tape machines", DAFx 2019; D. T. Yeh et al., DAFx 2006 (saturation). The multi-head echo's measured figures (head
  ratios 1 : 1.91 : 2.88, 60-175 ms head 1, a 0.33 s motor lag, an 85 Hz low cut and a 7.5 / 2.5 kHz speed-coupled
  high cut) come from the measurement notes in Bass Something 2's `docs/RE201_ROADMAP.md` (facts, no code). The
  half-band, filter and tanh tables are computed from closed forms.
- `app/engine/spring.*` (Stage B2 spring tank) and `hb.h` are Soundclash's own (MPL-2.0), written from the same
  published sources (Välimäki, Parker and Abel 2010; Parker 2011: delay loops with stretched all-pass dispersion);
  no spring-reverb code was read or used. Its delay, decay and filter tables are computed from closed forms.
  The 11-position stepped high-pass follows the corner layout of the passive studio high-pass filters used in 1970s
  Kingston dub mixing (King Tubby's); no code, schematic or recording is taken from anyone.

Nothing GPL-only is used. FM-Dub, Felucca GPL code and Ableton Link are not used.

## The dub-plate press (app/web/dubplate/) and dub plates (app/engine/patrec.h)

Written for SOUNDCLASH (MPL-2.0). The page's MIDI reading, General MIDI roles, chord hearing and completion, key and
mode inference (diatonic fit, circle-of-fifths proximity), voicings and backing line are its own; it finds the FM-1
with fm1-base's `web/fm1ports.js` (Charles Vestal, Chris Farrell; MPL-2.0), imported as the site serves it, not
copied. No MIDI file is part of SOUNDCLASH: the tests write their own. A plate made from someone's file carries the
terms its maker gives in the package's manifest (`.dubplate.json`), never in the firmware or this repository.

