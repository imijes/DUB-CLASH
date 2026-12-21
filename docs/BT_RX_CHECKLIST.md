# A2DP sink: flash and post-flash checklist

This checks the receiver build from `tools/rx_build.sh`: SBC only, 44.1 kHz only, decoded on CPU0. That build is an
export of base 0dfcbf5 with `platform/0001..0008` applied and `platform/receiver/` copied in. base/ itself is never
edited. Background is in docs/BT_SBC_LIFT.md.

Fill in every `____` as you go. Each check passes or fails on its own: a fail does not stop the remaining checks
unless the check says so.

## 0. Build and flash

| Step | Command / action | Expect |
|---|---|---|
| 0.1 | `./tests/run_tests.sh` | exit 0. The run includes the `rx` host scripts and `test_rx_profile` |
| 0.2 | `JIELI_TOOLCHAIN=~/.jieli/toolchain ./build.sh` | Baseline (receiver off): image 185,100 B, `.data+.bss` 41,816 B, pool 204,888 B. Build id: **9090FE1B** (78EEEF0F was the 16 KiB ring) |
| 0.3 | Flash the baseline: `base/tools/fm1_install.py app/build/soundclash.fwsc` | Restarts as FM-1_2400 |
| 0.4 | Run **§1 (a) BEFORE** on this baseline image |  |
| 0.5 | `JIELI_TOOLCHAIN=~/.jieli/toolchain tools/rx_build.sh` | All checks `ok`. Image 222,996 B, `.ram_text` 3,752 B, `.data+.bss` 49,356 B, pool 220,952 B of 344,064 B. Build id: **6A7FAA02** (32 KiB ring; 6AA50308 and 530C91F1 were 16 KiB) |
| 0.6 | `base/tools/fm1_install.py build/rx/app/build/soundclash.fwsc` | Restarts as FM-1_2400 |
| 0.7 | `base/tools/fm1_remote.py stats --clear`, then `crashes --clear` | Both start empty. The app turns the stats on at boot: one 7-byte snapshot every 5 min |
| 0.8 | Keep `build/rx/app/build/soundclash.elf` for this build id | Needed for `crashes --elf` |

Stats layout (`APP_STATS_LAYOUT "bt 1 ovrms 2 und 1 lost 1 ppm 2"`). The readout prints fields unsigned, and all
fields saturate:

- **`bt` bits:** 1 = connected, 2 = SBC configured, 4 = discoverable, 8 = ring quiet (faded out), 16 = trim
  negative. So `bt 19` means connected + SBC + negative trim.
- **`ovrms`:** ms of audio dropped on a full ring. Backlog bursts after a link gap show up here.
- **`und`:** underrun events.
- **`lost`:** packets lost before the ring: RTP gaps, malformed packets, decoder errors, RX-ring drops.
- **`ppm`:** the size of the drift trim; its sign is `bt` bit 16.

**Rollback:** reinstall the baseline `.fwsc` from 0.3.

## 1. (a) BLE MIDI central + peripheral coexistence, before and after the receiver

This is the first hardware test of `ble_stack = "own"`. The donor turned BLE off when its sink started
(`plat_ble_enable(0)`). The Soundclash lift keeps BLE running beside BR/EDR, as base's source role does (marked edit
in `platform/receiver/bt_receiver_device.c`). So check this carefully.

Setup. The own stack holds **one BLE link at a time** (base/docs/bt/BLE-STACK.md: "two links at once" is not
built; it does not advertise while a link is up). So the roles are tested **in turn**, never together:

- **Peripheral role:** the Mac (Audio MIDI Setup → MIDI Studio → Bluetooth → SOUNDCLASH → Connect). `BLE` lit.
- **Central role:** the FM-1 connects out. Disconnect the Mac's BLE first (USB can stay). The peer is an iPhone BLE
  MIDI app advertising (e.g. midiflow, kept in the foreground) or a BLE MIDI controller: REC tap → ALGORITHM to pick
  → REC tap. `DEV` lit. An iPhone wants an authenticated key: expect a passkey step (BLE-STACK.md §9).

