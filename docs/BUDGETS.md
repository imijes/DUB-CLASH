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
| Event queues (4 × 64 events) | RAM | ~3.1 KiB | derived from `SC_EVQ_*`; size of `sc_event` is checked in a test |
| Engine state and counters | RAM | 2 KiB | placeholder |
| **RAM total** | RAM | ~9.1 of 16 KiB | asserted |
| Dub send | pool | 32 KiB | placeholder |
| Overdub ring (clash state staged here, committed at safe boundaries) | pool | 96 KiB | placeholder |
| **Pool total** | pool | 128 of 160 KiB | asserted |
| MC sample bank (`tools/bake_riddims.py --max-bytes`) | flash | 128 KiB | placeholder |
| **Flash data total** | flash | 128 of 192 KiB | asserted |

Rules:
- No heap, flash/store writes, logging or blocking waits on the audio path or the CPU2 worker; full queues drop
  and count.
- Store writes go through fm1-base's store, outside the audio path, within its `app_end` and store layout.
- Only stable fm1-base and felucca-bsp APIs at the pinned submodule commits: no experimental BSP dependencies.
  Any workaround goes in `platform/*.patch`, never in `base/` or `base/bsp/`.
