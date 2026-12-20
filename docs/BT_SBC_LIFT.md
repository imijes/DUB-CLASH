# Bluetooth A2DP sink: scoped SBC-only donor lift

Status: **lifted and building (receiver device image 222,924 B, all build checks ok; host tests green). Hardware
checks owed: docs/BT_RX_CHECKLIST.md.** `tools/rx_build.sh` exports base/ at 0dfcbf5, applies `platform/0001..0008`,
copies `platform/receiver/` in, and builds a receiver copy of app/ (`APP_BT_RECEIVER`, `bt_audio`, sbc_dec as o2 units,
`-fwrapv` on all o2 units). base/, `tools/build.py`, tags v0.2 / v0.2.1, `riddims.*` and AVRCP are untouched; the
committed app/ stays receiver-off.
**Follow-up (approved 2026-12-19):** `-fwrapv` stays on every o2 unit for the first flash. Narrow it to the SBC /
receiver files (a per-file flag in the export, still no `build.py` patch) if engine / DSP timing (debug stats' longest
render) or the tests show any change. BLE stays on with the sink; the donor's `plat_ble_enable(0)` comes back only if
checklist §1 fails on hardware.

| Build | Image | `.ram_text` | `.data`+`.bss` | Pool |
|---|---|---|---|---|
| `./build.sh` (receiver off) | 185,100 B | 3,752 B | 41,816 B | 204,888 B (ring 32 KiB) |
| `tools/rx_build.sh` (SBC sink, CPU0) | 222,996 B (+37,896) | 3,752 B (±0) | 49,356 B (+7,540) | 220,952 B (+16,064) |

Hardware results so far (iPhone SBC, BLE MIDI alongside): docs/BUDGETS.md, "A2DP sink on hardware". The ring went
from 16 to 32 KiB after main-loop passes of 25–43 ms underran the 46 ms headroom.

The sink's code runs from flash, in the Bluetooth foreground (not the render), so plan item 4's RAM-code risk did not
materialise: `.ram_text` is unchanged. The square-wave check in `test_engine.c` is bounded at 4,450 (was 4,100): it
is the drift filter's ringing (16-tap windowed sinc, Gibbs on an ideal square, measured 4,408 = +10.2 %), not gain.

Donor pin:
`maxravedj/fm1-audio-router` v0.7.2 (`db71f370aa3b327e298b818855ba952dd3b9948f`). The engine seam (`app/engine/btin.*`, `btin_feed.*`) is
Soundclash's own MPL-2.0 code, written against the contract below. The baseline is `fea49a9` on
`spike/a2dp-sink-audit`, with base/ pinned at `0dfcbf5`. Tags v0.2 / v0.2.1 and `app/engine/riddims.*` stay as
they are.

## Donor

- **FM-1 Audio Router** (`fm1-audio-gateway` app, fmhub author "MAX RAVE"). It is a fork of fm1-base, and its
  receiver files are `SPDX-License-Identifier: MPL-2.0`.
- Its `bt/` stack comes from Optimist (Henri David), offered as `GPL-3.0-only OR MPL-2.0` and taken under MPL-2.0.
  The dual SPDX headers are kept.
- Its `bt/br/sbc_dec/` is AOSP / Open Interface's SBC decoder (Apache-2.0), with two marked changes (see its
  README).
- Not Sloop, not FM-Dub, not Felucca GPL: nothing GPL-only is in scope. Ableton Link (`link/`, GPL-3.0-only) is
  never enabled (`link = true` is absent).

## SBC-only donor build (measured, Docker ubuntu:24.04, amd64 under Rosetta)

Setup: in `app.h`, `APP_BT_AAC`, `APP_BT_APTX`, `APP_BT_LDAC`, `APP_BT_MULTIPOINT` and `APP_BT_AAC_DISPLAY` are
commented out. `APP_BT_SBC_CPU2` and `APP_BT_RESAMPLE_CPU2` stay. The AAC symbols (`PVMP4AudioDecodeFrame`,
`huffspec_fxp`, `hufffac`) were dropped from `fm1.toml ram_code_allow`, because the checker fails on allow-list
entries that are not linked. All build checks pass.

