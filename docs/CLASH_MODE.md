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
- **`engine/crate.[ch]`: crate pulls.** (Removed in v2-slim, with the bank: see docs/BUDGETS.md.)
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
- There are no MIDI/UI bindings yet (CCs 102..119 are taken; 104, once STAMP, is now END at CONTINUE?). The host sim posts them with `clash CMD ARG`.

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

### Slice 3 hardware log (template, to fill in)

**Image.** Receiver build `tools/rx_build.sh` at 6b30a84: `build/rx/app/build/dubclash.fwsc` (616,895 B, sha256
c73aa93a7866b3df…), build id **2C7DA461**, identity FM-1_2400. Source: iOS phone `____`, iOS `____`. Date `____`.

**Before each check:** `stats --clear`, then `log`. Note `maxus`, `late`, `gap`, and app bt / ovrms / und / lost / ppm.

**Precondition for checks 2 and 3:** BACK (9) and REWIND (10) have no MIDI or page binding on the device yet. The
`clash CMD ARG` command exists in the host simulator only. A temporary test binding is needed before they can be
driven on hardware.

| # | Check | Steps | Expect | Result / notes |
|---|---|---|---|---|
| 1 | NEXT handoff skip-gap vs 250 ms grace | Clash mode, stream as the tune, chained volleys. At each boundary watch the NEXT (`BT AVRCP tx press 4B`) and the stream's resume. Also ARP NXT in JUDGE. | The skip gap is under 250 ms, so no synth fallback at the boundary (`tune_falls` unchanged). If it falls back, note the gap and whether the hand-back lands on the next bar. | gap ms: `__` / falls: `__` |
| 2 | BACK (9): restart or previous | Between volleys: BACK under 3 s into a track, then again more than 3 s in. Then twice in a row. | A `tx press 4C` + release each time. Record what iOS does: restart vs previous; whether two BACKs reach the previous track. | <3 s: `__` / >3 s: `__` / x2: `__` |
| 3a | REWIND (10) tick-hold | Between volleys, 120 BPM INT: REWIND 4 beats (2 s). Repeat on an external clock (CC 117). | `tx press 48`, a press again about every 1 s, then one `tx hold release C8` at about 2 s. The phone scrubs and then stops. | scrub ms: `__` / presses: `__` |
| 3b | REWIND, quiet clock / Stop | An external clock with no ticks: REWIND 2 beats. Again with a MIDI Stop mid-hold. | A quiet clock releases at the cap, about 2.25 s. A Stop releases at once. Either way the phone stops scrubbing. | cap ms: `__` / Stop: `__` |
| 3c | REWIND, disconnect mid-hold | REWIND 8 beats, then turn the phone's BT off at about 1 s. Reconnect. | `rel lost` in the log, and no release sent on the new link. The duck flag clears 1 beat later. After reconnecting, the phone does not scrub. | iOS state after: `__` |
| 4 | ARP NXT, SEQ EXIT | The clash page in IDLE, ARMED, PLAYING, RELOAD, JUDGE, DONE. | ARP NXT is lit only in JUDGE and DONE. SEQ EXIT sits right of the title and is not drawn when it would not fit. | `__` |

**Debug-stats and flash-write gaps seen during the run** (the 5-minute stats record's own `fl_write` is about 2 ms,
known):

| When | Record `gap` | `log` after the record | pc | `late` | Notes |
|---|---|---|---|---|---|
| `__` | `__` | `__` | `__` | `__` | `__` |

#### Slice 3 hardware run, 2026-12-20 (results)

**Setup.**
- Image: build **AF5E25C5**, sha256 `9c5ba0b50bcea38b0ce1807856df15bb0fc919c8257c4daae93af7e8869ba291`. This is
  6b30a84 plus the temporary CC 119 test binding, uncommitted.
- Drive: iPhone source over A2DP/AVRCP. Driven from the Mac with `fm1_remote.py` over USB. CCs and clock went over
  BLE MIDI on channel 10. MASTER was pinned at 4096 for the captures, then given back to the pot.
