# SOUNDCLASH budgets

Caps live in `app/engine/budgets.h`: a `_Static_assert` per backing store fails the build when its caps sum past
its ceiling. Ceilings come from base/README.md's measurements; every Soundclash cap is a **placeholder** until it
has been measured on an FM-1. Change the header and this page together.

| Store | Device total | Template uses (ble + ble_central) | Soundclash ceiling |
|---|---|---|---|
| Flash (app slot) | 581 KB | 209 KB | 192 KiB for data, rest for code |
| RAM (`.data` / `.bss`) | 96 KB | 73 KB | 16 KiB |
| Pool (big RAM buffers) | 336 KB | 92 KB | 160 KiB |

| Cap | Store | Size | Status |
|---|---|---|---|
| Unioned scratch | RAM | 4 KiB | placeholder |
| Event queues (5 × 64 events: keys, MIDI in, 3 out) | RAM | ~3.8 KiB | derived from `SC_EVQ_*`; size of `sc_event` is checked in a test |
| Engine state and counters | RAM | 2 KiB | placeholder |
| **RAM total** | RAM | ~9.8 of 16 KiB | asserted |
| Dub send | pool | 32 KiB cap, 32 KiB in use | placeholder |
| Overdub ring (clash state staged here, committed at safe boundaries) | pool | 96 KiB cap, 64 KiB in use | placeholder |
| **Pool total** | pool | caps 128 of 160 KiB ceiling; 96 KiB in use (`SC_POOL_IN_USE`) | asserted |
| MC sample bank (`tools/bake_riddims.py --max-bytes`; `engine/bank.c` rejects a bank over it and reads it in place, no pool copy) | flash | 128 KiB | placeholder |
| **Flash data total** | flash | 128 of 192 KiB | asserted |

The 96 KiB in use is app.c's two power-of-two delay lines (32 KiB dub + 64 KiB overdub), a sub-usage of the
128 KiB of caps, which in turn sit under the 160 KiB pool ceiling.

Riddim bank: `app.c` embeds `app/engine/riddims.inc` (baked, git-ignored) when present; without it the bank is
empty and channel-10 one-shots are rejected silently. `app/tests/basic.txt` expects that empty bank
(`expect sc_bank 1`): update it if a real bank is ever committed. Loop-flagged samples loop until their note-off.

WAVE: app.c's setting (sine/triangle) reaches the synth as an `SC_EV_WAVE` event; changes crossfade over
`SC_RAMP_LEN`, and every wave keeps the 4-voice headroom.

Rules:
- No heap, flash/store writes, logging or blocking waits on the audio path or the CPU2 worker; full queues drop
  and count.
- Store writes go through fm1-base's store, outside the audio path, within its `app_end` and store layout.
- Only stable fm1-base and felucca-bsp APIs at the pinned submodule commits: no experimental BSP dependencies.
  Any workaround goes in `platform/*.patch`, never in `base/` or `base/bsp/`.