| Store | SBC-only donor (whole app) |
|---|---|
| Flash image | 206,092 B (app slot 581,564 B) |
| SRAM in all | 304,024 B of 491,264 B (free 187,240 B, 8,192 B kept spare) |
| RAM code (`.ram_text`, `ram_runtime = true`) | 137,144 B |
| RAM `.data` + `.bss` | 142,872 B |
| Pool | 24,008 B |

Exclusions, checked against the ELF symbol table:

- No functions linked for AAC (`PVMP4*`, `huff*`), aptX, LDAC, multipoint or Link.
- `BR_LINKS` is 1.
- Discovery advertises only SEID 4 (SBC): `btr_seid()` returns 0 for the others.
- What remains is dead const data: three AVDTP caps tables of 12–14 B in `btr_signal`, and the one-byte flags
  `gateway_aac_active` / `gateway_ldac_active`. Removing them belongs in the lift's `#ifdef`s.

Receiver-owned RAM objects in that build:

- `.bss` 26,887 B: `btr_output` 16,384 B, `btr_pcm` 8,192 B, `br_channels` 1,084 B.
- `.data` 25,527 B: `BTR_FIR_44` and `BTR_FIR_48` resampler tables, 12,480 B each.
- `.pool` 16,064 B: `bti_ring` 11,648 B, `bti_tab` 4,352 B.

## Budget gap: decision needed before any lift

- Soundclash's `.data` + `.bss` is 77,908 B of 98,304 B (20,396 B free).
- The receiver's RAM objects alone are about 52 KB, before the BR/EDR link layer, SSP and uECC.

**Progress (build DB5DA8CD, docs/BUDGETS.md):**
- **Item 1 (own stack):** done in 3D329615.
- **Items 2 and 3:** done on Soundclash's side.
  - The donor's 44.1 kHz path still needed `BTR_FIR_44`: it is a ±1000 ppm clock-drift servo, not only a rate
    converter.
  - Soundclash now corrects drift itself on the reader side (`app/engine/asrc.*`): its own 16-tap × 32-phase table,
    1,056 B in flash.
  - So all of `BTR_FIR_44`/`BTR_FIR_48`, `btr_output`, `btr_pcm` and the CPU2 resampler go. The decoder writes
    straight into `sc_btin_buf`.
  - The 8 KiB `btr_pcm` reservation is released, so the caps are back to 144 of 160 KiB.
- **Pool, exact:** 188,504 B now (Soundclash 114,688 B of it).
  - After the lift: +16,064 B (base's `bti_ring` 11,648 + `bti_tab` 4,352, which are its BR stack's, not the
    receiver's) = **204,568 of 344,064 B (139,496 B free, 40.5%)**.
  - The receiver adds no pool of its own.

**Hardware checks required after flashing** (procedure and sign-off table: docs/BT_RX_CHECKLIST.md):
- **BLE MIDI coexistence on the own stack.** A computer as peripheral, then a Bluetooth MIDI device as central (in
  turn: the own stack holds one BLE link at a time). Check notes both ways, pairing/bond reload after a power cycle, and reconnects. Do
  this before the A2DP sink shares the radio, and again after.
- **CPU2 -> ring memory barrier.** `sc_btin`'s compiler barrier against CPU2/CPU0 SRAM. The second core is not
  built in at DB5DA8CD, and the first lift decodes on CPU0 (same core as the render). So this check applies once a
  CPU2 decode or feed is enabled. Until it passes, CPU0 does the writing.
- **Drift and bursts on real sources.** iOS and Android with long playback (≥ 30 min). Read `trim` (expect tens of
  ppm), `underruns` and `overruns` (0 after the start), and listen for sources that send ahead at stream start.

The plan below closes the gap. Each item needs a measurement, and moving to the own stack needs hardware BLE MIDI
re-verification:

1. **Own stack** (`ble_stack = "own"`). It removes JieLi's heap, `tasks` and `bd_base` (about 37,236 B,
   docs/BUDGETS.md). It also requires BLE MIDI and the central to be re-checked on hardware.