| # | Check | BEFORE (0.3 baseline) | AFTER (0.6 rx, sink on) |
|---|---|---|---|
| a1 | Peripheral: the Mac connects; while it is up, the FM-1 is not discoverable to a second device (expected) | ____ | ____ |
| a2 | Peripheral: notes Mac → FM-1 for 60 s, no stuck or dropped notes | ____ | ____ |
| a3 | Peripheral: FM-1 keys → Mac for 60 s | ____ | ____ |
| a4 | Central: the FM-1 finds and connects to the iPhone / controller; notes both ways for 60 s | ____ | ____ |
| a5 | Power-cycle: the last link's bond reloads and it reconnects with no re-pairing (each role once) | ____ | ____ |
| a6 | Turn the peer off and back on: it reconnects within 10 s (each role once) | ____ | ____ |
| a7 | AFTER only: a phone streaming A2DP (§2) while a2–a3 run with the Mac. No MIDI dropouts, no audio dropouts (`ovrms`/`und` unchanged) | n/a | ____ |
| a8 | AFTER only: pair a new A2DP phone while the Mac's BLE MIDI link stays up (discovery, SSP, then stream) | n/a | ____ |

Note: the A2DP sink is BR/EDR (Classic), a separate link from BLE, so a7/a8 (one BLE link + one A2DP link) is the
coexistence that matters. Two BLE MIDI links at once is a stack limit, not a sink regression.

Pass: every BEFORE row passes, and AFTER matches BEFORE.

If a1–a6 fail only AFTER, or a7/a8 fail, the cause is radio sharing:

1. Run `fm1_remote.py log` and look at the radio's log.
2. Repeat with the A2DP source idle versus streaming.
3. Fallback, a 1-line app decision: put `plat_ble_enable(0)` back in the sink's on-path, as the donor had it. This is
   a product decision (no BLE MIDI while the sink is on), so ask before shipping it.

If a row fails BEFORE, the own stack itself regressed: stop and report it. Do not go on to judge the sink.

## 2. (b) Long playback on iOS and Android, and the ~46 ms burst drop counters

For each source, ≥ 30 min continuous playback at 44.1 kHz SBC (iOS sends SBC at 44.1 kHz; on Android set
Developer options → Bluetooth audio codec SBC, sample rate 44.1 kHz).

