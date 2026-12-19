# SOUNDCLASH releases

## v0.1 (2026-12-19)

First tagged release, from 3df9ab6 (crash history + debug stats on, 5-minute stats snapshots from app_init).

- **Build verified on device:** AD0A6A58, the local dev build, package identity FM-1_2400 (`tools/check_identity.py`
  passes). The packages `.github/workflows/release.yml` builds from this tag are release builds of the same source,
  identity FM-1_24000100; they are not the binary that was soaked.
- **Budgets:** measured against the FM-1 device build and within every cap; see [BUDGETS.md](BUDGETS.md)
  (flash image 243,228 B of 581 KB; RAM 81,652 of 98,304 B, Soundclash 5,094 B; pool 196,696 of 344,064 B,
  Soundclash 98,304 B; `.ram_text` 7,604 of 32,768 B).
- **Device verification:** 45-minute soak of AD0A6A58, with MIDI and audio checked.
- **Host tests:** `./tests/run_tests.sh` exits 0, 296 ok.
- **Upstream note:** a post went upstream about the `no task sys_timer` message. No `platform/*.patch` workaround
  and no change to `base/` or `base/bsp/`.