2. **44.1 kHz only (done, Soundclash side).**
   - The sink advertises and accepts SBC at 44.1 kHz only: `BTR_CAPS[0]` goes from `0x3f` to `0x2f`, and
     `btr_conf_valid` requires `(c[0] & 0xf0) == 0x20`, so a 48 kHz SET_CONFIGURATION gets 0x29.
   - Both FIR tables (24,960 B) and the CPU2 resampler are gone.
   - Drift: `app/engine/asrc.*`.
     - The table: 16-tap × 32-phase windowed sinc, fc 0.9 × Nyquist, Kaiser β 6, interpolated between phases.
     - Response on every phase: DC is bit-exact; 30–60 Hz and 1–10 kHz move by less than 0.003 dB; 15 kHz is
       −0.05 dB; 18 kHz is −1.9 dB.
     - The servo: a P term behind a ~0.74 s low-pass, clamped at 1200 ppm, aiming at half the ring.
     - Host tests at ±1000, +250 and 0 ppm with 128-frame bursts over 120 s: no underruns, overruns or clicks, and
       trim lands within 5 ppm.
   - Risk: a few sources insist on 48 kHz. They are refused, not resampled.
3. **Pool, not `.bss` (done, Soundclash side).**
   - `btr_output` (16 KiB) and `btr_pcm` are both gone. (`btr_pcm` would have been 32 KiB on the donor's non-CPU2
     path, `BTR_RING 8192`.)
   - The decoder writes into Soundclash's pool ring through `app_bt_pcm` → `sc_btin_write`: `sc_btin_buf`, 16 KiB,
     `SC_BTIN_RING_BYTES`, already counted.
   - `platform/receiver/bt_receiver_pcm.c` replaces the donor's `bt_receiver_pcm.c`.
4. **RAM code.** `.ram_text` cap is 32,768 B and Soundclash uses 7,604 B. The donor needs `ram_runtime = true`
   (137 KB of RAM code). Lift only the SBC decode + AVDTP media path into `.ram_text`, and measure. This is the
   largest open risk.

## Files in scope (SBC-only)

