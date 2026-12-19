# SOUNDCLASH rules

## 1. Identity & Vertical Slice Order
- Keep identity FM-1_24 and tools/check_identity.py intact; keep ./tests/run_tests.sh green.
- Build backend-first: engine/ + midi/ contracts, deterministic clock/event queue, shared voice bus, and host-sim tests BEFORE porting FM-Dub screen layouts or clash state machines.

## 2. Upstream Patch Discipline (Zero Submodule Edits)
- NEVER modify base/ or base/bsp/ (fm1-base / felucca-bsp, MPL-2.0).
- Put any required platform/BSP workarounds in platform/*.patch with target upstream PR notes and removal conditions; prune patches after syncing upstream.

## 3. Licensing & Local Staging Boundaries
- Keep the core MPL-2.0 clean: NEVER copy GPL-3.0 code from FM-Dub or Felucca into app/.
- Keep untracked UI artwork and offline bitmap/audio scripts in the ignored local staging folder; only commit converted runtime assets that fit budgets.
- Record original authorship/credits in CREDITS.md / fm1.toml.
- The ignored local staging folder is `.staging/` (UI art, raw exports, offline bitmap/audio scripts).

## 4. Audio-First DSP & DRY Engineering
- Audio quality is top priority: headroom, gain staging, anti-click ramps, DC/xrun safety, deterministic fallback.
- NO malloc/heap allocations, flash/store writes, logging, or blocking/mutex waits on the audio render path or CPU2 DSP worker.
- Factor shared math, tables, envelopes, filter/delay taps, event structs, and voice-bus contracts into reusable functions/headers; parameterize rather than duplicating files.
- Keep 64-bit multiplies mixed with 16-bit loads out of hot fixed-point DSP paths.

## 5. Dual-Core, Budgets & Hardware Guards
- Keep CPU2/fm1_cpu1 behind a mockable adapter with explicit fallback/barred handling tested in the host simulator.
- Enforce flash/RAM/pool caps (dub send, overdub ring, MC sample bank, unioned scratch); stage clash persistence in RAM and commit at safe boundaries.
- Guard MIDI routing with source-port filtering and outbound queue room checks; respect app_end / store layout rules.

## 6. Token Efficiency ($20/mo Budget)
- Read only the specific files/line ranges needed; no broad repo sweeps, full-tree dumps, or re-reading unchanged files.
- Prefer small, targeted diffs over rewrites; batch mechanical edits into one turn.
- Keep responses brief: changed file paths, key decisions, and test status.

## 7. Side-Effect & Ambiguity Gates
- Never run git push, tag releases, alter submodules, or run heavy toolchain/network installs without explicit confirmation.
- If a task conflicts with budgets, licensing, or tests, stop and ask a 1–2 line question instead of guessing.