- Audio: the FM-1's USB audio, recorded through CoreAudio (`carec`). Gaps were measured on that recording.
- A first pass was thrown out because the device was being handled during it. The run below starts from a clean
  IDLE, with stats and crashes cleared at 11:01:20.

**Log limit.** The radio log stops printing AVRCP lines after 48 per link (`bra_note`). It stopped partway through
the run, so the 0x4C and 0x48 sends are timed from the audio capture, not the log.

| # | Result |
|---|---|
| 1 | **Fails the 250 ms budget.** Chained-boundary NEXTs were accepted (`rsp 09 7C4B`). The iOS skip gap was digital silence of **451, 1237 and 464 ms** at three boundaries. A JUDGE re-pull gave 232 + 100 ms; a DONE re-pull gave about 350 ms near-silent. No synth fallback was heard inside even the 1237 ms gap, although grace plus the next beat is at most 750 ms. `und` rose by 5 over the run. **Open:** does iOS send silent frames (no starvation, so no fallback), or did the fallback not fire? Read `tune_falls` on the device next time. |
| 2 | BACK at about 9.2 s into a track **restarts it**: after the BACK, the audio matches that track's start (corr 0.99, start offset 0.03 s). A second BACK about 1.6 s later **moves to another track**, the previous one (corr under 0.2 against the restarted track and against the earlier track's middle). Each BACK left about 70–500 ms of silence. |
| 3a | REWIND 4 beats, INT clock at 120 BPM: silence marks at press +0, **+0.99 s (the refresh)** and **+1.98 s (the release)**, so 4 beats = 2.0 s. iOS scrubbed audibly: the audio during the hold matched earlier material. After the release, playback picked up at **about 4.7 s of track earlier** than straight play would have reached (corr 1.00). |
| 3b | External BLE clock at 120 BPM (CC 117 = 0x60, FA + F8 at 48 Hz): REWIND 2 beats with a MIDI Stop at +0.40 s. The release came at **+0.41 s**, so Stop releases at once (the tick target was 1.0 s). Chosen clock with no ticks: refreshes at +0.96 and +1.98 s, released by the **wall-clock cap at +2.24 s** (2 × 1 s + 250 ms). The clock was put back to INT afterwards. |
| 3c | **Passes** (run 11:10:39, DONE). Press at +0; refreshes at +0.96 and +1.96 s (1 s cadence). The iPhone's Bluetooth went off at about +2.35 s, mid-hold. Log: `BT remote detached, reason 19`, then **`0 AVRCP rel lost C8 0001`**: the latched release was dropped with no link, not sent late. On reconnect (`AVRCP ready`) there was **no AVRCP tx at all**: no stale release and no refresh press, so the hold ended at the link loss. iOS paused playback on the disconnect, so the FM-1 input stayed digitally silent after the reconnect; nothing was scrubbing. The duck is a stub and is not visible on hardware; the hold leaves its LINK tail after 1 beat (covered by the host sim). |
| 4 | **Passes** (checked by eye on the device by the user; the screen reader cannot see it). ARP NXT is lit and acts as expected in JUDGE and DONE. SEQ EXIT sits next to the title with no clipping or overlap. The DONE re-pull (CC 119 = 127) skipped the track. |

**Stats** (cleared 11:01:20; crashes: none):

| Record | up | gap µs | late | maxus | pass | bt / ovrms / und / lost / ppm |
|---|---|---|---|---|---|---|
| 1 | 0:10 | **17201** | 2 | 1411 | 37032 | 19 / 0 / 9 / 2 / 457 |
| 2 | 0:15 | 137 | 2 | 1411 | 26947 | 19 / 0 / 14 / 2 / 383 |

- Record 1's 17.2 ms gap follows **Bluetooth link setup**, not `stats --clear`. The log line right after each
  reconnect read gap 0x42F5 (17,141 µs) before the run and 0x4310 (17,168 µs) after the 3c reconnect. The
  device was being handled, with reconnects, inside record 1's window. Probably the link-key store write: check.