- **Receiver** (`bt/br/`, MPL-2.0): `bt_receiver.h`, `bt_receiver_l2cap.c`, `bt_receiver_media.c`,
  `bt_receiver_profile.c`, `bt_receiver_page.c`/`.h`, `bt_receiver_link.c`,
  `bt_receiver_radio.c`, `bt_receiver_reconnect.c`, and `bt_receiver_ui.h`.
  - `bt_receiver_multipoint.c` is kept verbatim but is compiled only with multipoint (its `br_avrcp_poll` too). The
    single-link AVRCP is `bt_receiver_avrcp.c` (Soundclash's).
- **Replaced:** `bt_receiver_pcm.c` by `platform/receiver/bt_receiver_pcm.c` (Soundclash's, 20 lines:
  `btr_pcm_put` → `app_bt_pcm`, `btr_audio_reset` a no-op).
- **Marked Soundclash edits to lifted files** (inline `Soundclash:` comments):
  - `bt_receiver.h`: `BTR_CAPS[0]` `0x3f` → `0x2f`. Drop `btr_pcm_mix`. The `BTR_CODEC_*` enum stays whole (the
    profile names them; `btr_seid` refuses every SEID but 4, so none is ever selected).
  - `bt_receiver_profile.c`: `btr_conf_valid` accepts 44.1 kHz only. The rate helper returns 44100.
  - `bt_receiver_device.c`: drop `plat_bt_receiver_mix`, `_graphs`, `_preference`, `_codecs` and the multipoint
    branches. Keep `own_bta_poll` → `bp_poll` (no `_cpu2` polls). **BLE stays on:** the donor's
    `plat_bt_receiver_on` called `plat_ble_enable(0)` (no BLE MIDI while the sink is on); Soundclash keeps BLE as the
    app set it, as base's source role does. Checklist §1 decides whether that holds on hardware.
  - app.c (Soundclash's): under `APP_BT_RECEIVER` the main loop turns the sink on and keeps it discoverable while no
    source is connected; `app_stats` reports link bits, `overruns`, `underruns` and trim (ppm) in the debug stats.
- **Excluded:** `bt_receiver_aac.c`, `_aptx.c`, `_ldac.c`, `aac_dec/`, `aptx_dec/`, `ldac_dec/`, and
  `bt_receiver_debug.h` (unless `ble_diag`). `bt_receiver_fir.h` is excluded under plan item 2.
- **Decoder:** `bt/br/sbc_dec/` (Apache-2.0).
  - Prefer base's own reference copy, `base/tests/bt/ref/sbc_dec/` (present at `0dfcbf5`, 28 files), plus the
    donor's two marked changes (`alloc.c` `<stddef.h>`; the unsigned shift in `synthesis-sbc.c`). That cuts the
    donor dependency to two small hunks.
  - Keep every original copyright header, the README and `LICENSES/Apache-2.0.txt`.
- **Platform glue:** `device/bt_receiver_device.c` (MPL-2.0, 135 lines, the receiver backend of `bt_own_audio.c`),
  plus the `plat_bt_receiver_*` declarations in `include/plat.h` (around line 1044).

## base/ hunks: platform/*.patch, never a submodule edit

base/ is never edited. Each hunk goes in a `platform/NNNN-*.patch` file applied at build time. Each patch has a
header with: what it does, the target upstream PR, and its removal condition.

Applied by `tools/rx_build.sh` to the export (with `patch -p1`); base/ stays clean.
- `platform/0001-bt-receiver-plat-api.patch`, in `include/plat.h` under `#ifdef APP_BT_RECEIVER`:
  - `plat_bt_receiver_on`/`pair`/`pairing`/`connected`/`codec`, with only `PLAT_BT_CODEC_NONE`/`SBC`. Declared
    unconditionally: the unity build reads plat.h before app.h, so an `#ifdef APP_BT_RECEIVER` there never fires.
  - The app hook `app_bt_pcm`.
  - No `plat_bt_receiver_mix`.
- `platform/0002-bt-receiver-own-audio.patch`: `device/bt_own_audio.c` includes `bt_receiver_device.c` in place of
  the source backend. The receiver comes in through the own stack's `bt_own.c` → `bt_own_audio.c` chain (with
  `FM1B_BT_AUDIO`), as in the donor, not through `unity.c`.
- `platform/0003-sbc-dec-freestanding.patch`: the donor's two marked hunks on `tests/bt/ref/sbc_dec` (`alloc.c`
  `<stddef.h>`; the unsigned shift in `synthesis-sbc.c`). `rx_build.sh` copies the result to `bt/br/sbc_dec`.
- `platform/0004-bt-receiver-inq.patch`: `bt_inq.c` hosts the sink (4,352 B engine table, `bt_receiver_link.c` in
  place of `bt_page.c` / `bt_audio.c`, `br_rx_ready` gating the RX ring).
- `platform/0005-bt-receiver-sdp.patch`: `bt_sdps.c` says AudioSink (0x110B), name SOUNDCLASH, no AVRCP target record.
- `platform/0006-uecc-wl82-mul.patch`: `uECC.c` muladd's 64-bit product in its own noinline function (WL82 erratum).
- `platform/0007-bt-ssp-peripheral.patch`: `bt_ssp.c` gets SSP's responder side for an incoming ACL (donor verbatim).
- `platform/0008-bsp-br-rx-window.patch`: felucca-bsp `fm1_bredr.h` gets `fm1_br_rx_window` / `_set` only.
- **Build gate: no `tools/build.py` patch.**
  - `APP_BT_RECEIVER` goes in app.h.
  - fm1.toml gets `bt_audio = true`.
  - `sbc_dec/*.c` compile as app `o2` units, with `-fwrapv` in `o2_cflags`.
- **Done:** `tools/rx_build.sh` (above). Host stubs for `plat_bt_receiver_*` live in app.c under `PLAT_HOST`, so no
  `host/plat_host.c` patch. `tests/run_tests.sh` runs the receiver host sim and `app/tests/test_rx_profile.c` (SEID 4
  only, caps 0x2f, 48 kHz refused with 0x29).

