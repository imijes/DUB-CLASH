# SOUNDCLASH releases

## v0.1 (2026-12-19)

First tagged release, from 3df9ab6 (crash history + debug stats on, 5-minute stats snapshots from app_init).

- **Build:** AD0A6A58, package identity FM-1_2400 (dev identity; `tools/check_identity.py` passes). Release
  packages built by `.github/workflows/release.yml` from this tag carry FM-1_24000100.
- **Budgets:** measured against the FM-1 device build and within every cap; see [BUDGETS.md](BUDGETS.md)
  (flash image 243,228 B of 581 KB; RAM 81,652 of 98,304 B, Soundclash 5,094 B; pool 196,696 of 344,064 B,
  Soundclash 98,304 B; `.ram_text` 7,604 of 32,768 B).
- **Device verification:** 45-minute soak on hardware with MIDI in/out and audio output checked.
- **Host tests:** `./tests/run_tests.sh` exits 0, 296 ok.
- **Upstream note:** the `no task sys_timer` message seen on device comes from the base firmware, not Soundclash;
  it was reported upstream. No `platform/*.patch` workaround and no change to `base/` or `base/bsp/`.