- Record 2 covers this run and shows no spike (137).
- ppm of 383–457 is high next to the earlier 0–12. Worth watching.
- The final log: gap 0x7EC (2028 µs, the known stats-record `fl_write`), late 2, `BT clk 308 gap 20..22 late 85/85`
  (the 3b BLE ticks).

## Slice 5: the record-rewind SFX, baked and on at boot (removed in v2-slim: REWIND is silent until the stream backspin)

- **Sample.** The local script `.staging/gen_rewind_sfx.py` (stdlib only, fixed seed, original and procedural;
  CREDITS.md) writes `rewind.wav`: 16 kHz mono 16-bit, 0.4 s (6400 frames), a one-shot. It is a harmonic tone
  run through a speed curve (pulled back, whipped up to 5x, let go) plus needle noise that follows the speed. It
  has a 30 Hz DC block, a 2 ms fade-in and a 20 ms fade-out, both raised-cosine, and both ends at 0. The peak is
  16992 LSB (-5.7 dBFS, above bake_riddims' -6 dBFS warning), the residual DC is 0.31 LSB, and the PCM sha256
  starts `e23eb9fd1dddf429`. The script checks length, peak, DC and zero ends, and exits 1 on any failure.
- **Bake.** `.staging/riddims_rewind/` is a copy of `riddims_test/` (BASS, SKANK, HORN) with `rewind.wav` added
  last in `manifest.json`, so the existing indices stay put. To bake it, run
  `python3 tools/bake_riddims.py .staging/riddims_rewind --out .staging/baked_rewind`, without `--normalize`,
  as `baked_2F08FD8A` was baked. The bank is **100,860 of 131,072 B** (`SC_MC_BANK_BYTES`), leaving 30,212 B,
  and it has 4 samples with `SC_RIDDIM_REWIND 3u`. The first three samples' PCM, rates and flags are
  byte-identical to `baked_2F08FD8A`. To flash it, copy `riddims.inc` and `riddims.h` into `app/engine/`
  (gitignored).
- **Boot (`app.c`).** When the bank's `riddims.h` defines `SC_RIDDIM_REWIND`, `SC_SCRUB_SFX_DEFAULT` takes that
  value; otherwise it is `SC_SCRUB_SFX_NONE`. `engine_init` calls
  `sc_engine_scrub_sfx_slot(SC_SCRUB_SFX_DEFAULT, SC_SCRUB_SFX_VEL)`, which refuses an index the loaded bank
  does not hold. No bank, an older bank or a corrupt bank therefore leaves the slot at NONE, which is slice 4's
  behaviour. The slot lives in RAM only. There is no MIDI binding: CCs 102–119 are all taken. A new host-sim
  key, `sc_scrub_sfx_slot`, reads the slot (255 means none). `btrx.txt` expects 255, because CI has no bank.
- **Tests (`test_engine.c` `test_scrub_sfx`, +12).** They use an in-memory bank laid out like the baked one, so
  neither `.staging/` nor `tests/fixtures/riddims/*` is needed. The checks:
  - The boot rule refuses an index missing from a 3-sample bank and takes index 3 from a 4-sample bank.
  - An accepted REWIND plays slot 3 once, as a one-shot.
  - The peak stays at or under the -6 dB shot bus gain, and the sample ends on its own.
  - The hold's release fires nothing.
  - A REWIND while the SFX still plays retriggers the one voice, through the steal ramp.
  - BACK plays nothing.
  - Swapping in a bank without slot 3 makes later cues count as missed, and they play silence.
- **Verified.** `./tests/run_tests.sh` and `check_identity.py` pass. A host build with the baked bank
  temporarily in `app/engine/` (removed afterwards) reads `sc_bank 0` and `sc_scrub_sfx_slot 3` in both the
  main build and the receiver build.
- **Owed on hardware.** Check the SFX level against the stream's -18 dB scrub duck, check for clicks when a
  REWIND retriggers the SFX, and record the size delta of the receiver build with the baked bank.