**Upstream PR note (fm1-base):** "A2DP sink role for the own BR/EDR stack, SBC-only, behind `APP_BT_RECEIVER`
(off by default; the source role is unchanged)." The patches go once fm1-base ships an equivalent sink and
Soundclash's base/ pin includes it. Then delete `platform/000[1-3]*` and re-run tests and the device build.

## Engine contract (done, this branch)

- The device's media path calls `app_bt_pcm` → `sc_btin_write` with interleaved stereo int16 at 44.1 kHz.
  - There is one writer: the Bluetooth foreground on CPU0, where `btr_decode` runs.
  - `sc_btin_feed` stays detached while the receiver is on. It remains the host sim's tone path and the seam for a
    later CPU2 decode, where encoded packets queue and are decoded on pull (backlog kept encoded, about 5× smaller).
  - On FALLBACK the platform must stop CPU2's decode job before CPU0 takes over.
- The reader corrects clock drift (`asrc.h`): it plays at 1 + trim, servoed to half the ring.
- Before cross-core writes are enabled, check on hardware that `sc_btin`'s compiler barrier is enough between CPU2
  and CPU0 SRAM (no cache), or add a fence.
- The render folds to mono at −6 dB under the CC 107 = 32 duck. Underruns fade out with no click.
  - A starved reader resumes once half the ring (4,096 frames, about 93 ms) is buffered again. That is the
    servo's target too, so a resumed stream has no pitch slew.
  - A burst past the free half of the ring (about 93 ms) is dropped and counted (`overruns`). A source that sends
    ahead at stream start is a hardware check.
- Never on the render path: pairing, SDP/AVDTP signalling, link-key saves (store writes at safe boundaries
  only), logging.

## AVRCP transport slice (play / pause / stop to the connected source)

**Status: AVRCP baseline on hardware: image 225,184 B, package c0866bf3607b (FM1B_BUILD 2D1B3740).** With an
iPhone and Apple Music, PAUSE and PLAY taps work, and every press and release is ACCEPTED (checklist r1–r3). History: The first hardware run on 93DDA098 (image 223,924 B): the FM-1 showed BT PLAY / PAUSE /
STOP, but the iPhone did nothing. Cause: three more `APP_BT_MULTIPOINT` gates in `bt_receiver_l2cap.c`:
- a peer's AVCTP connect (PSM 0x17) was refused;
- the answer to our own AVCTP connect was ignored;
- the peer-closed hold was off.
So channel 3 never opened and every op expired after 1 s. All three are ungated in the build with image
224,788 B. Its FM1B_BUILD is still 93DDA098: the id does not follow source edits outside git, so tell the images
apart by size.

That build also logs AVRCP events to the radio log (`fm1_remote.py log`, at most 24 lines a link):
- `in accepted/refused`, `out open/accepted/refused/crossed`, `ready mtu`, `down`, `closed by peer`;
- `tx OP N`, `rsp CODE OPCODE` (09 = ACCEPTED), `in cmd CTYPE OPCODE`;
- `drop stale/no channel`.
Our own open now waits 3 s after the link is secure (it was 1 s), because iOS opens its own channel.
- `platform/receiver/bt_receiver_avrcp.c` is Soundclash's own. It opens AVCTP 1 s after the link is secure if the
  source has not, and sends a 4-entry queue of PASS THROUGH press + release pairs.
- `bt_receiver_l2cap.c`:
  - `BTR_CHANNELS` is now 4 single-link too. With 3, a phone's AVCTP connection (PSM 0x17) was refused.
  - Incoming AV/C commands get NOT_IMPLEMENTED (no longer multipoint-only).
- 0005 adds an AVRCP Controller record (handle 2). 0001 adds `plat_bt_receiver_streaming` and
  `plat_bt_receiver_transport` (`_sent` / `_dropped`).