| # | Check | iOS (model / OS: ____) | Android (model / OS: ____) |
|---|---|---|---|
| b1 | Discovers "SOUNDCLASH" while `bt` bit 4 is set; pairs with no PIN (SSP, NoInputNoOutput) | ____ | ____ |
| b2 | Stream starts; `bt` = 3 (connected + SBC) | ____ | ____ |
| b3 | Stream start: `ovrms` after the first 5 s. A source that sends ahead past the ring's free half (4,096 frames ≈ 93 ms) is dropped and counted here | ____ | ____ |
| b4 | 30 min: `ovrms` stays at the b3 value (0 growth after start) | ____ | ____ |
| b5 | 30 min: `und` stays at its value after start (0 growth) | ____ | ____ |
| b6 | `ppm` settles to tens of ppm and stays within ±1200 (the servo's clamp). Value: ____ | ____ | ____ |
| b7 | Listen: no clicks or pitch wobble; mono fold at −6 dB under the CC 107 = 32 duck | ____ | ____ |
| b8 | Pause / resume on the phone: fade out with no click; resumes after the ~46 ms prefill with no pitch slew | ____ | ____ |
| b9 | Walk out of range and back: the link drops, the ring fades, it reconnects (bonded), no crash (`crashes`) | ____ | ____ |
| b10 | Phone set to 48 kHz (Android dev option): refused (AVDTP 0x29), no stream, no crash. Note what the phone does | n/a | ____ |
| b11 | MIDI clash and groove running during playback: `fm1_remote.py stats` shows no late or longest-render regressions against the baseline | ____ | ____ |

How to read the counters:

- `fm1_remote.py stats` after the run. Snapshots come every 5 min, so a 30 min run gives about 6.
- `ovrms` and `und` grow only on events. Note the time of any step.
- A one-off `ovrms` step at stream start only (b3), then flat, passes: it means the source front-loads.
- Steady `ovrms` growth means the source runs fast beyond the ±1200 ppm clamp, or the decode is late on CPU0. Compare
  `ppm` with the clamp, and check the main loop's longest pass in `stats`.
- Steady `und` growth means the decode or link layer is starving the ring. Check the radio's log for link
  supervision events.

## 3. (c) Deferred: the CPU2 → ring barrier check

**Status: not applicable to this build.** Here CPU0 decodes (`APP_BT_SBC_CPU2` and `APP_BT_RESAMPLE_CPU2` are off,
and `cpu2`, built since the dual-core stage, runs the echo and spring only: `sc_btin_feed` is bound to CPU0). The ring has one writer, the Bluetooth foreground on CPU0, on the same core as the render.

Run this check the first time a build moves the SBC decode or `sc_btin_feed` onto CPU2. Until it passes, CPU0 keeps
the writing.

| # | Check | Result |
|---|---|---|
| c0 | Confirm this build: CPU2 runs only `sc_engine_fx_job` and `sc_btin_owner` = 0. If CPU2 decodes or writes the ring, run c1–c5 | ____ |
| c1 | Build with CPU2 writing the ring (`sc_btin_feed` owner 1, `sc_btin_owner` = 1) | deferred |
| c2 | 30 min stream as in §2: zero `ovrms`/`und` growth, and no garbled audio. Torn frames from a missing fence sound like short buzzes, not dropouts | deferred |
| c3 | Stress: CC 107/116 sweeps and a full clash round during playback, 10 min | deferred |
| c4 | Force FALLBACK mid-stream: CPU2's decode job stops before CPU0 takes over; the ring keeps one writer; no crash | deferred |
| c5 | If c2 or c3 shows corruption: replace `sc_btin`'s compiler barrier with a real fence or uncached index access, and re-run | deferred |

## 3b. AVRCP transport (receiver 93DDA098 or later)

On the main page, with the phone connected over A2DP:

After the run, `fm1_remote.py log` should show `N AVRCP in accepted` or `out accepted`, then `ready mtu`. Then, for
each tap, a `tx press` / `tx release` pair and two `rsp 09 7Cxx` lines. N is a rolling digit that keeps base's log
from folding lines with the same first 5 characters into one. The log keeps only its last 32 lines (about 7 taps). A `drop no channel` means the channel never opened. A `rsp` other than 09 means
iOS refused the command.

| # | Check | iOS | Android |
|---|---|---|---|
| r1 | Streaming: tap PLAY → screen "BT PAUSE", the phone pauses (the ring fades with no click). Log: `N AVRCP tx press 46`, `tx release C6`, `rsp 09 7C46`, `rsp 09 7CC6` | **PASS** (Apple Music, 225,184 B) | ____ |
| r2 | Right after r1: tap PLAY → "BT PLAY", the phone resumes. Log: `tx press 44` / `tx release C4`, `rsp 09 7C44` | **PASS** (Apple Music, 225,184 B) | ____ |
| r3 | Pause on the phone itself, wait 5 s, then tap PLAY → it resumes (the turn followed the stream). A long hold acts as a tap, with no STOP | **PASS** (Apple Music, 225,184 B) | ____ |
| r4 | Rapid taps (5 in 1 s): no stuck state; the phone ends in the state of the last tap. The UI follows AVDTP, not the taps | ____ | ____ |
| r5 | Clash page: PLAY is still GO; the phone's transport is not touched | ____ | ____ |
| r6 | No phone connected: PLAY just says its name | ____ | ____ |
| r7 | `stats` after r1–r6: `lost 0`, no crash | ____ | ____ |

## 4. Record

- Add the hardware results to docs/BUDGETS.md under the rx build id, as done for 3cc7a6b.
- Then update the "Hardware checks required after flashing" list in docs/BT_SBC_LIFT.md.

## Results so far (2026-12-19)

- **BEFORE (78EEEF0F):** the Mac as peripheral and the iPhone (MidiFlow) as central both connect, and the power-cycle
  checks were noted. Simultaneous Mac + controller is out of scope: the stack holds one BLE link at a time.
- **AFTER, smoke test (6AA50308):**
  - iPhone A2DP SBC streams, mixes with the synth, survives a walk-away, and reconnects after a power cycle.
  - BLE MIDI (MidiFlow) works alongside the stream (a7).
- **530C91F1, 15 min steady:** `ovrms 0`, `und 4`, `lost 0`, trim −349 ppm. The walk-away accounts for all the
  drops (`ovrms 1262`, `lost 120`, `und 93`). Details: docs/BUDGETS.md.
- **6A7FAA02 (32 KiB ring), 35 min steady iPhone run: PASS.**
  - crashes 0, `ovrms 0`, `lost 0`.
  - `und 0` through 0:25, then 1 at 0:30 and 1 at 0:35.
  - `bt 19`: trim −371..−451 ppm (−407 at 0:35), drifting slowly, inside the ±1200 clamp.
  - late 2, maxus 1,331 µs.
  - b4 and b6 pass; b5 is nearly flat (2 events in 35 min, against 4 in 15 min at 16 KiB).
- **Walk-away, pause/resume, power cycle, reconnect: PASS (b8, b9 by ear).** No crashes, and ACL / LMP / encryption
  came back each time.
  - After the reboot, `stats` still showed the earlier session's entries. That is expected: the first periodic
    snapshot comes 5 min after boot.
- **Android rows (Android b1–b11, and b10 at 48 kHz): N/A.** There is no Android hardware on the bench. They stay
  open, and so does the question of whose clock the trim reflects.
- **Open follow-ups:**
  - The 25–43 ms main-loop pass. It accounts for the residual underruns.
  - Narrowing `-fwrapv` to the SBC / receiver files.
  - §3, the CPU2 barrier check: deferred.
- **AVRCP baseline: image 225,184 B, package c0866bf3607b** (FM1B_BUILD shows 2D1B3740; the id does not follow edits
  outside git). iPhone + Apple Music: r1–r3 pass.
  - The log: `in accepted`, then `ready mtu 02A0`.
  - PAUSE (46/C6) and PLAY (44/C4) press/release pairs alternate, labels 0–7, and every one is answered `rsp 09`.
  - No crashes. r4–r7 and the Android column are still open.

## Open items (as of the AVRCP baseline)

- **§3b r4–r7:** rapid taps, the clash page, no phone connected, stats after the taps. Open.
- **Android column (§2 b1–b11, b10 at 48 kHz, §3b):** N/A for now, there is no Android hardware on the bench. Open,
  and so is whose clock the ≈ −350..−450 ppm trim reflects.
- **The 25–43 ms main-loop pass:** it accounts for the residual underruns. Look at dbgstats `pstage` for which stage
  it ends in. Open.
- **NEXT: the occasional underrun (pre-existing, not the Clash stage view's).** 6A7FAA02, long before the stage view,
  had 2 in 35 min. On 68423F61 (2026-12-20/21, one continuous mix, docs/BUDGETS.md "the Clash stage view") six 5 min
  blocks gave ovrms / und / lost 0 / 1 / 0 in block 4 (stage view on) and 0 / 1 / 0 in block 5 (stage view off), and
  0 / 0 / 0 in the rest. No audio dropouts, no lost packets. The longest main-loop pass in those blocks was 31.7 and
  35.1 ms, and clean blocks had up to 40.7 ms, so the pass alone may not explain it: log the ring's lowest fill and
  the time of each underrun. Also open: a burst of 73 / 2 / 3 once, with a looped song (its restart is a guess).
- **`-fwrapv`:** it is on every o2 unit of the receiver build. Narrow it to the SBC / receiver files if timing or
  tests shift. Open.
- **§3 (c) the CPU2 → ring barrier:** deferred until a build decodes on CPU2. Open.

Staged artifacts (`.staging/`, git-ignored, kept locally):
- `avrcp_baseline_c0866bf3607b.fwsc`: the AVRCP baseline package (image 225,184 B).
- `avrcp_baseline_c0866bf3607b.elf`: its ELF, for `fm1_remote.py crashes --elf`.
That image reports FM1B_BUILD 2D1B3740 (built before this commit); a rebuild from the commit gets a new id.

