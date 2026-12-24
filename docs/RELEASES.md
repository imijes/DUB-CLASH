# DUB CLASH releases

## Unreleased: speech callouts (clash-mode-v2)

- Release images (`./build.sh`, the release workflow) carry no callout words and no audition: every callout is a no-op.
- A receiver image opts in with `RX_SPEECH_HDR=.staging/speech/out/callouts.h tools/rx_build.sh` (a local bake, never
  committed). The CC 43 audition is off unless `RX_SPEECH_AUDITION=1` is given: use that only for QA images.
- Shipping callouts in a release would mean committing the baked words (about 4.6 KB) and is not decided yet.

## v0.1 (2026-12-19)

First tagged release, from 3df9ab6 (crash history + debug stats on, 5-minute stats snapshots from app_init).

- **Build verified on device:** AD0A6A58, the local dev build, package identity FM-1_2400 (`tools/check_identity.py`
  passes). The packages `.github/workflows/release.yml` builds from this tag are release builds of the same source,
  identity FM-1_24000100; they are not the binary that was soaked.
- **Budgets:** measured against the FM-1 device build and within every cap; see [BUDGETS.md](BUDGETS.md)
  (flash image 243,228 B of 581 KB; RAM 81,652 of 98,304 B, DUB CLASH 5,094 B; pool 196,696 of 344,064 B,
  DUB CLASH 98,304 B; `.ram_text` 7,604 of 32,768 B).
- **Device verification:** 45-minute soak of AD0A6A58, with MIDI and audio checked.
- **Host tests:** `./tests/run_tests.sh` exits 0, 296 ok.
- **Upstream note:** a post went upstream about the `no task sys_timer` message. No `platform/*.patch` workaround
  and no change to `base/` or `base/bsp/`.
