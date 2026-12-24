// SPDX-License-Identifier: MPL-2.0
// Memory caps, by backing store (docs/BUDGETS.md). Ceilings come from base/README.md's measurements
// (FM-1: 581 KB flash app slot, 96 KB RAM for .data/.bss, 336 KB pool; the template with ble and
// ble_central uses 209 / 73 / 92 KB). Every SC_* cap below is a PLACEHOLDER until measured on hardware.
#ifndef SC_BUDGETS_H
#define SC_BUDGETS_H

#define SC_KIB(n) ((n) * 1024u)

/* RAM (.data/.bss, static): template leaves about 23 KB; DUB CLASH caps itself at 16 KiB. */
#define SC_RAM_CAP            SC_KIB(16)
#define SC_SCRATCH_BYTES      SC_KIB(4)       // placeholder: unioned scratch, one owner at a time
#define SC_EVQ_LEN            64u             // events per queue (power of two)
#define SC_EVQ_COUNT          2u              // full-depth queues: keys in + MIDI in
#define SC_EVQ_OUT_LEN        16u             // events per MIDI out queue (power of two, > SC_MIDI_NOFF_RESERVE);
                                              // thru only (off in app.c) and no drain yet: 64 -> 16 after 3cc7a6b
#define SC_EVQ_OUT_COUNT      3u              // one out queue per port (SC_PORT_COUNT)
#define SC_EVENT_BYTES        12u             // sizeof(sc_event), checked in app/tests/test_engine.c
#define SC_EVQ_RAM_BYTES      (SC_EVQ_COUNT * (SC_EVQ_LEN * SC_EVENT_BYTES + 16u) + \
                               SC_EVQ_OUT_COUNT * (SC_EVQ_OUT_LEN * SC_EVENT_BYTES + 16u))
#define SC_STATE_RAM_BYTES    SC_KIB(5)       // placeholder: clock, bus, cpu2, router state, counters (2 -> 3 KiB: v0.2 slice 7;
                                              // 3 -> 4 KiB: Stage A preamp + bus meters; 4 -> 5 KiB: the spring send's HPF)
#define SC_BPM_RAM_BYTES      1536u           // the audio BPM detector (bpm.h: a 512-frame uint16 onset ring + its lags), app.c
#define SC_RAM_TOTAL          (SC_SCRATCH_BYTES + SC_EVQ_RAM_BYTES + SC_STATE_RAM_BYTES + SC_BPM_RAM_BYTES)

/* Pool (big RAM buffers, fm1-base's pool): template leaves about 244 KB; DUB CLASH caps itself at 168 KiB. */
#define SC_POOL_CAP           SC_KIB(188)     // B2: 160 -> 168 (the spring tank); 168 -> 188 (BS2's echo spring + MIX REVERB)
#define SC_DUB_SEND_BYTES     SC_KIB(64)      // the Space Echo's tape (echo.h): 32768 int16 at 44.1 kHz, 743 ms (B1: 32 -> 64)
#define SC_OVERDUB_RING_BYTES SC_KIB(64)      // overdub ring (0.74 s at 44.1 kHz; B1: 96 -> 64, its in-use size)
#define SC_BTIN_RING_BYTES    SC_KIB(32)      // Bluetooth audio in (btin.h): 8192 stereo int16 frames, ~186 ms at 44.1 kHz (half, ~93 ms: the servo target and burst headroom; 16 KiB underran on 25-43 ms main-loop passes, hw 2026-12-19)
#define SC_REVERB_BYTES       SC_KIB(28)      // the float FX pool (engine.h SC_FX_FLOATS): the echo's spring 10,560 B + the
                                              // reverb's lines 13,208 B + its pre-delay 4,410 B = 28,178 B (494 B spare)
#define SC_POOL_TOTAL         (SC_DUB_SEND_BYTES + SC_OVERDUB_RING_BYTES + SC_BTIN_RING_BYTES + SC_REVERB_BYTES)   // caps: 188 KiB, asserted <= 188 KiB
/* The A2DP sink adds no DUB CLASH pool: its decoder writes straight into sc_btin_buf (no donor btr_pcm/btr_output),
   and drift is corrected on the reader side (asrc.h, 1,056 B table in flash). docs/BT_SBC_LIFT.md. */
/* In use (app.c's power-of-two delay lines, a sub-usage of the caps above, not a ceiling):
   64 KiB echo + 64 KiB overdub + 32 KiB Bluetooth in + 6 KiB springs = 166 KiB (the spring's cap holds 2 KiB spare). */
#define SC_POOL_IN_USE        (SC_KIB(64 + 64 + 32) + 28178u)

/* Flash/ROM (read-only at runtime): template leaves about 372 KB; code growth needs the rest. */
#define SC_FLASH_DATA_CAP     SC_KIB(370)     // 231 + 139 for the Home scene and its clips (V2: the redwood clearing; of the ~372 KB left)
#define SC_MC_BANK_BYTES      SC_KIB(128)     // placeholder: MC sample bank (tools/bake_riddims.py's max)
#define SC_ART_BYTES          SC_KIB(242)     // the art, asserted in ui/art.h: the Clash stage (ui/clash_art.h) + the Home scene and Player1's clips (ui/home_art.h, rows shared) + the popup icons: 243,748 B, 4 KB spare
#define SC_FLASH_DATA_TOTAL   (SC_MC_BANK_BYTES + SC_ART_BYTES)

_Static_assert(SC_RAM_TOTAL <= SC_RAM_CAP, "DUB CLASH RAM (.bss) caps exceed SC_RAM_CAP");
_Static_assert(SC_POOL_TOTAL <= SC_POOL_CAP, "DUB CLASH pool caps exceed SC_POOL_CAP");
_Static_assert(SC_POOL_IN_USE <= SC_POOL_TOTAL, "DUB CLASH pool use exceeds its caps");
_Static_assert(SC_FLASH_DATA_TOTAL <= SC_FLASH_DATA_CAP, "DUB CLASH flash data exceeds SC_FLASH_DATA_CAP");
#endif
