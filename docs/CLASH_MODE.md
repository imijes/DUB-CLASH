# Clash mode v1

Branch `clash-mode-v1` (from `a2dp-sink-sbc` bf1f298). Local only, not pushed.

## Clock audit (before v1)

| Path | What reached the engine |
|---|---|
| INT | `sc_clock_advance` by samples, at a fixed 120 BPM set at boot. This was the only thing that moved `clock.tick`. |
| USB / TRS / BLE `F8` | `midi_in` → `sc_midi_ingress` → the engine queue, where `dispatch` dropped it (GLOBAL, not a CC). |
| `FA` / `FB` / `FC` | Filtered out in `app.c midi_in`. |
| `plat_midi_in_t24` stamps | Not used. Events are stamped with the engine tick at ingress. |

The clash, the groove, the section cues and the event queue all run on `e->clock.tick`. A volley boundary is a
tick count, so it follows whatever drives the tick. The only missing piece was a source other than samples.

## What v1 adds

- **`engine/clocksrc.[ch]`: the clock-source seam.**
  - INT is the default. You pick the source explicitly with CC 117 on the one-shot channel: 0–31 INT, 32–63 USB,
    64–95 TRS, 96–127 BLE.
  - **External source:** each `F8` from the chosen port is one tick (MIDI's 24 PPQN = `SC_PPQN`).
    - Start lands on a bar line. Stop holds the clock. Continue runs it on.
    - A sender with no transport runs the clock on its ticks alone.
    - Clock and transport from other ports are counted (`ignored`) and dropped.
    - If the source goes quiet for 0.5 s, the clock holds (counted once in `lost`). The engine never switches
      source by itself.
  - **The tempo seam:** `SC_EV_TEMPO` → `sc_clocksrc_tempo` sets the INT tempo, clamped to 20–300 BPM. A later spike
    can post it from BPM detection on BT or USB audio in. Nothing posts it yet.
- **`engine/clash.[ch]`: `cfg.chain` (Clash mode).**
  - On by default on the device. CC 118 turns it off or on, between clashes only.
  - Volleys of 16 bars run back to back with the sides alternating, 4 volleys by default.
  - JUDGE comes once after the last volley, and that one verdict ends the clash.
  - The arm and a pull-up's restart land on bar lines, so every boundary is a multiple of 96 ticks.
  - The clash page's PLAY is still GO.
- **`engine/crate.[ch]`: crate pulls.**
  - The crate holds the bank's loop entries (64 at most) in a Fisher-Yates deal driven by xorshift32.
  - No riddim repeats until the crate is exhausted. Then it reshuffles, and never opens a deal with the riddim that
    closed the last one.
  - The engine pulls before each fresh volley start, so the repeat tracking sees the pulled riddim.
  - Each GO reseeds with `crate_seed + starts × φ`. Host tests set the seed with `sc_engine_crate_seed`.
- **The Bluetooth tune (engine.c `tune_block`, once a block, counters and ramps only).**
  - **BT:** at GO, a stream that has run clean for 0.5 s becomes the volley's tune. The riddim and the groove stay off.
  - **Fallback to SYNTH:** if the stream is starved for 250 ms (a pause, a drop or an underrun), the synth groove
    comes in on the next beat. The stream is held silent (`sc_btin_duck` 2, a 4096-sample fade).
  - **Hand-back:** after the stream has run clean for 0.5 s, it takes the tune back on the next bar line. The groove
    fades out and the stream fades in. A drop before that bar line cancels the hand-back.
  - **BANK:** the v0.2 riddim and groove, used when there is no stream at GO and outside a clash.
  - AVRCP is untouched. Neither the clash nor the fallback sends an op, and the main page's turn latch only follows
    the phone.

## Tests (`./tests/run_tests.sh`, green)

| Test | What it covers |
|---|---|
| `test_engine`: `test_clocksrc` | INT, the port filter, Start on a bar line, Stop/Continue, quiet, tempo within 1 %, the seam. |
| `test_engine`: `test_clash_mode` | Bar-line arm, 16-bar boundaries, alternation, pull-up, the one verdict, USB ticks driving the volleys and BLE's ignored, Stop holding. |
| `test_engine`: `test_crate` | No repeats within a deal, exhaustion and reshuffle across 50 deals, determinism, the engine pull. |
| `test_engine`: `test_tune` | The grace window, fallback on the beat, the hold, a clean audible fallback, a cancelled hand-back, the bar-line hand-back, BANK after the clash. |
| `app/tests/clashmode.txt` | The same flow on the clash page with the paced tone, and CC 117 holding a volley. |
| `app/tests/btrx.txt` (rx) | Clash page PLAY is GO with `bt_ops` unchanged, a fallback sends no AVRCP, and the main-page turn is intact afterwards. |
| `clash.txt` / `basic.txt` | `clash.txt` turns Clash mode off (CC 118 0) to keep v0.2's per-round flow. `basic.txt` waits for the bar-line arm and restart. |
| Render-path `nm` check | Now also covers `clocksrc.o` and `crate.o`. |

## Size (pi32v2)

| Build | Image | Δ | .data+.bss | Δ | Pool |
|---|---|---|---|---|---|
| rx (vs AVRCP baseline 225,184 B) | 227,100 B | +1,916 B | 49,548 B | +160 B | 220,952 B (unchanged) |
| plain (vs 185,100 B) | 187,012 B | +1,912 B | 41,960 B | +144 B | 204,888 B (unchanged) |

Pool caps are unchanged (160/160 KiB). The rx image is staged at `.staging/clash_v1_10ab8695c5fd.{fwsc,elf}`, build
432E844A (uncommitted tree). The rollback image is `.staging/avrcp_baseline_c0866bf3607b.*`.

## Hardware checks

Run on f24a400 (staged 432E844A / `.staging/clash_v1_10ab8695c5fd.*`) with an iPhone playing Apple Music.

| Check | What it tests | Result |
|---|---|---|
| c1 | iPhone streaming → clash page → PLAY (GO). The volley plays the stream, and the phone's state doesn't change. | **PASS** |
| c2 | Pause on the phone mid-volley. The synth comes in on a beat with no click. Resume on the phone: the stream is back at the next bar line. | **PASS** (the synth came in on pause, the iPhone took it back on resume, no AVRCP track skip) |
| c3 | Walk away until the link drops. The fallback carries the volley. The link comes back: the stream is handed back at a bar line. | **PASS**, real walk-away run on e14839a (same code as f24a400), fresh install. The clash was started with the iPhone streaming, then a walk across the house and back. All 4 volleys completed; A was chosen as winner, then exit to the main page and pause on the iPhone. |
| c4 | An external MIDI clock picked with CC 117. Volleys follow its Start, Stop and ticks, and the other ports' clock is ignored. | **PASS** with BLE: the Mac over BLE MIDI as the clock, USB as the other port. TRS was not exercised. Details below. |
| c5 | Back on the main page, PLAY toggles the phone as before (r1–r3 behaviour). | **PASS** (main-page PLAY still paused and resumed Apple Music after the clash) |

Telemetry after the run, before → after:

| Field | Value |
|---|---|
| crashes | none |
| late | 3 |
| maxus | 1338 → 2360 |
| bt ovrms | 0 |
| bt lost | 0 |
| bt und | 0 → 3 |
| bt ppm | 373 → 422 |
| BT clk | 2974, gap 27..55, z 0, late 82/42 |

c3 walk-away run, after it:

| Field | Value |
|---|---|
| crashes | 0 |
| boots | 8 |
| late | 4 |
| maxus | 2401 |
| gap | 112 |
| lock | 1 |
| pass | 35916 |
| bt | 27 (connected, SBC, quiet, trim negative → ppm −289) |
| bt ovrms | 325 |
| bt und | 26 |
| bt lost | 68 |
| AVRCP at the end | 46/C6 press / release, rsp 09 |

The ovrms, und and lost counts are the walk-away's drop and recovery window, as on 530C91F1. No crash.

### c4 run (2026-12-19, e14839a, fresh boot, Mac over BLE MIDI)

A script sent clock and CCs to `FM-1 6A48 Bluetooth`. It read the clash page and pressed buttons over USB with
`fm1_remote screen` / `tap`, and used USB as the "other port". With an external source the clock holds between
bursts, so each screen read is exact (BAR n/16, ROUND n/4).

| Step | Result |
|---|---|
| CC 117 = 127 (BLE), clash page PLAY | ARMING: GO works |
| 5 s with no BLE ticks | Still ARMING. The clock holds; no switch to INT. |
| USB Start + 200 USB F8 | Still ARMING: port isolation |
| BLE Start + 95 F8 | Still ARMING |
| The 96th F8 | ROUND 1/4 BAR 1/16. Start landed on a bar line; the volley is due at 96. |
| +384 F8 | BAR 5/16 |
| +192 USB F8 while BLE runs | BAR 5/16: isolation |
| BLE Stop + 192 F8 | BAR 5/16: Stop hold |
| BLE Continue + 96 F8 | BAR 6/16 |
| 10 s quiet | BAR 6/16. Quiet-hold; no switch to INT (INT would have run about 5 bars). |
| +96 F8 | BAR 7/16: still BLE |
| From a volley's bar 1: 1,535 F8 at 100 Hz, then +1 | ROUND 1 BAR 16/16, then ROUND 2/4 SIDE B BAR 1/16. The boundary falls on the exact tick. |
| The same at 150 Hz (375 BPM, 12.6 s sustained) | ROUND 2 BAR 16/16, then ROUND 3/4 SIDE A BAR 1/16 |
| 192-tick bursts from a bar start at 48 / 100 / 150 / 200 Hz | +2 bars exactly each time. A single lost tick would show the bar before. |
| CC 117 = 0 (INT) | It runs by itself again (ROUND 2 BAR 2 after 4.5 s) |
| HOME held | READY IDLE; back to the main page |

**Zero BLE clock ticks were lost at up to 200 Hz.** One first-run check looked like tick loss. It was the script's
count: it sent 9×96−1 ticks where 10×96−1 were needed, and the device's BAR 15 matched what was actually sent.

**Script quirk (tool side, not firmware):** a `fm1_remote screen` read straight after a `tap SEQ` can come back
stale. Retry loops then toggled the page twice, and PLAY landed on the main page. With no source connected it only
named itself, and no AVRCP was sent.

Stats after the run (3/3, up 0:10, this boot):

| Field | Value |
|---|---|
| boots | 1 |
| crashes | 0 |
| late | 0 |
| maxus | 1961 → 2596 |
| gap | 188 → 2005 |
| lock | 4 |
| pass | 24737 → 26497 |
| stk main / irq | 22332 / 6812 |
| app bt | 12 (pairing + quiet, no A2DP source) |
| ovrms / und / lost | 0 / 0 / 0 |

Crashes: none saved. Log: no crash recorded. BT ll 114, BT clk 13151, gap 5..29, z 0, late 65/24.

Stat 1/3 is the c3 walk-away snapshot, kept because the stats were not cleared.

**The `gap` 188 → 2005 jump is the stats subsystem's own flash write, not BLE MIDI or USB polling.** Confirmed
2026-12-19/20.

What `gap` is (`base/device/dbgstats.c`, `main_fm1.c`):
- In the record it is `gap_us`: the longest gap between 10 kHz TIMER5 ticks, in µs.
- It is a running maximum since boot or since the last `log` readout, which reads and clears it together with
  `late` (TIMER5 gaps over 300 µs), `lock` and the gap's pc. A stats clear does not reset it.
- `log:` prints the same counter in hex, with `pc`: the code the late tick interrupted.
- `maxus` is not cleared by the log readout. It stays sticky since boot (2596 throughout).
- `pass` and `prog` are since the previous record.
- Each 5-minute record is written by `ds_prog` → `fl_write`, a page program with interrupts held off for about 2 ms.
- A record captures its maxima before its own write, and `ds_prog_us` is reset right after it, so `prog` always
  reads 0.
- So the first record after boot or after a `log` read shows a clean gap. The next one carries the previous record's
  write. In c4, record 2 (0:05) read 188, and its write then showed in record 3 (0:10) as 2005.

The A/B/C check: each leg spanned one record, cleared first (`stats --clear`, then `log`).

| Leg | Record `gap` | `log` right after the record write | pc | `late` | `pass` µs | app bt / ovrms / und / lost / ppm |
|---|---|---|---|---|---|---|
| A: idle, INT | 151 | 2023 µs, t5 late 2 | `fl_write` | 0 | 18075 | 12 / 0 / 0 / 0 / 0 |
| B: BLE F8 bursts 100/150/200 Hz, no USB | 155 | 1963 µs, t5 late 2 | `fl_write` | 0 | 21602 | 12 / 0 / 0 / 0 / 0 |
| C: USB screen polling only (113) | 154 | 2029 µs, t5 late 2 | `fl_write` | 0 | 25795 | 12 / 0 / 0 / 0 / 0 |

- Leg B's 19,008 F8 were all counted on the device (`BT clk 19008`, gap 5..25 ms): no loss.
- Effect: the debug-stats build only (`debug_stats`), once per 5 minutes. Audio `late` stayed 0 throughout.
- This is base/ behaviour. Nothing to change on this branch, and nothing goes in platform/.

The und 0 → 3 and the higher maxus fit the open 25–43 ms main-loop-pass item. They are not new failures.

## Open items (carried, still open)

- r4–r7 in BT_RX_CHECKLIST §3b. Android rows N/A.
- The 25–43 ms main-loop pass.
- `-fwrapv` scoping.
- The CPU2 → ring barrier check.
- New: external ticks are applied once per 32-sample block (≤ 0.73 ms). BLE clock rides `ble_midi_time` bunching,
  and `plat_midi_in_t24` stamps are still unused.
- New: no UI yet for CC 117 / CC 118, and the crate seed has no per-boot entropy, so each boot deals the same
  sequence across GOs.

# Clash mode v2 (branch clash-mode-v2)

## Slice 2: re-pull bindings, receiver-sim NEXT path, AVRCP CT audit

**Bindings.** `SC_CLASH_REPULL` gets two inputs. Both go through `clash_cmd` and the slice-1 handoff gate. The
reload, fade, mid-volley and source guards are unchanged.
- MIDI: **CC 119** on the one-shot track's channel (the last undefined CC). A press (>= 64) is a re-pull; a release
  does nothing.
- Clash page: **ARP** (`SC_HUD_REPULL`, label `ARP NXT`). It is lit in JUDGE and DONE, the between-volley states.
  Pressing it in any other state is refused by the gate and counted. That takes the grid's last cell, so the
  `SEQ EXIT` hint moves to the right of the title, drawn only when it fits.

**Tests.** `test_engine.c` adds 7 checks: CC 119 press and release, the HUD event and when ARP is lit, and a
mid-volley CC 119 refused. `btrx.txt` (receiver host sim) covers `bt_handoff_sync`, the main loop's NEXT send:
- a send with the link up (0x4B queued);
- a drop with the AVRCP queue full (`btrx 1 1 1`, the stand-in now honours the CT room check);
- a drop with no link;
- no late retry once room or the link comes back;
- the ARP send;
- ARP and CC 119 refused mid-volley.

**Size** (receiver build vs `clash_v1_10ab8695c5fd.elf`): .text +772 B (slice 1 was +648 B, so this slice adds
+124 B) and .bss +64 B (all from slice 1). .data, .ram_text and .pool are unchanged.

### Audit: outgoing AVRCP CT, BACK / REWIND / FAST FORWARD (nothing implemented)

Current CT (`platform/receiver/bt_receiver_avrcp.c`):
- The allowlist is 0x44 PLAY, 0x45 STOP, 0x46 PAUSE and 0x4B FORWARD. **BACKWARD 0x4C, REWIND 0x48 and FAST FORWARD
  0x49 are refused** (transport returns 0).
- Each op goes out as press then release in the same `bra_poll` pass. There is **no hold**.
- A repeat of the newest queued op is coalesced. The ring holds 4 entries. An op not sent within 1 s is dropped as
  stale.

What each would need:
- **BACK (0x4C):** the same shape as NEXT. Add it to the allowlist and use the same gate (between volleys,
  source BT). Note that on most sources BACK restarts the current track if it is a few seconds in, and only skips
  back after that. A crate "previous" needs either two BACKs or tolerance of the restart. This is a one-line CT
  change plus a gate; it is low risk.
- **REWIND / FF (0x48 / 0x49) as holds:** these need a press/release state machine, not a queued tap. The open
  points:
  - *Repeat while held.* A TG ends a held op if no repeat press arrives within its hold timeout. The AVRCP spec
    puts this at about 2 s; check the exact figure in AVRCP 1.6 §4.6.1 before implementing. The CT has to resend
    the press (state 0) well inside that window, and send exactly one release.
  - *Releases are never dropped or coalesced.* They bypass the 1 s stale drop. On link loss, the TG times out on
    its own.
  - *Hold length in ticks.* The engine publishes a hold request (op plus start tick, one 32-bit store, as with
    `handoff.req`). The main loop releases after N engine ticks of the active clock (INT, or the external MIDI
    clock via `clocksrc`), so the scrub stays tied to bars and beats.
  - *Freewheel and stop fallback.* An external clock that stops (`running` = 0) or goes quiet (`quiet`) holds the
    engine clock (clocksrc.h), so the tick count stops. The main loop needs a wall-clock cap, for example 2 bars at
    the last measured tempo or a fixed ms ceiling, that forces the release. A MIDI Stop, a clash ABORT, or the
    source leaving BT also release at once.
  - *Gating.* Only between volleys or in DONE, never in a RELOAD (the clash's own pull-up owns "rewind"
    musically).
- **A2DP while scrubbing (notes only, no routing yet):**
  - Sources differ. iOS usually keeps streaming scrubbed audio; others suspend. Either way the existing 250 ms grace
    and fallback must not be retimed by this.
  - The scrubbed audio should sit under `btin` duck (the existing `sc_btin_duck` ceiling or a deeper ramp) for the
    hold plus about 1 beat.
  - After the release, the hand-back follows the v1 rules: clean for 0.5 s, then the next bar line.
  - SFX and routing are left to a later slice.

## Slice 3 (Path A): BACK and the clock-gated REWIND hold

**What.** Two clash commands, gated in the engine (`engine/scrub.h`, sc_scrub). They reuse handoff.h's gate with
"between volleys" as the boundary, but keep their own counters, so NEXT's turn-handoff gating is unchanged:
- `SC_CLASH_BACK` (9): a tap, AVRCP BACKWARD 0x4C. Like NEXT, it is dropped and counted when there is no link or the
  queue is full.
- `SC_CLASH_REWIND` (10, d2 beats: 0 means 2, max 8): a hold, AVRCP REWIND 0x48.
- Both are refused mid-volley, in a reload (pull-up), during a fade, or when the source is not BT.
- A clash ABORT, a volley START, and a MIDI Stop on the chosen clock port each bump `scrub.cancel`.
- There are no MIDI/UI bindings yet (all CCs 102..119 are taken). The host sim posts them with `clash CMD ARG`.

**The hold** (main loop, `sc_hold` in app.c `bt_scrub_sync`):
- One press. A refresh each 1 s (`SC_SCRUB_REFRESH_MS`), never one per tick.
- Exactly one release, on the first of: the tick count on the engine clock (INT or external), a cancel, the link
  going down or USB audio in taking over, or a wall-clock cap. The cap is twice the hold at the current tempo plus
  250 ms, at most 6 s; it covers an external clock that stopped or went quiet.
- A stream that suspends while scrubbed does not end the hold, because some sources suspend during REWIND.
- A second request while a hold runs, or a request in the same pass as a cancel, is ignored and counted (`busy`).

**CT** (`bt_receiver_avrcp.c`, 0001 patch):
- 0x4C joins the tap allowlist.
- New `plat_bt_receiver_hold(op, press)`, REWIND only:
  - A press goes through the 4-entry ring alone (0x48 in the ring is always a press with no release), and the
    ring's drops apply to it.
  - The release is latched in `bra.rel`, apart from the ring. It is never dropped for room or age. It is sent after
    the ring's presses ahead of it, and forgotten with no link, in which case the phone times the hold out.
  - A press while a release waits is refused.

**Hooks (stubs, no audio change):**
- `scrub.sfx` counts the record-rewind SFX cue.
- `scrub.duck` is the A2DP duck window: from the press through 1 beat after the release, counted in ticks, or in
  wall time if the clock is frozen. The main loop publishes it; the render does not read it yet. The v1 250 ms
  grace, the fallback and the btin ramps are untouched.

**Tests.**
- `test_engine.c` adds 27 scrub checks: the hold state machine, the gate, the cancels, and a Stop from another port.
- `btrx.txt` adds: BACK sent and dropped; REWIND press, refresh and tick release, with the release still sent while
  the queue is full; a refused press; busy; link loss; GO cancels; mid-volley and reload refusals; and the
  wall-clock cap on a frozen external clock.

**Size** (receiver build vs `clash_v1_10ab8695c5fd.elf`):

| Section | vs v1 | This slice |
| --- | --- | --- |
| .text | +1792 B | +1020 B |
| .bss | +208 B | +144 B |
| .data, .ram_text, .pool | unchanged | unchanged |

**Deferred:**
- Bindings and HUD.
- FAST FORWARD 0x49.
- Baking the SFX and playing it.
- The render reading `scrub.duck`.
- Hardware checks: the TG's hold timeout on iOS, and BACK's restart-vs-previous behaviour.