- **Mapping changed from item 2 below: the FM-1 has no STOP or SHIFT button.**
  - Main page, a source connected: each tap of PLAY sends PAUSE or PLAY in turn, whichever was not sent last. The
    turn is resynced to the AVDTP state whenever that state changes, so a pause or play from the phone is followed.
    There is no STOP (iOS treats PASS THROUGH STOP as the end of the session).
  - The screen says "BT PLAY" / "BT PAUSE".
  - Hardware, image 224,788 B: the channel opened and iOS ACCEPTED (`rsp 09`), but the second tap did not resume.
    The tap read the AVDTP state, and iOS stays STREAMING for a while after a PAUSE, so the tap sent PAUSE again.
    Fixed in 2D1B3740 (above).
  - Log: `tx press 46 00LL` / `tx release C6 00LL` (LL is the AVCTP label), then `rsp 09 7C46` / `rsp 09 7CC6`.
    Each line starts with a rolling digit (`3 AVRCP tx press 46 000B`), because base's `shim_log` folds any line whose
    first 5 characters match the previous one. With a plain `BT AVRCP` prefix, a tap's four lines showed as one.
  - The clash page keeps PLAY = GO. No source connected: PLAY is unchanged.
  - The clash and the groove are never touched.


What the donor has:

- `br_avrcp_poll()` (`bt_receiver_multipoint.c`, called from `bt_receiver_link.c`) opens AVCTP on PSM 0x17 about
  1 s after encryption.
- It sends only PASS THROUGH **PAUSE**: opcode `0x7c`, op_id `0x46`, press then release (`0xc6`), as two labelled
  transactions.
- It is driven by `brc.pause`, a one-shot flag the multipoint switch sets. There is no PLAY or STOP, and no
  app-facing API.

Scope (Soundclash's own code: extend the pattern, do not copy the multipoint logic):

1. **Queue off the render.**
   - Add `plat_bt_receiver_transport(uint8_t op)`, with op `PLAY 0x44`, `STOP 0x45` or `PAUSE 0x46`.
   - It pushes into a 4-entry SPSC byte ring. The main loop is the producer and `br_avrcp_poll` (the BT
     foreground on CPU0) is the consumer.
   - Each op becomes a press + release pair, sent only when `BTR_ROOM(2)` and the AVRCP channel is configured.
   - A full queue drops the op and counts it. A newer op of the same kind coalesces.
   - The audio interrupt never calls it. MIDI transport from the router is posted by the main loop, like the
     keys.
2. **Route FM-1 PLAY / STOP when the sink is active.**
   - While `plat_bt_receiver_connected()` and a stream is configured, PLAY sends AVRCP PLAY and STOP sends AVRCP
     PAUSE (see the quirk below). They do not start or stop the clash or groove.
   - Otherwise they keep their current engine roles.
   - SHIFT+STOP sends a real AVRCP STOP.
   - The screen says "BT PLAY" / "BT PAUSE".
3. **iOS and source quirks** (document them; confirm on hardware):
   - iOS treats PASS THROUGH STOP as "end the session". Some apps, Music among them, then need PLAY twice, or need
     to be foregrounded. Map STOP to PAUSE for this reason.
   - iOS and some Android players toggle on PLAY or PAUSE and ignore the other while in a transitional state. The
     AVDTP stream state (`BTR_STREAMING` vs `OPEN`) is the only truth, so the UI shows that state, not the last op
     sent.
   - Pausing suspends AVDTP after a delay that varies by source. The ring then underruns and fades out (no click).
     Resuming waits for the prefill.
   - Don't re-open a peer-closed AVRCP channel at once: the donor's existing hold applies.
4. **Gating.**
   - All of it sits under `APP_BT_RECEIVER` and AVRCP. Nothing in the SBC-only exclusions changes.
   - Host sim: a stub `plat_bt_receiver_transport` that records ops, plus a script check that PLAY / STOP while
     "connected" produce `0x44` / `0x46` press-release pairs and do not touch `sc_clash`.

## Credits to record on lift

- `CREDITS.md` and `app/fm1.toml credits`: FM-1 Audio Router (receiver), Henri David / Optimist (`bt/` stack,
  under MPL-2.0 from the dual offer), and AOSP / Open Interface (SBC decoder, Apache-2.0, NOTICE / README kept).
- Every lifted file keeps its SPDX line and original header untouched. Soundclash changes are marked inline.
