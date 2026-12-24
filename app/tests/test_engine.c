// SPDX-License-Identifier: MPL-2.0
// Host-simulator checks for app/engine and app/midi (built and run by tests/run_tests.sh).
#include <stdio.h>
#include <string.h>
#include "../engine/clock.h"
#include "../engine/evq.h"
#include "../engine/voice_bus.h"
#include "../engine/cpu2.h"
#include "../engine/engine.h"
#include "../engine/btin_feed.h"
#include "../engine/patrec.h"
#include "../engine/asrc_fir.h"
#include "../engine/gesture.h"
#include <math.h>
#include "../midi/midi_route.h"
#include "../engine/bank.h"
#include "../ui/status.h"
#include "../ui/meter.h"
#include "../ui/art.h"
#include "speech_fixture.h"   // hand-made callouts (test_callouts binds them)
#include "riddims.h"   // baked from tests/fixtures/riddims by tests/run_tests.sh (-I app/build/riddims)

static int fails;
#define CHECK(name, cond) do { if (cond) printf("ok %s\n", name); else { printf("FAIL %s (%s:%d)\n", name, __FILE__, __LINE__); fails++; } } while (0)

static void test_clock(void)
{
    sc_clock c; uint32_t t = 0;
    sc_clock_init(&c, 48000, 12000);                     // 120 BPM: 48 ticks/s
    for (int i = 0; i < 1500; i++) t += sc_clock_advance(&c, 32);   // 1 s in 32-sample blocks
    CHECK("clock 120bpm 1s = 48 ticks", t == 48 && c.tick == 48);
    sc_clock d; sc_clock_init(&d, 48000, 12000);
    sc_clock_advance(&d, 48000);
    CHECK("clock block-size independent", d.tick == c.tick && d.acc == c.acc);
    sc_clock_set_bpm(&c, 1);
    CHECK("clock bpm clamped", c.bpm_x100 == 2000);
}

static void test_evq_midi(void)
{
    sc_evq q; sc_evq_init(&q); sc_event e = {0}; int n = 0;
    while (sc_evq_push(&q, &e)) n++;
    CHECK("evq bounded at SC_EVQ_LEN", n == SC_EVQ_LEN && sc_evq_room(&q) == 0 && q.h.dropped == 1);
    while (sc_evq_pop(&q, &e)) n--;
    CHECK("evq drains", n == 0 && sc_evq_count(&q) == 0);

    static sc_midi_router r;
    sc_midi_init(&r, 1u << SC_PORT_USB | 1u << SC_PORT_UART, 1u << SC_PORT_UART, 0x0001);
    CHECK("midi port filter", !sc_midi_ingress(&r, SC_PORT_BLE, 0, 0x90, 60, 100) && r.filtered == 1);
    CHECK("midi channel filter", !sc_midi_ingress(&r, SC_PORT_USB, 0, 0x91, 60, 100) && r.filtered == 2);
    CHECK("midi bad port", !sc_midi_ingress(&r, 9, 0, 0x90, 60, 100));
    CHECK("midi accept", sc_midi_ingress(&r, SC_PORT_USB, 7, 0x90, 60, 0));
    sc_evq_pop(&r.in, &e);
    CHECK("midi vel0 -> note off, tick stamped", e.type == SC_EV_NOTE_OFF && e.chan == 0 && e.tick == 7 && e.port == SC_PORT_USB);
    CHECK("midi thru to other port", sc_evq_out_count(&r.out[SC_PORT_UART]) == 1);
    sc_midi_ingress(&r, SC_PORT_UART, 0, 0xF8, 0, 0);
    CHECK("midi thru skips source port", sc_evq_out_count(&r.out[SC_PORT_UART]) == 1);
    n = 0;
    while (sc_midi_send(&r, SC_PORT_USB, &e)) n++;
    CHECK("midi out room check", n == SC_EVQ_OUT_LEN && r.out[SC_PORT_USB].h.dropped == 1);
}

static int up, beat;
static int m_start(void *ctx) { (void)ctx; return up; }
static int m_alive(void *ctx) { (void)ctx; return beat; }

static void test_cpu2(void)
{
    sc_cpu2_ops ops = { m_start, m_alive, 0, 0, 0 }; sc_cpu2 c;
    sc_cpu2_init(&c, 0);
    CHECK("cpu2 no ops -> barred", sc_cpu2_poll(&c) == SC_CPU2_BARRED);
    sc_cpu2_init(&c, &ops); up = 1; beat = 1;
    sc_cpu2_poll(&c);
    CHECK("cpu2 running", sc_cpu2_poll(&c) == SC_CPU2_RUNNING && sc_cpu2_offloaded(&c));
    beat = 0;
    for (unsigned i = 0; i < SC_CPU2_MISS_LIMIT; i++) sc_cpu2_poll(&c);
    CHECK("cpu2 missed heartbeat -> fallback", c.state == SC_CPU2_FALLBACK && !sc_cpu2_offloaded(&c));
    beat = 1; sc_cpu2_poll(&c); sc_cpu2_poll(&c);
    CHECK("cpu2 recovers from fallback", c.state == SC_CPU2_RUNNING);
    beat = 0;
    for (unsigned i = 0; i < SC_CPU2_MISS_LIMIT; i++) sc_cpu2_poll(&c);
    CHECK("cpu2 repeated failure -> barred", c.state == SC_CPU2_BARRED);
    beat = 1; sc_cpu2_poll(&c);
    CHECK("cpu2 barred is sticky", c.state == SC_CPU2_BARRED);
}

static void loud(void *ctx, int16_t *o, uint32_t n) { for (uint32_t i = 0; i < n; i++) o[i] = *(int16_t *)ctx; }

static void test_bus(void)
{
    sc_bus b; int16_t out[SC_BLOCK], v = 30000;
    sc_bus_init(&b);
    sc_bus_add(&b, loud, &v, 32767); sc_bus_add(&b, loud, &v, 32767);
    sc_bus_render(&b, out, SC_BLOCK);
    CHECK("bus clip counted + saturated", b.clips == SC_BLOCK && out[0] == 32767);
    sc_bus_init(&b); sc_bus_add(&b, loud, &v, 16384);
    sc_bus_render(&b, out, SC_BLOCK);
    CHECK("bus gain, no clip", b.clips == 0 && out[0] == 15000);
    sc_bus_note_xrun(&b);
    CHECK("bus xrun counted", b.xruns == 1);
    for (unsigned i = 0; i < SC_BUS_MAX_SRC; i++) sc_bus_add(&b, loud, &v, 0);
    CHECK("bus source cap", b.nsrc == SC_BUS_MAX_SRC);
}

_Static_assert(sizeof(sc_event) == SC_EVENT_BYTES, "SC_EVENT_BYTES out of date (budgets.h)");
_Static_assert(SC_EVQ_COUNT == 2 && SC_EVQ_OUT_COUNT == SC_PORT_COUNT, "SC_EVQ_COUNT / SC_EVQ_OUT_COUNT out of date (budgets.h)");

static void test_midi_guards(void)
{
    static sc_midi_router r; sc_event e = {0};
    // all ports in, thru to all: a message must never come back out of the port it arrived on
    sc_midi_init(&r, 0x07, 0x07, 0xFFFF);
    sc_midi_ingress(&r, SC_PORT_BLE, 0, 0x95, 64, 1);
    CHECK("guard: thru skips source, reaches others",
          sc_evq_out_count(&r.out[SC_PORT_BLE]) == 0 && sc_evq_out_count(&r.out[SC_PORT_USB]) == 1 &&
          sc_evq_out_count(&r.out[SC_PORT_UART]) == 1);
    sc_evq_pop(&r.in, &e);
    CHECK("guard: channel split from type", e.type == SC_EV_NOTE_ON && e.chan == 5 && e.port == SC_PORT_BLE);
    // backpressure: a full out queue drops and counts, ingress to the engine is unaffected
    sc_midi_init(&r, 0x01, 0x02, 0xFFFF);
    int in = 0;
    for (unsigned i = 0; i < SC_EVQ_LEN + 3; i++) in += sc_midi_ingress(&r, SC_PORT_USB, i, 0xB0, 1, (uint8_t)i);
    CHECK("backpressure: out drops counted, note-off reserve kept",
          sc_evq_out_room(&r.out[SC_PORT_UART]) == SC_MIDI_NOFF_RESERVE &&
          r.out[SC_PORT_UART].h.dropped == SC_EVQ_LEN + 3 - (SC_EVQ_OUT_LEN - SC_MIDI_NOFF_RESERVE));
    CHECK("backpressure: in keeps its own bound", in == SC_EVQ_LEN && r.in.h.dropped == 3);
    CHECK("backpressure: CC refused inside reserve", !sc_midi_send(&r, SC_PORT_UART, &e));
    sc_event off = { 0, SC_EV_NOTE_OFF, 0, 0, 60, 0, SC_TRACK_SYNTH }; unsigned offs = 0;
    while (sc_midi_send(&r, SC_PORT_UART, &off)) offs++;
    CHECK("backpressure: note-offs fill the reserve", offs == SC_MIDI_NOFF_RESERVE && sc_evq_out_room(&r.out[SC_PORT_UART]) == 0);
    CHECK("backpressure: note-off refused only when truly full", !sc_midi_send(&r, SC_PORT_UART, &off));
    for (unsigned i = 0; i <= SC_MIDI_NOFF_RESERVE; i++) sc_evq_out_pop(&r.out[SC_PORT_UART], &e);
    CHECK("backpressure: send resumes after drain", sc_midi_send(&r, SC_PORT_UART, &e));
    CHECK("guard: send to bad port refused", !sc_midi_send(&r, SC_PORT_COUNT, &e));
    CHECK("guard: realtime passes channel mask", (sc_midi_init(&r, 0x01, 0, 0), sc_midi_ingress(&r, SC_PORT_USB, 0, 0xF8, 0, 0)));
}

static void test_cpu2_edges(void)
{
    sc_cpu2_ops ops = { m_start, m_alive, 0, 0, 0 }, half = { m_start, 0, 0, 0, 0 }; sc_cpu2 c;
    sc_cpu2_init(&c, &half);
    CHECK("cpu2 partial ops -> barred", c.state == SC_CPU2_BARRED);
    sc_cpu2_init(&c, &ops); up = 0; beat = 0;
    for (unsigned i = 0; i < SC_CPU2_MISS_LIMIT - 1; i++) sc_cpu2_poll(&c);
    CHECK("cpu2 start retries below limit stay off", c.state == SC_CPU2_OFF);
    sc_cpu2_poll(&c);
    CHECK("cpu2 start failure -> fallback", c.state == SC_CPU2_FALLBACK && c.failures == 1);
    up = 1; sc_cpu2_poll(&c);
    CHECK("cpu2 fallback restarts", c.state == SC_CPU2_STARTING && !sc_cpu2_offloaded(&c));
    for (unsigned i = 0; i < SC_CPU2_MISS_LIMIT; i++) sc_cpu2_poll(&c);
    CHECK("cpu2 silent after start -> barred", c.state == SC_CPU2_BARRED && c.failures == SC_CPU2_FAIL_LIMIT);
}

static void test_bus_counters(void)
{
    sc_bus b; int16_t out[SC_BLOCK], neg = -30000;
    sc_bus_init(&b);
    sc_bus_add(&b, loud, &neg, 32767); sc_bus_add(&b, loud, &neg, 32767);
    sc_bus_render(&b, out, SC_BLOCK); sc_bus_render(&b, out, 5);
    CHECK("bus negative clip saturates, accumulates", out[0] == -32768 && b.clips == SC_BLOCK + 5 && b.last == -32768);
    sc_bus_render(&b, out, SC_BLOCK * 4);
    CHECK("bus oversize block clamped", b.clips == 2 * SC_BLOCK + 5);
    sc_bus_note_xrun(&b); sc_bus_note_xrun(&b);
    CHECK("bus xruns accumulate", b.xruns == 2);
    sc_bus_init(&b);
    CHECK("bus init resets counters", !b.clips && !b.xruns && !b.nsrc && !b.last);
    CHECK("bus rejects null source", !sc_bus_add(&b, 0, 0, 0));
}

static int16_t dub_buf[SC_DUB_SEND_BYTES / 2];   // stands in for a pool buffer

static int max_step(const int16_t *x, uint32_t n, int16_t prev)
{
    int m = 0;
    for (uint32_t i = 0; i < n; i++) { int d = x[i] - prev; if (d < 0) d = -d; if (d > m) m = d; prev = x[i]; }
    return m;
}

// after a panic: render past the declick tail (SC_RAMP_LEN) and one block more: the tail done, that block exact silence
static int panic_settled(sc_engine *e, int16_t *out)
{
    for (uint32_t t = 0; t < SC_RAMP_LEN + SC_BLOCK; t += SC_BLOCK) sc_engine_render(e, out, SC_BLOCK);
    int any = 0; for (unsigned i = 0; i < SC_BLOCK; i++) any |= out[i];
    return !any && sc_ramp_done(&e->tail);
}

static void test_ramp_dub(void)
{
    sc_ramp r; sc_ramp_set(&r, SC_Q15_ONE); sc_ramp_to(&r, 0, SC_RAMP_LEN);
    int16_t prev = SC_Q15_ONE, g = 0; int mono = 1, big = 0;
    for (unsigned i = 0; i < SC_RAMP_LEN; i++) { g = sc_ramp_next(&r); mono &= g <= prev; big |= prev - g > SC_Q15_ONE / (int)SC_RAMP_LEN + 1; prev = g; }
    CHECK("ramp monotone, bounded step, lands on target", mono && !big && g == 0 && sc_ramp_done(&r));

    sc_dub d;
    CHECK("dub refuses over-cap line", !sc_dub_init(&d, dub_buf, SC_DUB_SEND_BYTES, SC_DUB_SEND_BYTES));
    CHECK("dub refuses non-pow2 / null", !sc_dub_init(&d, dub_buf, 1000, SC_DUB_SEND_BYTES) && !sc_dub_init(&d, 0, 1024, SC_DUB_SEND_BYTES));
    CHECK("overdub ring refuses over cap", !sc_dub_init(&d, dub_buf, 65536, SC_OVERDUB_RING_BYTES));
    CHECK("dub accepts full cap", sc_dub_init(&d, dub_buf, SC_DUB_SEND_BYTES / 2, SC_DUB_SEND_BYTES));
    sc_dub_set_time(&d, 1u << 30); sc_dub_set_feedback(&d, 32767);
    CHECK("dub time/feedback clamped", d.time == d.line.mask && d.fb == SC_DUB_FB_MAX);
    sc_dub_init(&d, dub_buf, 256, SC_DUB_SEND_BYTES);
    sc_dub_set_time(&d, 100); sc_dub_set_feedback(&d, 32767); sc_dub_set_send(&d, SC_Q15_ONE);
    int16_t in[SC_BLOCK], wet[SC_BLOCK]; int peak = 0, decayed = 0;
    for (unsigned i = 0; i < SC_BLOCK; i++) in[i] = 32767;
    for (unsigned b = 0; b < 200; b++) {          // full-scale input into max feedback: bounded
        sc_dub_process(&d, in, wet, SC_BLOCK);
        for (unsigned i = 0; i < SC_BLOCK; i++) if (wet[i] > peak) peak = wet[i];
    }
    for (unsigned i = 0; i < SC_BLOCK; i++) in[i] = 0;
    for (unsigned b = 0; b < 2000; b++) sc_dub_process(&d, in, wet, SC_BLOCK);
    for (unsigned i = 0; i < SC_BLOCK; i++) decayed |= wet[i] > 64 || wet[i] < -64;
    CHECK("dub bounded at max feedback, decays to silence", peak <= 32767 && peak > 0 && !decayed);
    sc_dub_set_send(&d, 0); for (unsigned i = 0; i < SC_BLOCK; i++) in[i] = 20000;
    sc_dub_process(&d, in, wet, SC_BLOCK);
    { int16_t g = sc_ramp_gain(&d.send); int exp = SC_Q15_ONE - SC_Q15_ONE * (int)SC_BLOCK / (int)SC_RAMP_LEN;
      CHECK("dub send change is ramped, not stepped", g > exp - 1024 && g < exp + 1024); }
}

static void test_engine_slice(void)
{
    static sc_evq q; static sc_engine e; sc_evq_init(&q);
    int16_t out[SC_BLOCK * 8], prev; int ok = 1;
    CHECK("engine refuses over-cap dub", !sc_engine_init(&e, 44100, 12000, &q, 0, dub_buf, SC_DUB_SEND_BYTES));
    CHECK("engine init", sc_engine_init(&e, 44100, 12000, &q, 0, dub_buf, 4096));
    _Static_assert(sizeof(sc_engine) <= SC_STATE_RAM_BYTES, "sc_engine exceeds SC_STATE_RAM_BYTES");
    // 120 BPM at 44.1 kHz: a tick is ~919 samples. An event stamped tick 2 must wait for tick 2.
    sc_event on = { 2, SC_EV_NOTE_ON, 0, 0, 69, 127, SC_TRACK_SYNTH };
    sc_evq_push(&q, &on);
    sc_engine_render(&e, out, SC_BLOCK * 8);
    CHECK("engine holds future event until its tick", sc_evq_count(&q) == 1 && max_step(out, SC_BLOCK * 8, 0) == 0);
    while (e.clock.tick < 2) sc_engine_render(&e, out, SC_BLOCK);
    sc_engine_render(&e, out, SC_BLOCK * 8);
    CHECK("engine plays due event", sc_evq_count(&q) == 0 && e.synth.v[0].active);
    // steal: four held notes, a fifth steals the oldest. Per sample, the stolen voice's gain must
    // move by at most one ramp step and the new note may only start from gain 0.
    for (uint8_t nt = 70; nt < 74; nt++) { sc_event o = { e.clock.tick, SC_EV_NOTE_ON, 0, 0, nt, 127, SC_TRACK_SYNTH }; sc_evq_push(&q, &o); }
    sc_voice *v0 = &e.synth.v[0]; int16_t pg = sc_ramp_gain(&v0->amp); uint8_t pn = v0->note;
    for (unsigned t = 0; t < SC_BLOCK * 40; t++) {
        sc_engine_render(&e, out, 1);
        int16_t g = sc_ramp_gain(&v0->amp); int dg = g - pg; if (dg < 0) dg = -dg;
        ok &= dg <= SC_Q15_ONE / (int)SC_RAMP_LEN + 1;
        if (v0->note != pn) ok &= pg == 0;
        pg = g; pn = v0->note;
    }
    CHECK("engine steal: gain ramps, retrigger only from 0", ok);
    CHECK("engine steal counted, retriggered after ramp", e.synth.steals == 1 && !e.synth.v[0].pending && e.synth.v[0].note == 73);
    CHECK("engine chord at full velocity never clips", e.bus.clips == 0);
    // mute: output ramps to exact silence without a jump
    prev = out[0];
    sc_engine_mute(&e, 1);
    sc_engine_render(&e, out, SC_BLOCK * 4);
    int16_t g_first = out[0]; int silent = 1;
    for (unsigned i = SC_RAMP_LEN; i < SC_BLOCK * 4; i++) silent &= out[i] == 0;
    CHECK("engine mute ramps to silence", silent && (g_first != 0 || prev == 0));
    // release: note-offs fade every voice; voices end idle at gain 0
    sc_engine_mute(&e, 0);
    for (uint8_t nt = 69; nt < 74; nt++) { sc_event o = { e.clock.tick, SC_EV_NOTE_OFF, 0, 0, nt, 0, SC_TRACK_SYNTH }; sc_evq_push(&q, &o); }
    sc_engine_render(&e, out, SC_BLOCK * 4);
    int idle = 1; for (unsigned i = 0; i < SC_VOICES; i++) idle &= !e.synth.v[i].active && !sc_ramp_gain(&e.synth.v[i].amp);
    CHECK("engine note-offs release all voices", idle);
    CHECK("engine no CPU2 -> every block on CPU0", e.fallback_blocks > 0);
}

static int m_run(void (*job)(void *), void *arg, void *ctx) { (void)ctx; job(arg); return 1; }
static int m_wait(void *ctx) { (void)ctx; return 0; }
static void test_engine_cpu2(void)
{
    static sc_evq q; static sc_engine e; sc_cpu2_ops ops = { m_start, m_alive, 0, m_run, m_wait }; sc_cpu2 c;
    int16_t out[SC_BLOCK]; sc_evq_init(&q);
    sc_cpu2_init(&c, &ops); up = 1; beat = 1; sc_cpu2_poll(&c); sc_cpu2_poll(&c);
    sc_engine_init(&e, 44100, 12000, &q, &c, dub_buf, 4096);
    sc_event on = { 0, SC_EV_NOTE_ON, 0, 0, 60, 100, SC_TRACK_SYNTH }; sc_evq_push(&q, &on);
    sc_engine_render(&e, out, SC_BLOCK);
    CHECK("engine CPU2 running: not counted as fallback", e.fallback_blocks == 0);
    beat = 0; for (unsigned i = 0; i < SC_CPU2_MISS_LIMIT; i++) sc_cpu2_poll(&c);
    sc_engine_render(&e, out, SC_BLOCK);
    int sound = 0; for (unsigned i = 0; i < SC_BLOCK; i++) sound |= out[i];
    CHECK("engine CPU2 fallback: keeps rendering on CPU0", c.state == SC_CPU2_FALLBACK && e.fallback_blocks == 1 && sound);
    beat = 1; sc_cpu2_poll(&c); sc_cpu2_poll(&c);
    sc_engine_render(&e, out, SC_BLOCK);
    CHECK("engine CPU2 recovered: fallback count stops", c.state == SC_CPU2_RUNNING && e.fallback_blocks == 1);
    beat = 0; for (unsigned i = 0; i < SC_CPU2_MISS_LIMIT; i++) sc_cpu2_poll(&c);
    beat = 1; sc_cpu2_poll(&c);
    sc_engine_render(&e, out, SC_BLOCK);
    CHECK("engine CPU2 barred: stays on CPU0", c.state == SC_CPU2_BARRED && e.fallback_blocks == 2);
}

static int16_t od_buf[SC_OVERDUB_RING_BYTES / 2];

static void test_engine_lifecycle(void)
{
    static sc_evq q; static sc_engine e; int16_t out[SC_BLOCK]; sc_evq_init(&q);
    sc_engine_init(&e, 44100, 12000, &q, 0, dub_buf, 1024);
    CHECK("overdub refuses over cap", !sc_engine_attach_overdub(&e, od_buf, 65536));
    CHECK("overdub attaches once", sc_engine_attach_overdub(&e, od_buf, 2048) && !sc_engine_attach_overdub(&e, od_buf, 2048));
    sc_engine_overdub(&e, SC_Q15_ONE, 32767); sc_engine_dub_send(&e, SC_Q15_ONE);
    CHECK("overdub keep clamped", e.overdub.fb == SC_DUB_FB_MAX);
    sc_event on = { 0, SC_EV_NOTE_ON, 0, 0, 60, 127, SC_TRACK_SYNTH }; sc_evq_push(&q, &on);
    for (int b = 0; b < 100; b++) sc_engine_render(&e, out, SC_BLOCK);
    CHECK("engine not quiet while playing", !sc_engine_quiet(&e));
    sc_evq_push(&q, &on);
    sc_engine_panic(&e);
    int16_t from = e.last, prev = from; int silent = 1, glide = 1, lim = (from < 0 ? -from : from) / (int)SC_RAMP_LEN + 1;
    for (uint32_t t = 0; t < 2048; t += SC_BLOCK) {
        sc_engine_render(&e, out, SC_BLOCK);
        for (unsigned i = 0; i < SC_BLOCK; i++) {
            if (t + i >= SC_RAMP_LEN) { silent &= !out[i]; continue; }   // the declick tail: a glide, never a step
            int d = out[i] - prev, a = out[i] < 0 ? -out[i] : out[i], ap = prev < 0 ? -prev : prev;
            glide &= (d < 0 ? -d : d) <= lim && a <= ap; prev = out[i];
        }
    }
    CHECK("panic: no click (the last sample glides to 0 in SC_RAMP_LEN)", from && glide && !prev);
    CHECK("panic: silent while lines empty, queue flushed", silent && !sc_evq_count(&q));
    for (int b = 0; b < 8; b++) sc_engine_render(&e, out, SC_BLOCK);
    int echo = 0; for (unsigned i = 0; i < SC_BLOCK; i++) echo |= out[i];
    CHECK("panic: lines clear, master reopened, quiet", !echo && sc_engine_quiet(&e) && sc_ramp_gain(&e.master) == SC_Q15_ONE);
}

static uint32_t bank_raw[SC_MC_BANK_BYTES / 4u + 1u];   // aligned stand-in for the flash copy
static uint32_t bank_bad[SC_MC_BANK_BYTES / 4u + 1u];

static int corrupt(uint32_t at, uint8_t v, uint32_t len)   // load a copy with one byte changed
{
    sc_bank b; memcpy(bank_bad, bank_raw, SC_RIDDIM_BYTES); ((uint8_t *)bank_bad)[at] = v;
    return sc_bank_load(&b, bank_bad, len);
}

// The bus DC blocker (fx.h) leaves a sub-audible tail after a source with DC in it stops: a few LSB, decaying to
// exactly 0 over ~0.25 s. "Silent right after a sound" checks allow it; panic and bank swaps clear it outright.
#define DC_TAIL_OK(x) ((x) >= -16 && (x) <= 16)
static uint32_t shot_run(const sc_bank *bank, uint8_t idx, int16_t *out, uint32_t n, sc_engine *e)
{
    static sc_evq q; sc_evq_init(&q);
    sc_engine_init(e, 44100, 12000, &q, 0, dub_buf, 1024);
    sc_engine_bank(e, bank);
    sc_event trig = { 0, SC_EV_TRIG, 0, 0, idx, 127, SC_TRACK_SYNTH }; sc_evq_push(&q, &trig);
    uint32_t nz = 0;
    for (uint32_t i = 0; i < n; i += SC_BLOCK) { sc_engine_render(e, out + i, SC_BLOCK); }
    for (uint32_t i = 0; i < n; i++) nz += !DC_TAIL_OK(out[i]);
    return nz;
}

static void test_bank(const char *path)
{
    sc_bank b; sc_sample s; uint32_t len = 0;
    FILE *f = fopen(path, "rb");
    if (f) { len = (uint32_t)fread(bank_raw, 1, sizeof bank_raw, f); fclose(f); }
    CHECK("bank: valid fixture loads", sc_bank_load(&b, bank_raw, len) == SC_BANK_OK && len == SC_RIDDIM_BYTES
          && b.count == SC_RIDDIM_COUNT && SC_RIDDIM_SCHEMA == SC_BANK_SCHEMA);
    CHECK("bank: entries match the bake", sc_bank_get(&b, SC_RIDDIM_KICK, &s) && s.frames == 50 && s.rate == 22050
          && !(s.flags & SC_BANK_LOOP) && sc_bank_get(&b, SC_RIDDIM_SKANK, &s) && (s.flags & SC_BANK_LOOP)
          && !sc_bank_get(&b, SC_RIDDIM_COUNT, &s));
    CHECK("bank: absent -> empty", sc_bank_load(&b, 0, 0) == SC_BANK_ABSENT && !b.count && !sc_bank_get(&b, 0, &s));
    CHECK("bank: bad magic", corrupt(0, 'X', len) == SC_BANK_MAGIC);
    CHECK("bank: bad schema", corrupt(4, 2, len) == SC_BANK_VERSION);
    CHECK("bank: truncated", corrupt(0, 'S', len - 4) == SC_BANK_SIZE);
    CHECK("bank: entry past end", corrupt(SC_BANK_HEAD + 5, 0x7F, len) == SC_BANK_BAD_ENTRY);
    CHECK("bank: misaligned entry", corrupt(SC_BANK_HEAD, (uint8_t)(((uint8_t *)bank_raw)[SC_BANK_HEAD] + 2), len) == SC_BANK_BAD_ENTRY);
    CHECK("bank: zero count", corrupt(6, 0, len) == SC_BANK_BAD_ENTRY);
    memcpy((uint8_t *)bank_bad + 1, bank_raw, len);
    CHECK("bank: misaligned blob", sc_bank_load(&b, (uint8_t *)bank_bad + 1, len) == SC_BANK_ALIGN && !b.count);
    uint32_t big = SC_MC_BANK_BYTES + 4u; memcpy(bank_bad, bank_raw, len);
    ((uint8_t *)bank_bad)[8] = (uint8_t)big; ((uint8_t *)bank_bad)[9] = (uint8_t)(big >> 8);
    ((uint8_t *)bank_bad)[10] = (uint8_t)(big >> 16); ((uint8_t *)bank_bad)[11] = 0;
    CHECK("bank: over the 128 KiB cap", sc_bank_load(&b, bank_bad, big) == SC_BANK_SIZE && !b.count);

    static sc_engine e1, e2; static int16_t o1[256], o2[256];
    sc_bank ok; sc_bank_load(&ok, bank_raw, len);
    uint32_t nz = shot_run(&ok, SC_RIDDIM_KICK, o1, 256, &e1);
    shot_run(&ok, SC_RIDDIM_KICK, o2, 256, &e2);
    int tail0 = 1; for (unsigned i = 100; i < 256; i++) tail0 &= DC_TAIL_OK(o1[i]);
    CHECK("shot: plays, bounded to its length", nz > 50 && nz <= 100 && tail0 && e1.shot.played == 1
          && e1.shot.pos <= e1.shot.frames && sc_engine_quiet(&e1));
    CHECK("shot: declicked edges", o1[0] > -1024 && o1[0] < 1024 && DC_TAIL_OK(o1[99]));
    CHECK("shot: deterministic", !memcmp(o1, o2, sizeof o1));
    CHECK("shot: bad index rejected, silent", !shot_run(&ok, SC_RIDDIM_COUNT, o1, 64, &e1) && e1.shot.rejected == 1);
    sc_bank none; sc_bank_load(&none, bank_bad, big);
    CHECK("shot: invalid bank fallback silent", !shot_run(&none, 0, o1, 64, &e1) && e1.shot.rejected == 1
          && !shot_run(0, 0, o1, 64, &e2) && e2.shot.rejected == 1);
    shot_run(&ok, SC_RIDDIM_SKANK, o1, 32, &e1);
    sc_shot_trigger(&e1.shot, SC_RIDDIM_KICK, 100);     // steal mid-sample
    int16_t prev = o1[31]; int jump = 0;
    for (int k = 0; k < 8; k++) { sc_engine_render(&e1, o1, SC_BLOCK);
        for (unsigned i = 0; i < SC_BLOCK; i++) { int d = o1[i] - prev; if (d < 0) d = -d; if (d > jump) jump = d; prev = o1[i]; } }
    static sc_evq mq; static sc_engine me; sc_evq_init(&mq);   // the wired source: MIDI channel 10 note-ons
    sc_engine_init(&me, 44100, 12000, &mq, 0, dub_buf, 1024); sc_engine_bank(&me, &ok);
    sc_event ch10[] = { { 0, SC_EV_NOTE_ON, 9, 0, SC_SHOT_NOTE0 - 1, 100, SC_TRACK_SHOT },   // rejected (idle)
                        { 0, SC_EV_NOTE_ON, 9, 0, SC_SHOT_NOTE0 + SC_RIDDIM_KICK, 100, SC_TRACK_SHOT },
                        { 0, SC_EV_NOTE_OFF, 9, 0, SC_SHOT_NOTE0 + SC_RIDDIM_KICK, 0, SC_TRACK_SHOT },
                        { 0, SC_EV_NOTE_ON, 0, 0, 60, 100, SC_TRACK_SYNTH } };
    for (unsigned i = 0; i < 4; i++) sc_evq_push(&mq, &ch10[i]);
    sc_engine_render(&me, o1, SC_BLOCK);
    uint32_t saw = 0; for (unsigned i = 0; i < SC_VOICES; i++) saw += me.synth.v[i].active;
    CHECK("shot: ch10 note-on triggers, note-off ignored, low note rejected, saw on ch1",
          me.shot.played == 1 && me.shot.rejected == 1 && saw == 1);
    sc_engine_panic(&me);
    CHECK("shot: panic silences it", sc_shot_quiet(&me.shot) && !me.synth.v[0].active);
    sc_engine_bank(&me, &none); sc_evq_push(&mq, &ch10[1]); sc_engine_render(&me, o1, SC_BLOCK);
    CHECK("shot: ch10 with an invalid bank rejected", me.shot.rejected == 2 && sc_shot_quiet(&me.shot));
    CHECK("shot: steal fades, then plays the new one", e1.shot.played == 2 && sc_shot_quiet(&e1.shot) && jump < 16384);

    // loops: the skank sample is loop-flagged (manifest.json), the kick is not
    static sc_evq lq; static sc_engine le; static int16_t lo[SC_BLOCK]; sc_evq_init(&lq);
    sc_engine_init(&le, 44100, 12000, &lq, 0, dub_buf, 1024); sc_engine_bank(&le, &ok);
    #define SHOT_EV(type, note, vel, trk) do { sc_event x_ = { 0, type, 9, 0, (uint8_t)(SC_SHOT_NOTE0 + (note)), vel, trk }; \
        sc_evq_push(&lq, &x_); } while (0)
    #define LRUN(blocks) for (int b_ = 0; b_ < (blocks); b_++) sc_engine_render(&le, lo, SC_BLOCK)
    int any;
    SHOT_EV(SC_EV_NOTE_ON, SC_RIDDIM_SKANK, 120, SC_TRACK_SHOT); LRUN(20);      // 640 samples over a 33-frame sample
    any = 0; for (unsigned i = 0; i < SC_BLOCK; i++) any |= lo[i];
    CHECK("loop: keeps playing past its length, in bounds", le.shot.active && le.shot.loop && any
          && le.shot.pos < le.shot.frames && le.shot.played == 1 && !sc_engine_quiet(&le));
    SHOT_EV(SC_EV_NOTE_OFF, SC_RIDDIM_KICK, 0, SC_TRACK_SHOT); LRUN(4);
    CHECK("loop: another note's note-off leaves it", le.shot.active && !le.shot.fading);
    SHOT_EV(SC_EV_NOTE_OFF, SC_RIDDIM_SKANK, 0, SC_TRACK_SHOT); LRUN(1);
    CHECK("loop: note-off fades it (ramped, not cut)", le.shot.fading && le.shot.active);
    LRUN(2);
    any = 0; for (unsigned i = 0; i < SC_BLOCK; i++) any |= !DC_TAIL_OK(lo[i]);
    CHECK("loop: stopped within the ramp, silent", sc_shot_quiet(&le.shot) && !any);
    SHOT_EV(SC_EV_NOTE_ON, SC_RIDDIM_KICK, 120, SC_TRACK_SHOT); LRUN(1);
    SHOT_EV(SC_EV_NOTE_OFF, SC_RIDDIM_KICK, 0, SC_TRACK_SHOT); LRUN(1);
    CHECK("one-shot: note-off ignored, plays on", le.shot.active && !le.shot.fading && !le.shot.loop);
    LRUN(4);
    CHECK("one-shot: completes by itself", sc_shot_quiet(&le.shot) && le.shot.played == 2);
    SHOT_EV(SC_EV_NOTE_ON, SC_RIDDIM_SKANK, 120, SC_TRACK_SHOT); LRUN(8);
    SHOT_EV(SC_EV_CC, 0, 0, SC_TRACK_GLOBAL); lq.buf[(lq.h.head - 1u) % SC_EVQ_LEN].d1 = SC_CC_ALL_NOTES_OFF; LRUN(3);
    CHECK("loop: all-notes-off stops it (ramped)", sc_shot_quiet(&le.shot));
    SHOT_EV(SC_EV_NOTE_ON, SC_RIDDIM_SKANK, 120, SC_TRACK_SHOT); LRUN(8);
    sc_engine_panic(&le);
    CHECK("loop: panic clears it at once", sc_shot_quiet(&le.shot) && !le.shot.loop && !le.shot.fading);
    CHECK("loop: stays silent after panic", panic_settled(&le, lo) && sc_shot_quiet(&le.shot));
    SHOT_EV(SC_EV_NOTE_ON, SC_RIDDIM_SKANK, 120, SC_TRACK_SHOT); LRUN(4);
    SHOT_EV(SC_EV_NOTE_ON, SC_RIDDIM_SKANK, 120, SC_TRACK_SHOT); LRUN(1);    // retrigger: steal, then the new loop
    SHOT_EV(SC_EV_NOTE_OFF, SC_RIDDIM_SKANK, 0, SC_TRACK_SHOT); LRUN(4);
    CHECK("loop: note-off during a retrigger's fade leaves nothing looping", sc_shot_quiet(&le.shot));
    #undef SHOT_EV
    #undef LRUN
}

static uint8_t route(sc_midi_router *r, uint8_t st, uint8_t d1)   // ingress one message, the track it got
{
    sc_event e; while (sc_evq_pop(&r->in, &e)) {}
    if (!sc_midi_ingress(r, SC_PORT_USB, 0, st, d1, 100)) return SC_TRACK_NONE;
    sc_evq_pop(&r->in, &e); return e.track;
}

static void test_tracks(void)
{
    static sc_midi_router r; sc_event e;
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    CHECK("tracks: defaults, ch10 one-shots, saw omni", route(&r, 0x99, 36) == SC_TRACK_SHOT
          && route(&r, 0x90, 60) == SC_TRACK_SYNTH && route(&r, 0x9F, 60) == SC_TRACK_SYNTH);
    CHECK("tracks: CC follows the track's channel", route(&r, 0xB9, 74) == SC_TRACK_SHOT && route(&r, 0xB2, 74) == SC_TRACK_SYNTH);
    CHECK("tracks: channel-mode CC is global", route(&r, 0xB9, SC_CC_ALL_NOTES_OFF) == SC_TRACK_GLOBAL
          && route(&r, 0xF8, 0) == SC_TRACK_GLOBAL);
    uint32_t f = r.filtered;
    CHECK("tracks: remap posts all-notes-off", sc_midi_set_track_chan(&r, SC_TRACK_SHOT, 3) && sc_evq_pop(&r.in, &e)
          && e.type == SC_EV_CC && e.d1 == SC_CC_ALL_NOTES_OFF && e.track == SC_TRACK_GLOBAL && !sc_evq_count(&r.in));
    CHECK("tracks: remapped, ch10 back to omni", route(&r, 0x93, 36) == SC_TRACK_SHOT && route(&r, 0x99, 36) == SC_TRACK_SYNTH
          && route(&r, 0xB3, 1) == SC_TRACK_SHOT);
    CHECK("tracks: same channel posts nothing", sc_midi_set_track_chan(&r, SC_TRACK_SHOT, 3) && !sc_evq_count(&r.in));
    sc_midi_set_track_chan(&r, SC_TRACK_SYNTH, SC_CHAN_OFF);
    CHECK("tracks: OFF, no omni -> unrouted, filtered", route(&r, 0x90, 60) == SC_TRACK_NONE && r.filtered == f + 1
          && route(&r, 0x93, 36) == SC_TRACK_SHOT && route(&r, 0xB0, SC_CC_ALL_SOUND_OFF) == SC_TRACK_GLOBAL);
    sc_midi_set_track_chan(&r, SC_TRACK_SHOT, SC_CHAN_OMNI);
    CHECK("tracks: omni hears every channel", route(&r, 0x90, 60) == SC_TRACK_SHOT && route(&r, 0x9F, 60) == SC_TRACK_SHOT);
    CHECK("tracks: bad args refused", !sc_midi_set_track_chan(&r, SC_TRACK_COUNT, 0) && !sc_midi_set_track_chan(&r, 0, 16)
          && !sc_midi_set_auto(&r, SC_CHAN_OMNI, 0) && !sc_midi_set_auto(&r, 0, SC_TRACK_COUNT));
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_midi_set_auto(&r, 0, SC_TRACK_SHOT);
    CHECK("tracks: auto channel follows the active track", route(&r, 0x90, 36) == SC_TRACK_SHOT && route(&r, 0xB0, 7) == SC_TRACK_SHOT
          && (sc_midi_set_auto(&r, 0, SC_TRACK_SYNTH), route(&r, 0x90, 36) == SC_TRACK_SYNTH) && route(&r, 0x99, 36) == SC_TRACK_SHOT);
    sc_midi_init(&r, 0x01, 0, 0xFFFF);
    CHECK("tracks: port filter still first", !sc_midi_ingress(&r, SC_PORT_BLE, 0, 0x99, 36, 100) && r.filtered == 1);

    static sc_evq q; static sc_engine en; int16_t out[SC_BLOCK]; sc_evq_init(&q);   // the engine side
    sc_engine_init(&en, 44100, 12000, &q, 0, dub_buf, 1024);
    sc_event on = { 0, SC_EV_NOTE_ON, 0, 0, 60, 100, SC_TRACK_SYNTH }, cc = { 0, SC_EV_CC, 0, 0, 0, 0, SC_TRACK_GLOBAL };
    sc_evq_push(&q, &on); sc_engine_render(&en, out, SC_BLOCK);
    cc.d1 = SC_CC_ALL_NOTES_OFF; sc_evq_push(&q, &cc);
    for (int b = 0; b < 4; b++) sc_engine_render(&en, out, SC_BLOCK);
    CHECK("tracks: global all-notes-off releases (ramped), no panic", sc_synth_quiet(&en.synth) && !en.hold);
    sc_evq_push(&q, &on); sc_engine_render(&en, out, SC_BLOCK);
    cc.d1 = SC_CC_ALL_SOUND_OFF; sc_evq_push(&q, &cc); sc_evq_push(&q, &on);
    sc_engine_render(&en, out, SC_BLOCK);
    CHECK("tracks: global all-sound-off panics, flushes the rest", sc_synth_quiet(&en.synth) && en.hold && !sc_evq_count(&q));
    sc_event shot_cc = { 0, SC_EV_CC, 9, 0, 1, 127, SC_TRACK_SHOT }, none = { 0, SC_EV_NOTE_ON, 0, 0, 60, 100, SC_TRACK_NONE };
    sc_evq_push(&q, &shot_cc); sc_evq_push(&q, &none); sc_engine_render(&en, out, SC_BLOCK);
    CHECK("tracks: shot CC and unrouted events reach no voice", sc_synth_quiet(&en.synth) && sc_shot_quiet(&en.shot));
}

static void test_live_routing(void)   // GLO's channels: bass / FX tracks, grouped channels, live passthrough
{
    static sc_midi_router r; sc_event e;
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    CHECK("live: CC-only traffic never claims live (BT NEXT stays open)", sc_midi_ingress(&r, SC_PORT_USB, 0, 0xB9, 102, 127)
          && sc_midi_ingress(&r, SC_PORT_UART, 0, 0xB0, 26, 64) && !sc_midi_live(&r) && !r.live_refused);
    while (sc_evq_pop(&r.in, &e)) {}
    CHECK("fx: OFF by default, FX CCs follow the one-shots", route(&r, 0xB9, 26) == SC_TRACK_SHOT && route(&r, 0xB0, 20) == SC_TRACK_SYNTH);
    sc_midi_set_track_chan(&r, SC_TRACK_FX, 3); sc_evq_pop(&r.in, &e);
    uint32_t f = r.filtered;
    CHECK("fx: on ch 4, FX CCs from it alone; other CCs and notes as before", route(&r, 0xB3, 26) == SC_TRACK_FX
          && route(&r, 0xB9, 26) == SC_TRACK_NONE && r.filtered == f + 1 && route(&r, 0xB9, 102) == SC_TRACK_SHOT
          && route(&r, 0xB3, 74) == SC_TRACK_SYNTH && route(&r, 0x93, 60) == SC_TRACK_SYNTH);
    f = r.filtered;
    CHECK("fx: CC 92 REWIND is FX-gated (ch 4 only)", route(&r, 0xB3, 92) == SC_TRACK_FX && route(&r, 0xB9, 92) == SC_TRACK_NONE && r.filtered == f + 1);
    sc_midi_set_track_chan(&r, SC_TRACK_SYNTH, 0); sc_midi_set_track_chan(&r, SC_TRACK_BASS, 0);
    while (sc_evq_pop(&r.in, &e)) {}
    sc_event a, b;
    CHECK("group: synth + bass on ch 1, one copy each", sc_midi_ingress(&r, SC_PORT_USB, 0, 0x90, 40, 90) && sc_evq_count(&r.in) == 2
          && sc_evq_pop(&r.in, &a) && sc_evq_pop(&r.in, &b) && a.track == SC_TRACK_SYNTH && b.track == SC_TRACK_BASS && b.d1 == 40);
    CHECK("live: a note-on claims its port", sc_midi_live(&r) && r.live_port == SC_PORT_USB);
    while (sc_evq_pop(&r.in, &e)) {}
    CHECK("live: another port's notes and CCs refused; its clock and transport pass", !sc_midi_ingress(&r, SC_PORT_BLE, 0, 0x99, 36, 90)
          && !sc_midi_ingress(&r, SC_PORT_BLE, 0, 0xB9, 102, 127) && r.live_refused == 2
          && sc_midi_ingress(&r, SC_PORT_BLE, 0, 0xF8, 0, 0) && sc_midi_ingress(&r, SC_PORT_BLE, 0, 0xFA, 0, 0));
    sc_midi_ingress(&r, SC_PORT_USB, 0, 0x80, 40, 0); sc_midi_ingress(&r, SC_PORT_USB, 0, 0x83, 60, 0); sc_midi_live_age(&r, r.live_hold - 1u);
    CHECK("live: held through its hold", sc_midi_live(&r));
    sc_midi_live_age(&r, 1u);
    CHECK("live: quiet a hold, nothing held: over, another port may claim", !sc_midi_live(&r)
          && sc_midi_ingress(&r, SC_PORT_BLE, 0, 0x90, 41, 90) && r.live_port == SC_PORT_BLE);
    while (sc_evq_pop(&r.in, &e)) {}
    for (uint32_t i = 0; i < SC_MIDI_LIVE_STALE; i++) sc_midi_live_age(&r, r.live_hold);
    CHECK("live: a stuck note ends it after the stale holds, all-notes-off posted", !sc_midi_live(&r) && sc_evq_pop(&r.in, &e)
          && e.type == SC_EV_CC && e.d1 == SC_CC_ALL_NOTES_OFF && e.track == SC_TRACK_GLOBAL);
    CHECK("tracks: FX never takes notes, FX follow takes only FX CCs", (sc_midi_set_auto(&r, 5, SC_TRACK_FX), sc_evq_pop(&r.in, &e),
          sc_midi_tracks_of(&r, 5, SC_EV_NOTE_ON, 60) == 0 && sc_midi_tracks_of(&r, 5, SC_EV_CC, 26) == 1u << SC_TRACK_FX));

    static sc_evq q; static sc_engine en; int16_t out[SC_BLOCK]; sc_evq_init(&q);   // the bass, played live
    sc_engine_init(&en, 44100, 12000, &q, 0, dub_buf, 1024);
    const uint32_t bn = en.groove.bass.notes;
    sc_event on = { 0, SC_EV_NOTE_ON, 1, 0, 43, 100, SC_TRACK_BASS }; sc_evq_push(&q, &on);
    sc_engine_render(&en, out, SC_BLOCK);
    CHECK("bass track: a note plays the groove's bass", en.groove.bass.notes == bn + 1u && en.groove.bass.note == 43 && !sc_bass_quiet(&en.groove.bass));
    sc_event off = on; off.type = SC_EV_NOTE_OFF; sc_evq_push(&q, &off);
    for (int i = 0; i < 200; i++) sc_engine_render(&en, out, SC_BLOCK);
    CHECK("bass track: its note-off releases it", sc_bass_quiet(&en.groove.bass));
    sc_engine_usb_in(&en, 1); en.usbr.route = 1; sc_engine_live(&en, 1);   // priority: USB (routed) / BT audio over live MIDI notes over the crate
    sc_event sn = { 0, SC_EV_NOTE_ON, 0, SC_PORT_USB, 60, 100, SC_TRACK_SYNTH }, kn = sn; kn.port = SC_PORT_LOCAL; kn.d1 = 64;
    sc_evq_push(&q, &on); sc_evq_push(&q, &sn); sc_evq_push(&q, &kn); sc_engine_render(&en, out, SC_BLOCK);
    uint32_t act = 0; for (uint32_t k = 0; k < SC_VOICES; k++) act += en.synth.v[k].active | en.synth.v[k].pending;
    CHECK("priority: USB audio the source, live notes cut (counted); the keys still play", en.live_muted == 2 && en.live_cut
          && sc_bass_quiet(&en.groove.bass) && act == 1);
    sc_engine_usb_in(&en, 0); sc_evq_push(&q, &on); sc_engine_render(&en, out, SC_BLOCK);
    CHECK("priority: audio gone, live notes play again", !en.live_cut && !sc_bass_quiet(&en.groove.bass) && en.live_muted == 2);
}

static void test_pitch_tab(void)
{
    static const uint32_t mhz[12] = { 8372018, 8869844, 9397273, 9956063, 10548082, 11175303,
                                      11839822, 12543854, 13289750, 14080000, 14917240, 15804266 };
    static const uint32_t rates[] = { 8000, 11025, 16000, 22050, 32000, 44100, 48000, 88200, 96000, 192000 };
    static sc_synth s; int ok = 1;
    for (uint32_t r = 0; r < sizeof rates / sizeof rates[0]; r++) {
        sc_synth_init(&s, rates[r]);
        for (uint32_t i = 0; i < 12; i++)        // the old 64-bit formula, on the host only
            ok &= s.inc_tab[i] == (uint32_t)(((uint64_t)mhz[i] << 32) / ((uint64_t)rates[r] * 1000u));
    }
    CHECK("pitch table: 32-bit division matches the 64-bit formula at 8 k-192 kHz", ok);
}

static void test_wave(void)
{
    static sc_synth s; static int16_t a[2048]; sc_event on = { 0, SC_EV_NOTE_ON, 0, 0, 60, 127, SC_TRACK_SYNTH };
    sc_synth_init(&s, 44100);
    CHECK("wave: default saw, clamped above range", s.wave == SC_WAVE_SAW && sc_synth_set_wave(&s, 200) == SC_WAVE_SAW
          && sc_synth_set_wave(&s, SC_WAVE_COUNT) == SC_WAVE_COUNT - 1 && !s.xfading);
    sc_synth_set_wave(&s, SC_WAVE_SINE); sc_synth_render(&s, a, 128);
    CHECK("wave: change crossfades over SC_RAMP_LEN", !s.xfading && s.wave == SC_WAVE_SINE);
    sc_synth_event(&s, &on); sc_synth_render(&s, a, 512);                    // settled sine, note 60, vel 127
    int sine = max_step(a + 256 + 1, 256 - 1, a[256]);
    sc_synth_set_wave(&s, SC_WAVE_TRI);
    sc_synth_render(&s, a, 512); int sw = max_step(a + 1, 128 - 1, a[0]); int tri = max_step(a + 256 + 1, 256 - 1, a[256]);
    int lo = sine > tri ? sine : tri;
    CHECK("wave: sine -> tri mid-note, no click", s.xfading == 0 && s.wave == SC_WAVE_TRI && sw <= lo + lo / 4 + 8);
    sc_synth s2 = s; s2.from = SC_WAVE_SINE; s2.xfading = 0;                  // what an unramped switch would do
    int16_t b[256]; sc_synth_render(&s2, b, 1);
    s2.wave = SC_WAVE_SINE; sc_synth_render(&s2, b + 1, 64); s2.wave = SC_WAVE_TRI; sc_synth_render(&s2, b + 65, 64);
    CHECK("wave: (an unramped switch would jump)", max_step(b + 60 + 1, 10 - 1, b[60]) > sw);
    sc_synth_set_wave(&s, SC_WAVE_SINE); sc_synth_set_wave(&s, SC_WAVE_SAW);
    CHECK("wave: change during a crossfade waits", s.xfading && s.wave == SC_WAVE_SINE && s.want == SC_WAVE_SAW);
    sc_synth_render(&s, a, SC_RAMP_LEN); sc_synth_render(&s, a, SC_RAMP_LEN + 32);
    CHECK("wave: ...then follows, last one wins", !s.xfading && s.wave == SC_WAVE_SAW);
    sc_synth_set_wave(&s, SC_WAVE_TRI); sc_synth_silence(&s);
    CHECK("wave: panic lands the crossfade at once", !s.xfading && s.wave == SC_WAVE_TRI && sc_synth_quiet(&s));

    int peak_ok = 1, sat = 0;                                   // headroom: 4 voices, full velocity, every wave
    for (uint8_t w = 0; w < SC_WAVE_COUNT + 1; w++) {
        sc_synth_init(&s, 44100); sc_synth_set_wave(&s, w % SC_WAVE_COUNT); sc_synth_render(&s, a, 128);
        for (uint8_t nt = 0; nt < SC_VOICES; nt++) { sc_event o = { 0, SC_EV_NOTE_ON, 0, 0, (uint8_t)(48 + nt * 7), 127, SC_TRACK_SYNTH }; sc_synth_event(&s, &o); }
        if (w == SC_WAVE_COUNT) sc_synth_set_wave(&s, SC_WAVE_SINE);   // and mid-crossfade (saw -> sine)
        sc_synth_render(&s, a, 2048);
        for (unsigned i = 0; i < 2048; i++) { sat += a[i] == 32767 || a[i] == -32768; if (a[i] > 32512 || a[i] < -32768 + 256) peak_ok = 0; }
    }
    CHECK("wave: 4-voice full-velocity headroom on every wave", peak_ok && !sat);
    sc_synth_init(&s, 44100); sc_synth_set_wave(&s, SC_WAVE_SINE); sc_synth_render(&s, a, 128);
    sc_event hi = { 0, SC_EV_NOTE_ON, 0, 0, 69, 127, SC_TRACK_SYNTH }; sc_synth_event(&s, &hi); sc_synth_render(&s, a, 2048);
    int pk = 0; for (unsigned i = 1024; i < 2048; i++) if (a[i] > pk) pk = a[i];
    CHECK("wave: sine peaks at 1/SC_VOICES of full velocity", pk > 7900 && pk <= 8128);

    static sc_evq q; static sc_engine e; int16_t out[SC_BLOCK]; sc_evq_init(&q);     // the event path
    sc_engine_init(&e, 44100, 12000, &q, 0, dub_buf, 1024);
    sc_event wv = { 0, SC_EV_WAVE, 0, 0, 9, 0, SC_TRACK_SYNTH }; sc_evq_push(&q, &wv);
    sc_engine_render(&e, out, SC_BLOCK);
    wv.d1 = SC_WAVE_TRI; sc_evq_push(&q, &wv); for (int k = 0; k < 4; k++) sc_engine_render(&e, out, SC_BLOCK);
    CHECK("wave: SC_EV_WAVE via the engine, clamped", e.synth.wave == SC_WAVE_TRI && !e.synth.xfading);
}

typedef struct { uint32_t tick; uint8_t cmd, arg; } clash_rec;
static const clash_rec clash_script[] = {   // a recorded clash: ticks, commands
    { 10, SC_CLASH_START, 0 }, { 200, SC_CLASH_STAMP, 0 }, { 210, SC_CLASH_STAMP, 0 }, { 260, SC_CLASH_STAMP, 0 },
    { 300, SC_CLASH_CMD_RELOAD, 0 }, { 400, SC_CLASH_VERDICT, 0 }, { 2000, SC_CLASH_VERDICT, 1 },
    { 2100, SC_CLASH_STAMP, 0 }, { 4000, SC_CLASH_VERDICT, 2 },
};

static uint32_t clash_replay(sc_clash *c)
{
    sc_clash_init(c, 0);
    for (unsigned i = 0; i < sizeof clash_script / sizeof clash_script[0]; i++) {
        sc_clash_cmd(c, clash_script[i].cmd, clash_script[i].arg, clash_script[i].tick);
        sc_clash_take_cues(c);
    }
    sc_clash_step(c, 5000);
    return sc_clash_digest(c);
}

static void test_clash(void)
{
    static sc_clash c; sc_clash_cfg cfg; sc_clash_defaults(&cfg);
    sc_clash_init(&c, 0);
    CHECK("clash: idle, nothing but START accepted", c.state == SC_CLASH_IDLE && !sc_clash_cmd(&c, SC_CLASH_STAMP, 0, 0)
          && !sc_clash_cmd(&c, SC_CLASH_ABORT, 0, 0) && !sc_clash_cmd(&c, 99, 0, 0) && c.rejected == 3);
    CHECK("clash: START arms", sc_clash_cmd(&c, SC_CLASH_START, 0, 10) && c.state == SC_CLASH_ARMED && c.side == 0);
    sc_clash_step(&c, 10 + cfg.arm_ticks - 1);
    CHECK("clash: armed until the arm ticks pass", c.state == SC_CLASH_ARMED && !sc_clash_take_cues(&c));
    sc_clash_step(&c, 10 + cfg.arm_ticks + 5);
    CHECK("clash: round starts on the exact tick", c.state == SC_CLASH_PLAYING && c.t0 == 10 + cfg.arm_ticks
          && sc_clash_take_cues(&c) == SC_CUE_ROUND_START);
    uint32_t t = c.t0;
    CHECK("clash: stamp cued", sc_clash_cmd(&c, SC_CLASH_STAMP, 0, t + 1) && sc_clash_take_cues(&c) == SC_CUE_STAMP);
    CHECK("clash: stamp cooldown", !sc_clash_cmd(&c, SC_CLASH_STAMP, 0, t + cfg.stamp_cooldown)
          && sc_clash_cmd(&c, SC_CLASH_STAMP, 0, t + 1 + cfg.stamp_cooldown));
    for (uint32_t k = 2; k < 8; k++) sc_clash_cmd(&c, SC_CLASH_STAMP, 0, t + k * 100);
    CHECK("clash: stamps capped per round", c.stamps == cfg.max_stamps);
    sc_clash_take_cues(&c);
    t = t + 900;
    CHECK("clash: reload cues and rewinds", sc_clash_cmd(&c, SC_CLASH_CMD_RELOAD, 0, t) && c.state == SC_CLASH_RELOAD
          && sc_clash_take_cues(&c) == SC_CUE_RELOAD && !sc_clash_cmd(&c, SC_CLASH_STAMP, 0, t + 1));
    sc_clash_step(&c, t + cfg.reload_ticks);
    CHECK("clash: pulled up, round timer restarted", c.state == SC_CLASH_PLAYING && c.t0 == t + cfg.reload_ticks
          && sc_clash_take_cues(&c) == SC_CUE_ROUND_START);
    for (int k = 0; k < 5; k++) { sc_clash_cmd(&c, SC_CLASH_CMD_RELOAD, 0, c.t0 + 1); sc_clash_step(&c, c.t0 + cfg.reload_ticks + 1); }
    CHECK("clash: reloads capped per round", c.reloads == cfg.max_reloads && c.state == SC_CLASH_PLAYING);
    sc_clash_take_cues(&c);
    sc_clash_step(&c, c.t0 + cfg.round_ticks);
    CHECK("clash: round ends, judge", c.state == SC_CLASH_JUDGE && sc_clash_take_cues(&c) == SC_CUE_ROUND_END
          && !sc_clash_cmd(&c, SC_CLASH_VERDICT, 3, c.t0));
    CHECK("clash: verdict scores, next round, other side, limits reset", sc_clash_cmd(&c, SC_CLASH_VERDICT, 1, c.t0 + 1)
          && c.wins[1] == 1 && c.round == 1 && c.side == 1 && c.state == SC_CLASH_ARMED && !c.stamps && !c.reloads);
    for (int r = 0; r < 6; r++) { sc_clash_step(&c, c.t0 + cfg.arm_ticks + cfg.round_ticks); sc_clash_cmd(&c, SC_CLASH_VERDICT, r & 1 ? 2 : 1, c.t0); }
    CHECK("clash: ties and side B's wins knock no one out: rounds go on past any cap", c.state == SC_CLASH_ARMED
          && c.round == 7 && c.draws == 3 && c.wins[1] == 4 && !c.wins[0]);
    for (int r = 0; r < (int)SC_CLASH_CREW; r++) { sc_clash_step(&c, c.t0 + cfg.arm_ticks + cfg.round_ticks); sc_clash_cmd(&c, SC_CLASH_VERDICT, 0, c.t0); }
    CHECK("clash: side A's third win knocks out the crew -> done, START again allowed", c.state == SC_CLASH_DONE
          && c.wins[0] == SC_CLASH_CREW && c.round == 9
          && sc_clash_cmd(&c, SC_CLASH_START, 0, c.t0 + 1) && !c.wins[1] && c.state == SC_CLASH_ARMED);
    CHECK("clash: abort -> idle, cues dropped", sc_clash_cmd(&c, SC_CLASH_ABORT, 0, c.t0 + 2) && c.state == SC_CLASH_IDLE
          && !sc_clash_take_cues(&c));
    static sc_clash r1, r2;
    uint32_t d1 = clash_replay(&r1), d2 = clash_replay(&r2);
    CHECK("clash: deterministic replay", d1 == d2 && r1.round == 2 && !r1.wins[0] && r1.wins[1] == 1   // tick-400 verdict
          && r1.draws == 1 && r1.state == SC_CLASH_PLAYING && r1.rejected == 2 && r1.nlog == 10);      // refused mid-round
    sc_clash_cmd(&r2, SC_CLASH_STAMP, 0, 5001);
    CHECK("clash: digest sees a difference", sc_clash_digest(&r2) != d1);

    static sc_evq q; static sc_engine e; int16_t out[SC_BLOCK]; sc_evq_init(&q);   // through the engine
    sc_engine_init(&e, 44100, 12000, &q, 0, dub_buf, 1024);
    sc_event start = { 0, SC_EV_CLASH, 0, 0, SC_CLASH_START, 0, SC_TRACK_GLOBAL };
    sc_evq_push(&q, &start);
    while (e.clash.state != SC_CLASH_PLAYING) sc_engine_render(&e, out, SC_BLOCK);
    sc_event on = { 0, SC_EV_NOTE_ON, 0, 0, 60, 100, SC_TRACK_SYNTH }; on.tick = e.clock.tick; sc_evq_push(&q, &on);
    sc_engine_render(&e, out, SC_BLOCK);
    sc_event stamp = { e.clock.tick, SC_EV_CLASH, 0, 0, SC_CLASH_STAMP, 0, SC_TRACK_GLOBAL }; sc_evq_push(&q, &stamp);
    sc_engine_render(&e, out, SC_BLOCK);
    CHECK("clash: engine stamp with no bank refused before the clash spends it", !e.clash.stamps && e.clash.no_slot == 1 && !e.shot.rejected);
    sc_event rl = { e.clock.tick, SC_EV_CLASH, 0, 0, SC_CLASH_CMD_RELOAD, 0, SC_TRACK_GLOBAL }; sc_evq_push(&q, &rl);
    for (int b = 0; b < 4; b++) sc_engine_render(&e, out, SC_BLOCK);
    CHECK("clash: engine reload releases the voices (ramped)", e.clash.state == SC_CLASH_RELOAD && sc_synth_quiet(&e.synth) && !e.hold);
    sc_evq_push(&q, &on); sc_evq_push(&q, &rl);
    sc_engine_panic(&e);
    sc_engine_render(&e, out, SC_BLOCK);
    CHECK("clash: panic resets to idle, drains, silent", e.clash.state == SC_CLASH_IDLE && !e.clash.rejected && !e.clash.stamps
          && !sc_evq_count(&q) && sc_synth_quiet(&e.synth) && panic_settled(&e, out));
}

static void play_until(sc_engine *e, uint8_t state, int16_t *out)   // bounded: at most ~72 s of blocks (a 16-bar round is 32 s)
{
    for (int b = 0; b < 100000 && e->clash.state != state; b++) sc_engine_render(e, out, SC_BLOCK);
}

static void test_clash_stamp(void)   // after test_bank: bank_raw holds the baked fixture
{
    static sc_midi_router r; static sc_engine e; int16_t out[SC_BLOCK];
    sc_bank ok, none; sc_bank_load(&ok, bank_raw, SC_RIDDIM_BYTES); sc_bank_load(&none, 0, 0);
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &ok);
    CHECK("stamp slot: out of range refused, kept", !sc_engine_clash_stamp_slot(&e, SC_RIDDIM_COUNT, 127)
          && e.clash.cfg.stamp_idx == 0 && sc_engine_clash_stamp_slot(&e, SC_RIDDIM_KICK, 0) && e.clash.cfg.stamp_vel == 1
          && sc_engine_clash_stamp_slot(&e, SC_RIDDIM_KICK, 200) && e.clash.cfg.stamp_vel == 127);
    #define CC10(cc, v) sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB9, (cc), (v))
    CC10(SC_CC_CLASH_START, 127); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("e2e: ch10 CC102 starts the clash", e.clash.state == SC_CLASH_ARMED);
    CC10(SC_CC_CLASH_START, 0); sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB0, SC_CC_CLASH_ABORT, 127);
    sc_engine_render(&e, out, SC_BLOCK);
    CHECK("e2e: CC release and other tracks' CCs do nothing", e.clash.state == SC_CLASH_ARMED && !e.clash.rejected);
    play_until(&e, SC_CLASH_PLAYING, out);
    CC10(SC_CC_CLASH_STAMP, 127); sc_engine_render(&e, out, SC_BLOCK);
    int any = 0; for (unsigned i = 0; i < SC_BLOCK; i++) any |= out[i];
    CHECK("e2e: stamp fires the kick", e.clash.state == SC_CLASH_PLAYING && e.clash.stamps == 1 && e.shot.played == 1 && any);
    for (int b = 0; b < 720; b++) sc_engine_render(&e, out, SC_BLOCK);         // past the stamp cooldown (0.5 s)
    sc_engine_bank(&e, &none);
    CC10(SC_CC_CLASH_STAMP, 127); sc_engine_render(&e, out, SC_BLOCK);
    any = 0; for (unsigned i = 0; i < SC_BLOCK; i++) any |= out[i];
    CHECK("stamp slot: empty bank -> refused, silent, budget kept", e.clash.no_slot == 1 && e.clash.stamps == 1
          && e.shot.played == 1 && !any && sc_shot_quiet(&e.shot));
    sc_engine_bank(&e, &ok); e.clash.cfg.stamp_idx = 200;                    // a slot set before a smaller bank
    CC10(SC_CC_CLASH_STAMP, 127); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("stamp slot: out of the loaded bank -> refused", e.clash.no_slot == 2 && e.clash.stamps == 1 && e.shot.played == 1);
    e.clash.cfg.stamp_idx = SC_RIDDIM_KICK;
    CC10(SC_CC_CLASH_RELOAD, 127); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("e2e: CC103 reloads", e.clash.state == SC_CLASH_RELOAD && e.clash.reloads == 1);
    play_until(&e, SC_CLASH_JUDGE, out);
    CC10(SC_CC_CLASH_VERDICT, 1); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("e2e: round plays out, CC105 = 1 scores side B", e.clash.wins[1] == 1 && e.clash.round == 1
          && e.clash.state == SC_CLASH_ARMED);
    sc_midi_set_track_chan(&r, SC_TRACK_SHOT, 3);                              // clash CCs follow the track
    sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB3, SC_CC_CLASH_ABORT, 127); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("e2e: remapped track, CC106 on its new channel aborts", e.clash.state == SC_CLASH_IDLE);
    CC10(SC_CC_CLASH_START, 127); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("e2e: ch10 no longer the clash's", e.clash.state == SC_CLASH_IDLE);
    sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB3, SC_CC_CLASH_START, 127);
    sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB3, SC_CC_ALL_SOUND_OFF, 0); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("e2e: CC120 panic resets the clash, silent", e.clash.state == SC_CLASH_IDLE && e.hold && panic_settled(&e, out));
    #undef CC10
}

static uint32_t rid_clips;
static int16_t rid_run(sc_riddim *d, uint32_t samples, int16_t *last)   // mix into silence; the peak |x|
{
    int16_t o[SC_BLOCK]; int16_t peak = 0;
    for (uint32_t done = 0; done < samples; done += SC_BLOCK) {
        memset(o, 0, sizeof o); sc_riddim_mix(d, o, SC_BLOCK, &rid_clips);
        for (unsigned i = 0; i < SC_BLOCK; i++) { int16_t a = o[i] < 0 ? (int16_t)-o[i] : o[i]; if (a > peak) peak = a; }
        if (last) *last = o[SC_BLOCK - 1];
    }
    return peak;
}

static void test_riddim(void)   // after test_bank: bank_raw holds the baked fixture (KICK one-shot, SKANK loop)
{
    static sc_riddim d; static sc_midi_router r; static sc_engine e; int16_t out[SC_BLOCK], last; char s[SC_STATUS_LEN];
    sc_bank ok, none; sc_bank_load(&ok, bank_raw, SC_RIDDIM_BYTES); sc_bank_load(&none, 0, 0);
    sc_riddim_init(&d, 44100); sc_riddim_bank(&d, &none);
    sc_hud_riddim(s, &d); CHECK("riddim: empty bank -> none", d.idx == SC_RIDDIM_NONE && !strcmp(s, "RID NONE"));
    sc_riddim_start(&d);
    CHECK("riddim: start without one counted, silent", d.missing == 1 && d.state == SC_RID_STOP && !rid_run(&d, 256, 0));
    sc_riddim_bank(&d, &ok);
    CHECK("riddim: bank's first loop is the riddim", d.idx == SC_RIDDIM_SKANK);
    CHECK("riddim: select checks the bank", !sc_riddim_select(&d, SC_RIDDIM_COUNT) && d.idx == SC_RIDDIM_SKANK
          && sc_riddim_select(&d, SC_RIDDIM_KICK) && sc_riddim_select(&d, SC_RIDDIM_SKANK));
    sc_riddim_start(&d);
    int16_t play = rid_run(&d, 4096, 0);
    sc_hud_riddim(s, &d);
    CHECK("riddim: plays the loop", d.state == SC_RID_PLAY && d.starts == 1 && d.deck.loop && play > 0 && !strcmp(s, "RID1 PLAY"));
    sc_riddim_pull(&d);
    CHECK("riddim: pull closes the filter", d.state == SC_RID_PULL && d.pulls == 1 && d.lp.target == SC_RIDDIM_LP_PULL);
    sc_hud_fx(s, &d); CHECK("hud: fx while pulled", !strcmp(s, "PRE50 LP3"));
    rid_run(&d, SC_RIDDIM_FADE - 256, 0);
    int16_t tail = rid_run(&d, 256, 0);
    CHECK("riddim: pull fades (no jump at its end)", tail < play / 8 + 1);
    rid_run(&d, 8192, &last);
    CHECK("riddim: pulled -> silent, deck stopped, waits", d.state == SC_RID_PULL && sc_riddim_quiet(&d) && !last
          && !rid_run(&d, 256, 0));
    sc_riddim_pull(&d); CHECK("riddim: pull twice counts once", d.pulls == 1);
    sc_riddim_start(&d); rid_run(&d, SC_BLOCK, 0);
    CHECK("riddim: restart from the top, filter reopens", d.state == SC_RID_PLAY && d.starts == 2 && d.deck.active
          && d.lp.target == SC_RIDDIM_LP_OPEN);
    sc_hud_fx(s, &d); CHECK("hud: fx open", !strcmp(s, "PRE50 LP100"));
    sc_riddim_stop(&d); rid_run(&d, SC_RIDDIM_FADE + 8192, &last);
    CHECK("riddim: stop fades to STOP", d.state == SC_RID_STOP && sc_riddim_quiet(&d) && !last);
    sc_riddim_start(&d); rid_run(&d, 512, 0); sc_riddim_silence(&d);
    CHECK("riddim: silence is immediate", d.state == SC_RID_STOP && sc_riddim_quiet(&d) && !rid_run(&d, 256, 0));
    // the low-pass has no dead band: a constant loop settles to the same level, open or nearly closed
    static uint32_t dc_raw[8];
    uint8_t *b8 = (uint8_t *)dc_raw; static const uint8_t head[24] = { 'S','C','R','B', 1,0, 1,0, 32,0,0,0,
                                                                       24,0,0,0, 4,0,0,0, 0x44,0xAC, 1,0 };
    memcpy(b8, head, 24); for (int i = 0; i < 4; i++) { b8[24 + 2 * i] = 0xE8; b8[25 + 2 * i] = 0x03; }   // 1000
    sc_bank dc; CHECK("riddim: dc bank loads", sc_bank_load(&dc, dc_raw, 32) == SC_BANK_OK);
    int16_t open, closed;
    sc_riddim_bank(&d, &dc); sc_riddim_start(&d); rid_run(&d, 8192, &open);
    sc_riddim_set_cut(&d, 0); rid_run(&d, 44100, &closed);
    CHECK("riddim: low-pass settles exactly (no DC offset)", open > 400 && closed == open && d.cut == SC_RIDDIM_LP_MIN);
    sc_riddim_set_pre(&d, 0); rid_run(&d, 44100, &last);
    CHECK("riddim: preamp to 0 is silent", !last);
    int16_t cap, ref, low, lowd;   // auto-duck: a ceiling at the CC 107 = 32 level, not a cut
    sc_riddim_set_pre(&d, 32767); sc_riddim_duck(&d, 1); rid_run(&d, 44100, &cap);
    sc_riddim_duck(&d, 0); sc_riddim_set_pre(&d, SC_RIDDIM_DUCK_Q15); rid_run(&d, 44100, &ref);
    CHECK("riddim duck: caps CC107 127 at the CC107 32 level", cap == ref && cap && d.duck.target == SC_Q15_ONE
          && sc_ramp_gain(&d.duck) == SC_Q15_ONE && SC_RIDDIM_DUCK_Q15 == sc_riddim_cc_q15(32));
    sc_riddim_set_pre(&d, sc_riddim_cc_q15(16)); rid_run(&d, 44100, &low);
    sc_riddim_duck(&d, 1); rid_run(&d, 44100, &lowd);
    CHECK("riddim duck: CC107 below 32 untouched", low == lowd && low && low < ref && d.pre.target == sc_riddim_cc_q15(16));
    sc_riddim_silence(&d);
    CHECK("riddim duck: silence reopens it at once", d.duck.target == SC_Q15_ONE && sc_ramp_gain(&d.duck) == SC_Q15_ONE);
    // the engine: clash cues drive it, CCs 107/108 set its FX, abort and CC 120 stop it
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &ok);
    CHECK("engine riddim: index from the bank", e.riddim.idx == SC_RIDDIM_SKANK && !sc_engine_riddim(&e, 200)
          && sc_engine_riddim(&e, SC_RIDDIM_SKANK));
    #define CC10(cc, v) sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB9, (cc), (v))
    CC10(SC_CC_RIDDIM_PRE, 127); CC10(SC_CC_RIDDIM_CUT, 64); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("engine riddim: CC107 preamp, CC108 cutoff", e.riddim.pre.target == 32767 && e.riddim.cut == 16384);
    CC10(SC_CC_CLASH_START, 127); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("engine riddim: armed, not yet playing", e.riddim.state == SC_RID_STOP && !e.riddim.starts);
    play_until(&e, SC_CLASH_PLAYING, out); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("engine riddim: round start plays it", e.riddim.state == SC_RID_PLAY && e.riddim.starts == 1);
    CC10(SC_CC_CLASH_RELOAD, 127); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("engine riddim: reload pulls it", e.riddim.state == SC_RID_PULL && e.riddim.pulls == 1);
    play_until(&e, SC_CLASH_PLAYING, out); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("engine riddim: pulled up, it restarts", e.riddim.state == SC_RID_PLAY && e.riddim.starts == 2
          && e.riddim.lp.target == 16384);
    play_until(&e, SC_CLASH_JUDGE, out);
    for (int b = 0; b < 600; b++) sc_engine_render(&e, out, SC_BLOCK);
    CHECK("engine riddim: round end fades it out", e.riddim.state == SC_RID_STOP && sc_riddim_quiet(&e.riddim));
    CC10(SC_CC_CLASH_VERDICT, 0); play_until(&e, SC_CLASH_PLAYING, out); sc_engine_render(&e, out, SC_BLOCK);
    CC10(SC_CC_CLASH_ABORT, 127); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("engine riddim: abort fades it", e.clash.state == SC_CLASH_IDLE && e.riddim.state == SC_RID_FADE);
    CC10(SC_CC_CLASH_START, 127); play_until(&e, SC_CLASH_PLAYING, out); sc_engine_render(&e, out, SC_BLOCK);
    CC10(SC_CC_ALL_SOUND_OFF, 0); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("engine riddim: CC120 panic silences it", e.riddim.state == SC_RID_STOP && sc_riddim_quiet(&e.riddim)
          && e.clash.state == SC_CLASH_IDLE && panic_settled(&e, out));
    uint32_t sig = sc_hud_riddim_sig(&e.riddim); e.riddim.state = SC_RID_PLAY;
    CHECK("hud: riddim signature follows its state", sig != sc_hud_riddim_sig(&e.riddim));
    #undef CC10
}

static void test_clash_rules(void)   // repeat riddims, hype penalties, dubplate stamp metadata, their HUD lines
{
    static sc_clash c; sc_clash_cfg cfg; char s[SC_STATUS_LEN]; sc_clash_defaults(&cfg);
    cfg.riddim = 3; cfg.stamp_idx = 5;
    sc_clash_init(&c, &cfg);
    sc_hud_repeat(s, &c); CHECK("hud: repeat blank before any", !s[0]);
    sc_hud_dub(s, &c); CHECK("hud: dub blank before any stamp", !s[0]);
    uint32_t sig0 = sc_hud_sig(&(sc_midi_router){0}, &c, 0);
    sc_clash_cmd(&c, SC_CLASH_START, 0, 0); sc_clash_step(&c, cfg.arm_ticks);
    CHECK("rules: first play of a riddim, no penalty", c.state == SC_CLASH_PLAYING && !c.repeats && !c.pen[0]);
    uint32_t t = c.t0 + 1;
    CHECK("rules: stamp accepted", sc_clash_cmd(&c, SC_CLASH_STAMP, 0, t) && c.ndub == 1);
    CHECK("rules: dub metadata", c.dub.tick == t && c.dub.round == 0 && c.dub.side == 0 && c.dub.riddim == 3
          && c.dub.slot == 5 && c.dub.excl);
    sc_hud_dub(s, &c); CHECK("hud: dub line", !strcmp(s, "DUB R3 S5 A EXCL"));
    sc_clash_cmd(&c, SC_CLASH_CMD_RELOAD, 0, t + 1); sc_clash_step(&c, t + 1 + cfg.reload_ticks);
    CHECK("rules: a pull-up restart is no repeat", c.state == SC_CLASH_PLAYING && !c.repeats);
    sc_clash_step(&c, c.t0 + cfg.round_ticks); sc_clash_cmd(&c, SC_CLASH_VERDICT, 0, c.t0);
    sc_clash_step(&c, c.t0 + cfg.arm_ticks);
    CHECK("rules: side B repeats the riddim: B penalised", c.state == SC_CLASH_PLAYING && c.side == 1 && c.repeats == 1
          && c.pen[0] == 0 && c.pen[1] == 1);
    sc_hud_repeat(s, &c); CHECK("hud: repeat line", !strcmp(s, "RPT 1 PEN 0-1"));
    sc_clash_cmd(&c, SC_CLASH_STAMP, 0, c.t0 + 1);
    CHECK("rules: B stamps A's plate: not exclusive", c.ndub == 2 && c.dub.side == 1 && c.dub.round == 1 && !c.dub.excl);
    sc_hud_dub(s, &c); CHECK("hud: dub line, not exclusive", !strcmp(s, "DUB R3 S5 B"));
    c.cfg.stamp_idx = 6; sc_clash_cmd(&c, SC_CLASH_STAMP, 0, c.t0 + 1 + cfg.stamp_cooldown);
    CHECK("rules: a fresh plate is exclusive", c.dub.slot == 6 && c.dub.excl && c.ndub == 3);
    CHECK("hud: sig follows repeats and stamps", sc_hud_sig(&(sc_midi_router){0}, &c, c.t0) != sig0);
    c.cfg.riddim = SC_CLASH_NO_RIDDIM;
    sc_clash_step(&c, c.t0 + cfg.round_ticks); sc_clash_cmd(&c, SC_CLASH_VERDICT, 2, c.t0); sc_clash_step(&c, c.t0 + cfg.arm_ticks);
    CHECK("rules: no riddim, untracked", c.state == SC_CLASH_PLAYING && c.repeats == 1);
    sc_clash_cmd(&c, SC_CLASH_STAMP, 0, c.t0 + 1); sc_hud_dub(s, &c);
    CHECK("hud: dub line without a riddim", !strcmp(s, "DUB R- S6 A"));
    c.cfg.riddim = 3; c.cfg.repeat_pen = 200; c.pen[1] = 100;
    sc_clash_step(&c, c.t0 + cfg.round_ticks); sc_clash_cmd(&c, SC_CLASH_VERDICT, 0, c.t0); sc_clash_step(&c, c.t0 + cfg.arm_ticks);
    CHECK("rules: penalty saturates", c.side == 1 && c.pen[1] == 255 && c.repeats == 2);
    uint32_t d = sc_clash_digest(&c); c.dub.excl ^= 1u;
    CHECK("rules: digest covers the dub", sc_clash_digest(&c) != d);
    sc_clash_cmd(&c, SC_CLASH_ABORT, 0, c.t0 + 1); sc_clash_cmd(&c, SC_CLASH_START, 0, c.t0 + 2);
    CHECK("rules: a new clash clears repeats, penalties, plates", !c.repeats && !c.pen[0] && !c.pen[1] && !c.ndub
          && !c.played[0] && !c.plates[0][0]);
    sc_clash_reset(&c); CHECK("rules: reset clears them too", !c.ndub && !c.repeats);
    // the engine keeps the clash's riddim in step with its deck
    static sc_midi_router r; static sc_engine e; int16_t out[SC_BLOCK];
    sc_bank ok, none; sc_bank_load(&ok, bank_raw, SC_RIDDIM_BYTES); sc_bank_load(&none, 0, 0);
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024);
    sc_engine_bank(&e, &none); CHECK("engine rules: empty bank, no riddim tracked", e.clash.cfg.riddim == SC_CLASH_NO_RIDDIM);
    sc_engine_bank(&e, &ok); CHECK("engine rules: bank's riddim tracked", e.clash.cfg.riddim == SC_RIDDIM_SKANK);
    sc_engine_riddim(&e, SC_RIDDIM_KICK); CHECK("engine rules: select follows", e.clash.cfg.riddim == SC_RIDDIM_KICK);
    sc_engine_riddim(&e, SC_RIDDIM_SKANK);
    #define CC10(cc, v) sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB9, (cc), (v))
    CC10(SC_CC_CLASH_START, 127); play_until(&e, SC_CLASH_PLAYING, out);
    CC10(SC_CC_CLASH_STAMP, 127); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("engine rules: CC104 stamp records the plate", e.clash.ndub == 1 && e.clash.dub.riddim == SC_RIDDIM_SKANK
          && e.clash.dub.slot == e.clash.cfg.stamp_idx && e.clash.dub.excl);
    play_until(&e, SC_CLASH_JUDGE, out); CC10(SC_CC_CLASH_VERDICT, 1); play_until(&e, SC_CLASH_PLAYING, out);
    CHECK("engine rules: one riddim, round 2 is a repeat", e.clash.repeats == 1 && e.clash.pen[1] == 1);
    CC10(SC_CC_ALL_SOUND_OFF, 0); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("engine rules: CC120 panic clears them", !e.clash.repeats && !e.clash.ndub && e.clash.state == SC_CLASH_IDLE);
    #undef CC10
}

static void test_clash_select(void)   // riddim / slot selection, their HUD and callout lines
{
    sc_clash_cfg cfg; char s[SC_STATUS_LEN], b[SC_STATUS_LEN]; sc_clash_defaults(&cfg);
    static sc_clash c; sc_clash_init(&c, &cfg);
    sc_hud_title(s, &c); CHECK("hud: idle, READY", !strcmp(s, "READY"));
    sc_clash_cmd(&c, SC_CLASH_START, 0, 0);
    sc_hud_title(s, &c); CHECK("hud: round title by side", !strcmp(s, "ROUND 1  SIDE A"));
    sc_say_dub(s, b, &c); CHECK("say: dub blank before a stamp", !s[0] && !b[0]);
    c.cfg.riddim = 2; c.cfg.stamp_idx = 1; sc_clash_step(&c, cfg.arm_ticks); sc_clash_cmd(&c, SC_CLASH_STAMP, 0, c.t0 + 1);
    sc_say_dub(s, b, &c); CHECK("say: dub in full words", !strcmp(s, "DUB SIDE A EXCLUSIVE") && !strcmp(b, "RIDDIM 2 SLOT 1"));
    c.cfg.riddim = SC_CLASH_NO_RIDDIM; c.dub.riddim = SC_CLASH_NO_RIDDIM; c.dub.excl = 0;
    sc_say_dub(s, b, &c); CHECK("say: dub without a riddim", !strcmp(s, "DUB SIDE A") && !strcmp(b, "RIDDIM NONE SLOT 1"));
    CHECK("select: not mid-round", !sc_clash_can_select(&c));
    // the engine: SEL commands through the keys path (SC_EV_CLASH), against its bank
    static sc_midi_router r; static sc_engine e; int16_t out[SC_BLOCK]; sc_bank ok;
    sc_bank_load(&ok, bank_raw, SC_RIDDIM_BYTES);
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &ok);
    #define SEL(cmd, i) do { sc_event v = { e.clock.tick, SC_EV_CLASH, 0, 0, (cmd), (i), SC_TRACK_SHOT }; \
                             sc_evq_push(&r.in, &v); sc_engine_render(&e, out, SC_BLOCK); } while (0)
    SEL(SC_CLASH_SEL_RIDDIM, SC_RIDDIM_KICK);
    CHECK("engine select: idle riddim taken, the clash follows", e.riddim.idx == SC_RIDDIM_KICK && e.clash.cfg.riddim == SC_RIDDIM_KICK && !e.clash.rejected);
    SEL(SC_CLASH_SEL_SLOT, SC_RIDDIM_SKANK);   // a loop: no stamp (it would run on past the round)
    CHECK("engine select: a loop slot refused as NO SLOT, the one-shot kept", e.clash.cfg.stamp_idx == SC_RIDDIM_KICK
          && e.clash.rejected == 1 && e.clash.no_slot == 1);
    SEL(SC_CLASH_SEL_SLOT, 200);
    CHECK("engine select: slot out of the bank refused as NO SLOT", e.clash.cfg.stamp_idx == SC_RIDDIM_KICK && e.clash.rejected == 2 && e.clash.no_slot == 2);
    SEL(SC_CLASH_SEL_RIDDIM, 200);
    CHECK("engine select: riddim out of the bank refused", e.riddim.idx == SC_RIDDIM_KICK && e.clash.rejected == 3);
    SEL(SC_CLASH_START, 0); play_until(&e, SC_CLASH_PLAYING, out);
    SEL(SC_CLASH_SEL_RIDDIM, SC_RIDDIM_SKANK);
    CHECK("engine select: riddim refused mid-round", e.riddim.idx == SC_RIDDIM_KICK && e.clash.rejected == 4);
    SEL(SC_CLASH_SEL_SLOT, 0);
    CHECK("engine select: slot taken mid-round", e.clash.cfg.stamp_idx == 0 && e.clash.rejected == 4);
    play_until(&e, SC_CLASH_JUDGE, out); SEL(SC_CLASH_SEL_RIDDIM, SC_RIDDIM_SKANK);
    CHECK("engine select: riddim taken between rounds", e.riddim.idx == SC_RIDDIM_SKANK && e.clash.cfg.riddim == SC_RIDDIM_SKANK);
    SEL(SC_CLASH_VERDICT, 0); play_until(&e, SC_CLASH_PLAYING, out);
    CHECK("engine select: a new riddim is no repeat", !e.clash.repeats);
    sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB9, SC_CC_ALL_SOUND_OFF, 0); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("engine select: panic keeps riddim, slot", e.clash.state == SC_CLASH_IDLE && !e.clash.rejected
          && e.clash.cfg.riddim == SC_RIDDIM_SKANK && e.clash.cfg.stamp_idx == 0);
    #undef SEL
}

static int voices_on(const sc_engine *e) { int n = 0; for (unsigned i = 0; i < SC_VOICES; i++) n += e->synth.v[i].active; return n; }

static void test_route_cmds(void)   // the settings/command path: main-loop queue -> sc_midi_merge in the render
{
    static sc_midi_router r; static sc_engine e; static sc_evq kq; int16_t out[SC_BLOCK]; sc_event c;
    sc_bank ok; sc_bank_load(&ok, bank_raw, SC_RIDDIM_BYTES);
    sc_midi_init(&r, 0x07, 0, 0xFFFF); sc_evq_init(&kq);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &ok);
    #define RUN(blocks) for (int b_ = 0; b_ < (blocks); b_++) { sc_midi_merge(&r, &kq, e.clock.tick); sc_engine_render(&e, out, SC_BLOCK); }
    sc_midi_ingress(&r, SC_PORT_USB, 0, 0x90, 60, 100); RUN(4);
    CHECK("route cmd: saw holds a ch1 note", voices_on(&e) == 1);
    c = sc_midi_route_cmd(SC_TRACK_SYNTH, 1); sc_evq_push(&kq, &c);
    sc_event key = { 0, SC_EV_NOTE_ON, 0, 0, 64, 90, SC_TRACK_SYNTH }; sc_evq_push(&kq, &key);   // a key after it
    sc_midi_merge(&r, &kq, e.clock.tick);
    CHECK("route cmd: applied in the merge, not queued; key stamped behind the notes-off",
          r.track_chan[SC_TRACK_SYNTH] == 1 && sc_evq_count(&r.in) == 2 && sc_evq_peek(&r.in)->type == SC_EV_CC
          && r.in.buf[(r.in.h.tail + 1u) % SC_EVQ_LEN].tick == e.clock.tick);
    RUN(4);
    sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0x80, 60, 0); RUN(1);
    CHECK("route cmd: remap faded the held note, its late note-off is unrouted", r.filtered == 1 && voices_on(&e) == 1);
    sc_event koff = key; koff.type = SC_EV_NOTE_OFF; sc_evq_push(&kq, &koff); RUN(4);
    CHECK("route cmd: no stuck notes", sc_synth_quiet(&e.synth));
    sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0x91, 62, 100); RUN(2);
    CHECK("route cmd: the new channel plays", voices_on(&e) == 1);
    c = sc_midi_follow_cmd(5, SC_TRACK_SHOT); sc_evq_push(&kq, &c); RUN(4);
    CHECK("follow cmd: set, held note released", r.auto_chan == 5 && r.active == SC_TRACK_SHOT && sc_synth_quiet(&e.synth));
    sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0x95, SC_SHOT_NOTE0 + SC_RIDDIM_SKANK, 100); RUN(8);
    CHECK("follow cmd: the follow channel plays the active track (a loop)", e.shot.active && e.shot.loop);
    sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB5, SC_CC_CLASH_START, 127); RUN(1);
    CHECK("follow cmd: clash CCs follow it too", e.clash.state == SC_CLASH_ARMED);
    c = sc_midi_follow_cmd(5, SC_TRACK_SYNTH); sc_evq_push(&kq, &c); RUN(4);
    CHECK("follow cmd: switching the active track stops the loop", sc_shot_quiet(&e.shot) && r.active == SC_TRACK_SYNTH);
    uint32_t q0 = sc_evq_count(&r.in);
    c = sc_midi_route_cmd(SC_TRACK_COUNT, 0); sc_evq_push(&kq, &c);
    c = sc_midi_route_cmd(SC_TRACK_SHOT, 16); sc_evq_push(&kq, &c);
    c = sc_midi_follow_cmd(SC_CHAN_OMNI, SC_TRACK_SHOT); sc_evq_push(&kq, &c);
    sc_midi_merge(&r, &kq, e.clock.tick);
    CHECK("route cmd: bad commands refused, nothing posted", r.cmd_refused == 3 && sc_evq_count(&r.in) == q0
          && r.track_chan[SC_TRACK_SHOT] == SC_SHOT_CHAN_DEFAULT && r.auto_chan == 5);
    c = sc_midi_route_cmd(SC_TRACK_SHOT, SC_CHAN_OFF); sc_evq_push(&kq, &c);
    c = sc_midi_follow_cmd(SC_CHAN_OFF, SC_TRACK_SYNTH); sc_evq_push(&kq, &c);
    c = sc_midi_route_cmd(SC_TRACK_SYNTH, SC_CHAN_OMNI); sc_evq_push(&kq, &c); RUN(2);
    CHECK("route cmd: OFF and OMNI through the path", route(&r, 0x99, 36) == SC_TRACK_SYNTH && route(&r, 0x95, 36) == SC_TRACK_SYNTH
          && route(&r, 0xB9, SC_CC_ALL_NOTES_OFF) == SC_TRACK_GLOBAL);
    CHECK("route cmd: 12-byte events, nothing dropped", sizeof(sc_event) == 12 && !r.in.h.dropped && !kq.h.dropped);
    #undef RUN
}

static void test_status(void)   // the screen's status lines
{
    static sc_midi_router r; static sc_clash c; char s[SC_STATUS_LEN];
    sc_midi_init(&r, 0x07, 0, 0xFFFF); sc_clash_init(&c, 0);
    sc_status_channels(s, &r);  CHECK("status: default channels", !strcmp(s, "CH * 10"));
    sc_midi_set_track_chan(&r, SC_TRACK_SYNTH, 0); sc_midi_set_track_chan(&r, SC_TRACK_SHOT, SC_CHAN_OFF);
    sc_midi_set_auto(&r, 15, SC_TRACK_SHOT);
    sc_status_channels(s, &r);  CHECK("status: remapped, off, follow", !strcmp(s, "CH 1 - F16D"));
    uint32_t sig = sc_status_sig(&r, &c);
    sc_status_clash(s, &c);     CHECK("status: clash idle", !strcmp(s, "CLASH -"));
    sc_status_counts(s, &c);    CHECK("status: no counts while idle", !s[0]);
    sc_clash_cmd(&c, SC_CLASH_START, 0, 0); sc_clash_step(&c, 96);
    sc_clash_cmd(&c, SC_CLASH_STAMP, 0, 100); sc_clash_cmd(&c, SC_CLASH_CMD_RELOAD, 0, 130);
    sc_status_clash(s, &c);     CHECK("status: round, side, state", !strcmp(s, "R1A RELD"));
    sc_status_counts(s, &c);    CHECK("status: reloads, stamps, score", !strcmp(s, "RL1 ST1 0-0"));
    CHECK("status: signature follows the clash", sc_status_sig(&r, &c) != sig);
    sc_clash_step(&c, 154 + 16 * 96); sc_clash_cmd(&c, SC_CLASH_VERDICT, 1, 2000);
    sc_status_clash(s, &c);     CHECK("status: next round, other side", !strcmp(s, "R2B ARM"));
    c.state = SC_CLASH_DONE; c.wins[0] = 12; c.wins[1] = 3;
    sc_status_clash(s, &c);     CHECK("status: done, score", !strcmp(s, "DONE 12-3"));
    c.wins[0] = c.wins[1] = c.reloads = c.stamps = 255;
    sc_status_counts(s, &c);    CHECK("status: longest line fits", strlen(s) < SC_STATUS_LEN && !strcmp(s, "RL255 ST255 255-255"));
}

static void test_hud(void)   // the clash page: its lines, its lit buttons, its actions through the keys queue, panic
{
    static sc_midi_router r; static sc_engine e; static sc_evq kq; static sc_clash c; int16_t out[SC_BLOCK];
    char s[SC_STATUS_LEN]; uint32_t den;
    sc_clash_init(&c, 0);
    sc_hud_title(s, &c);  CHECK("hud: idle title", !strcmp(s, "READY"));
    sc_hud_phase(s, &c, 0); CHECK("hud: idle phase", !strcmp(s, "IDLE"));
    CHECK("hud: idle allows only START", sc_hud_allowed(&c) == 1u << SC_HUD_START);
    CHECK("hud: no progress while idle", sc_hud_progress(&c, 50, &den) == 0 && den == 0);
    sc_hud_refusals(s, &c); CHECK("hud: no refusals line", !s[0]);
    sc_clash_cmd(&c, SC_CLASH_START, 0, 0);
    sc_hud_phase(s, &c, 10); CHECK("hud: arming", !strcmp(s, "ARMING") && sc_hud_allowed(&c) == 1u << SC_HUD_ABORT);
    sc_clash_step(&c, 96 + 2 * SC_HUD_BAR + 5);
    sc_hud_title(s, &c);  CHECK("hud: round title", !strcmp(s, "ROUND 1  SIDE A"));
    sc_hud_phase(s, &c, 96 + 2 * SC_HUD_BAR + 5); CHECK("hud: bar 3 of 16", !strcmp(s, "BAR 3/16"));
    CHECK("hud: progress in ticks", sc_hud_progress(&c, 96 + 2 * SC_HUD_BAR + 5, &den) == 2 * SC_HUD_BAR + 5 && den == 16 * SC_HUD_BAR);
    CHECK("hud: playing allows reload, stamp, abort",
          sc_hud_allowed(&c) == (1u << SC_HUD_RELOAD | 1u << SC_HUD_STAMP | 1u << SC_HUD_ABORT));
    uint32_t sig = sc_hud_sig(&r, &c, 96 + 2 * SC_HUD_BAR + 5);
    CHECK("hud: signature steady within a bar", sig == sc_hud_sig(&r, &c, 96 + 2 * SC_HUD_BAR + 90));
    CHECK("hud: signature moves with the bar", sig != sc_hud_sig(&r, &c, 96 + 3 * SC_HUD_BAR + 1));
    c.reloads = c.cfg.max_reloads; c.stamps = c.cfg.max_stamps;
    CHECK("hud: spent limits drop their buttons", sc_hud_allowed(&c) == 1u << SC_HUD_ABORT);
    sc_hud_limits(s, &c); CHECK("hud: limits", !strcmp(s, "RLD 3/3 STP 4/4"));
    c.reloads = c.stamps = c.cfg.max_reloads = c.cfg.max_stamps = c.cfg.stamp_idx = 255;
    sc_hud_limits(s, &c); CHECK("hud: longest limits fit", strlen(s) < SC_STATUS_LEN);
    sc_hud_slot(s, &c, 0); CHECK("hud: longest slot fits, empty", strlen(s) < SC_STATUS_LEN && !strcmp(s, "SLOT 255 V127 EMPTY"));
    c.rejected = 5000; c.no_slot = 5000;
    sc_hud_refusals(s, &c); CHECK("hud: refusals capped and fit", !strcmp(s, "REFUSED 999 NO SLOT 999"));
    c.state = SC_CLASH_DONE; c.wins[0] = 2; c.wins[1] = 1; c.draws = 1;
    sc_hud_title(s, &c);  CHECK("hud: final score", !strcmp(s, "FINAL 2-1 D1"));
    CHECK("hud: an unknown action is refused by the clash", sc_hud_event(SC_HUD_ACTIONS).d1 == 0);
    // the buttons' path: actions -> keys queue -> sc_midi_merge -> the engine's clash, as app.c posts them
    sc_bank empty; sc_bank_load(&empty, 0, 0);
    sc_midi_init(&r, 0x07, 0, 0xFFFF); sc_evq_init(&kq);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &empty);
    #define ACT(a) do { sc_event x_ = sc_hud_event(a); sc_evq_push(&kq, &x_); } while (0)
    #define HRUN(blocks) for (int b_ = 0; b_ < (blocks); b_++) { sc_midi_merge(&r, &kq, e.clock.tick); sc_engine_render(&e, out, SC_BLOCK); }
    #define UNTIL(cond) for (int g_ = 0; g_ < 200000 && !(cond); g_++) { HRUN(1); }
    ACT(SC_HUD_RELOAD); HRUN(2);
    CHECK("hud path: reload while idle refused", e.clash.state == SC_CLASH_IDLE && e.clash.rejected == 1);
    ACT(SC_HUD_START); HRUN(2);
    CHECK("hud path: start arms", e.clash.state == SC_CLASH_ARMED);
    UNTIL(e.clash.state == SC_CLASH_PLAYING);
    ACT(SC_HUD_STAMP); HRUN(2);
    CHECK("hud path: stamp on an empty bank refused as no slot", e.clash.stamps == 0 && e.clash.no_slot == 1);
    ACT(SC_HUD_WIN_A); HRUN(2);
    CHECK("hud path: verdict out of turn refused", e.clash.state == SC_CLASH_PLAYING && e.clash.wins[0] == 0);
    ACT(SC_HUD_RELOAD); HRUN(2);
    CHECK("hud path: reload pulls up", e.clash.state == SC_CLASH_RELOAD && e.clash.reloads == 1);
    UNTIL(e.clash.state == SC_CLASH_JUDGE);
    CHECK("hud path: round reaches judge", e.clash.state == SC_CLASH_JUDGE);
    ACT(SC_HUD_WIN_B); HRUN(2);
    CHECK("hud path: B wins, round 2 arms for side B", e.clash.wins[1] == 1 && e.clash.round == 1 && e.clash.side == 1
          && e.clash.state == SC_CLASH_ARMED);
    ACT(SC_HUD_ABORT); HRUN(2);
    CHECK("hud path: abort to idle", e.clash.state == SC_CLASH_IDLE);
    // panic: CC 120 on any accepted channel resets the clash (state, score, refusals) and the queue drains
    ACT(SC_HUD_START); HRUN(2);
    sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB9, SC_CC_ALL_SOUND_OFF, 0); HRUN(2);
    CHECK("hud path: CC 120 panic resets the clash", e.clash.state == SC_CLASH_IDLE && e.clash.wins[1] == 0
          && e.clash.rejected == 0 && e.clash.no_slot == 0);
    CHECK("hud path: nothing dropped", r.in.h.dropped == 0 && kq.h.dropped == 0);
    #undef ACT
    #undef HRUN
    #undef UNTIL
}

static int max_step16(const int16_t *x, uint32_t n, int16_t prev)   // largest |x[i] - x[i-1]|
{
    int m = 0;
    for (uint32_t i = 0; i < n; i++) { int d = x[i] - prev; if (d < 0) d = -d; if (d > m) m = d; prev = x[i]; }
    return m;
}

static void test_guard(void)   // Slice 5: the bus DC blocker, the cubic soft clip, the dry-clip counter
{
    sc_bus b; int16_t out[SC_BLOCK], v = 10000; int first = 0, settled = 1;
    sc_bus_init(&b); sc_bus_add(&b, loud, &v, 32767);
    for (uint32_t t = 0; t < 44100; t += SC_BLOCK) { sc_bus_render(&b, out, SC_BLOCK); if (!t) first = out[0]; }
    for (int k = 0; k < 4; k++) { sc_bus_render(&b, out, SC_BLOCK); for (unsigned i = 0; i < SC_BLOCK; i++) settled &= !out[i]; }
    CHECK("guard: DC blocker passes a step, settles to exactly 0", first == 9999 && settled && !b.clips && !b.soft);
    v = 0; sc_bus_render(&b, out, SC_BLOCK);
    CHECK("guard: DC blocker step back is bounded, no clip", out[0] < 0 && out[0] >= -10000 && !b.clips);
    uint32_t soft = 0, clips = 0; int mono = 1, sym = 1, prev = -1;
    for (int32_t x = 0; x <= 40000; x += 7) {
        int y = sc_softclip(x, &soft, &clips);
        mono &= y >= prev; sym &= sc_softclip(-x, &soft, &clips) == -y || y == 32767; prev = y;
    }
    CHECK("guard: soft clip monotone, symmetric", mono && sym);
    soft = clips = 0;
    CHECK("guard: soft clip linear below the knee", sc_softclip(SC_SOFT_KNEE, &soft, &clips) == SC_SOFT_KNEE
          && sc_softclip(-20000, &soft, &clips) == -20000 && !soft && !clips);
    int16_t k1 = sc_softclip(32767, &soft, &clips);
    CHECK("guard: knee compresses, counted soft", k1 > SC_SOFT_KNEE && k1 < 32767 && soft == 1 && !clips);
    CHECK("guard: past its range: full scale, counted", sc_softclip(60000, &soft, &clips) == 32767
          && sc_softclip(-60000, &soft, &clips) == -32768 && clips == 2 && soft == 1);
    int16_t d = 30000; uint32_t dc = 0;
    sc_add_sat(&d, 1000, &dc); sc_add_sat(&d, 5000, &dc);
    CHECK("guard: dry add saturates, counted", d == 32767 && dc == 1);
    d = -30000; sc_add_sat(&d, -5000, &dc);
    CHECK("guard: dry add negative clip counted", d == -32768 && dc == 2);
}

static void test_bass(void)
{
    static sc_synth sy; static sc_bass b; int32_t acc[SC_BLOCK]; int16_t o[SC_BLOCK], prev = 0;
    sc_synth_init(&sy, 44100); sc_bass_init(&b, sy.inc_tab);
    CHECK("bass: idle renders nothing", sc_bass_quiet(&b));
    sc_bass_note(&b, 33, 127, 0);
    int peak = 0, step = 0, cross = 0;
    for (uint32_t t = 0; t < 44100; t += SC_BLOCK) {
        memset(acc, 0, sizeof acc); sc_bass_render(&b, acc, SC_BLOCK);
        for (unsigned i = 0; i < SC_BLOCK; i++) { o[i] = (int16_t)acc[i]; int a = o[i] < 0 ? -o[i] : o[i]; if (a > peak) peak = a;
                                                  if (t + i && (o[i] >= 0) != (prev >= 0)) cross++;
                                                  prev = o[i]; }
        int m = max_step16(o, SC_BLOCK, t ? o[0] : 0); if (m > step) step = m;
    }
    CHECK("bass: sine A1 at 55 Hz, under its peak", cross >= 108 && cross <= 112 && peak <= SC_BASS_PEAK + 8 && peak > SC_BASS_PEAK / 2);
    CHECK("bass: attack and decay without a click", step < 160 && b.stage == SC_BASS_DEC);
    sc_bass_note(&b, 45, 127, 1);
    CHECK("bass: slide is legato (no new attack)", b.stage == SC_BASS_DEC && b.inc != b.tgt && b.notes == 2);
    for (int k = 0; k < 200; k++) { memset(acc, 0, sizeof acc); sc_bass_render(&b, acc, SC_BLOCK); }
    CHECK("bass: glide lands on the note", b.inc == b.tgt && b.tgt == sc_pitch_inc(sy.inc_tab, 45));
    sc_bass_wave(&b, SC_WAVE_SAW);
    CHECK("bass: wave change waits while it sounds", b.wave == SC_WAVE_SINE && b.want == SC_WAVE_SAW);
    sc_bass_off(&b); for (int k = 0; k < 32; k++) { memset(acc, 0, sizeof acc); sc_bass_render(&b, acc, SC_BLOCK); }
    CHECK("bass: wave taken once silent", b.wave == SC_WAVE_SAW && sc_bass_quiet(&b));
    sc_bass_note(&b, 28, 127, 0);
    step = 0; prev = 0;
    for (int k = 0; k < 400; k++) {
        memset(acc, 0, sizeof acc); sc_bass_render(&b, acc, SC_BLOCK);
        for (unsigned i = 0; i < SC_BLOCK; i++) o[i] = (int16_t)acc[i];
        int m = max_step16(o, SC_BLOCK, prev); if (m > step) step = m; prev = o[SC_BLOCK - 1];
    }
    CHECK("bass: low-passed saw retrigger, no click", step < 2400 && b.cut < SC_Q15_ONE);
    uint32_t inc = sc_pitch_inc(sy.inc_tab, 69); int naive = 0, blep = 0;   // 440 Hz: the jump shows
    for (uint32_t p = 0, i = 0; i < 4410; i++, p += inc) {
        int dn = sc_osc_saw(p + inc) - sc_osc_saw(p), db = sc_osc_saw_blep(p + inc, inc) - sc_osc_saw_blep(p, inc);
        if (dn < 0) dn = -dn;
        if (db < 0) db = -db;
        if (dn > naive) naive = dn;
        if (db > blep) blep = db;
    }
    CHECK("bass: PolyBLEP saw splits the jump", naive > 60000 && blep <= 50000);
    sc_bass_off(&b);
    for (int k = 0; k < 32; k++) { memset(acc, 0, sizeof acc); sc_bass_render(&b, acc, SC_BLOCK); }
    CHECK("bass: release ends idle", sc_bass_quiet(&b) && !sc_ramp_gain(&b.env));
}

static void test_drums(void)
{
    static sc_drums a, c; int32_t x[SC_BLOCK], y[SC_BLOCK];
    sc_drums_init(&a, 44100); sc_drums_init(&c, 44100);
    sc_drums_hit(&a, 9, 127); sc_drums_hit(&a, SC_DRUM_KICK, 0);
    CHECK("drums: bad lane / velocity 0 ignored", sc_drums_quiet(&a) && !a.hits);
    for (uint8_t l = 0; l < SC_DRUM_LANES; l++) {
        sc_drums_init(&a, 44100); sc_drums_hit(&a, l, 127);
        int peak = 0, first = 1; uint32_t t = 0; int16_t f0 = 0;
        for (; t < 44100 && !sc_drums_quiet(&a); t += SC_BLOCK) {
            memset(x, 0, sizeof x); sc_drums_render(&a, x, SC_BLOCK);
            if (first) { f0 = (int16_t)x[0]; first = 0; }
            for (unsigned i = 0; i < SC_BLOCK; i++) { int v = x[i] < 0 ? -x[i] : x[i]; if (v > peak) peak = v; }
        }
        static const char *nm[] = { "drums: kick sounds, starts at 0, dies", "drums: snare sounds, dies", "drums: hat sounds, dies fast",
                                    "drums: shaker sounds, dies fast", "drums: woodblock ticks, dies fast", "drums: timbale sounds, dies" };
        static const int top[] = { 32767, 32767, 32767, 3300, 4200, 9000 };   // the percussion stays well under the kick
        CHECK(nm[l], peak > (l == SC_DRUM_SHAKER ? 400 : 1000) && peak <= top[l] && sc_drums_quiet(&a) && (l || f0 == 0)
              && (l < SC_DRUM_HAT || l == SC_DRUM_TIMBALE || t < 8192));
    }
    sc_drums_init(&a, 44100); sc_drums_hit(&a, SC_DRUM_SNARE, 100); sc_drums_hit(&c, SC_DRUM_SNARE, 100);
    int same = 1;
    for (int k = 0; k < 64; k++) { memset(x, 0, sizeof x); memset(y, 0, sizeof y); sc_drums_render(&a, x, SC_BLOCK); sc_drums_render(&c, y, SC_BLOCK);
                                   same &= !memcmp(x, y, sizeof x); }
    CHECK("drums: deterministic noise", same);
    sc_drums_hit(&a, SC_DRUM_HAT, 127); sc_drums_silence(&a);
    CHECK("drums: silence is immediate", sc_drums_quiet(&a));
    sc_drums_init(&a, 44100); sc_drums_fill(&a, 0, 127); uint32_t hi = a.d[SC_DRUM_TIMBALE].inc;
    sc_drums_fill(&a, 3, 127); uint32_t lo = a.d[SC_DRUM_TIMBALE].inc; sc_drums_fill(&a, 9, 127);
    CHECK("drums: fill pitches fall, clamped", hi > lo && a.d[SC_DRUM_TIMBALE].inc == lo && a.hits == 3);
    sc_drums_fill(&a, 0, 0); CHECK("drums: fill velocity 0 ignored", a.hits == 3);
    sc_drums_init(&a, 44100); sc_drums_hit(&a, SC_DRUM_KICK, 127); sc_drums_fill(&a, 1, 127); sc_drums_hit(&a, SC_DRUM_SHAKER, 127);
    int16_t o[SC_BLOCK], prev = 0; int st = 0; uint32_t tq = 0;
    for (int b = 0; b < 4; b++) { memset(x, 0, sizeof x); sc_drums_render(&a, x, SC_BLOCK);
                                  for (unsigned i = 0; i < SC_BLOCK; i++) o[i] = (int16_t)x[i];
                                  prev = o[SC_BLOCK - 1]; }
    sc_drums_choke(&a);
    for (; tq < 4410 && !sc_drums_quiet(&a); tq += SC_BLOCK) {
        memset(x, 0, sizeof x); sc_drums_render(&a, x, SC_BLOCK);
        for (unsigned i = 0; i < SC_BLOCK; i++) o[i] = (int16_t)x[i];
        int m = max_step16(o, SC_BLOCK, prev); if (m > st) st = m; prev = o[SC_BLOCK - 1];
    }
    CHECK("drums: a choke (groove stop) dies in < 20 ms, smooth", sc_drums_quiet(&a) && tq <= 882 && st < 12000);
}

static int skank_run(sc_skank *k, uint32_t blocks, int *peak, int *step, int16_t *first)   // renders, measures
{
    static int16_t prev; int32_t acc[SC_BLOCK]; int16_t o[SC_BLOCK]; uint32_t b = 0; *peak = *step = 0;
    if (sc_skank_quiet(k)) prev = 0;   // from silence; else continuous with the last call
    for (; b < blocks; b++) {
        memset(acc, 0, sizeof acc); sc_skank_render(k, acc, SC_BLOCK);
        for (unsigned i = 0; i < SC_BLOCK; i++) { o[i] = (int16_t)acc[i]; int a = o[i] < 0 ? -o[i] : o[i]; if (a > *peak) *peak = a; }
        if (!b && first) *first = o[0];
        int m = max_step16(o, SC_BLOCK, prev); if (m > *step) *step = m; prev = o[SC_BLOCK - 1];
        if (sc_skank_quiet(k)) return (int)b + 1;
    }
    return 0;
}

static void test_skank(void)
{
    static sc_synth sy; static sc_skank k; static sc_groove g;
    static const uint8_t am[SC_SKANK_NOTES] = { 57, 60, 64 }, hi[SC_SKANK_NOTES] = { 96, 100, 103 };
    int peak, step, peak_open; int16_t first = 0;
    sc_synth_init(&sy, 44100); sc_skank_init(&k, sy.inc_tab);
    CHECK("skank: idle quiet", sc_skank_quiet(&k) && skank_run(&k, 1, &peak, &step, 0) == 1 && !peak);
    sc_skank_bubble(&k, 0, 100); sc_skank_bubble(&k, 200, 100); sc_skank_chord(&k, am, 0);
    CHECK("skank: rest / bad note / velocity 0 ignored", sc_skank_quiet(&k) && !k.hits[0] && !k.hits[1]);
    sc_skank_chord(&k, am, 127);
    int blocks = skank_run(&k, 400, &peak, &step, &first);
    CHECK("skank: chord stab starts at 0, no click, peak -13..-5 dBFS", first > -400 && first < 400 && step < 1600
          && peak > 7000 && peak < 18500 && k.hits[0] == 1);
    int peak127 = peak;
    CHECK("skank: chop decays to idle in attack + decay", blocks && (uint32_t)blocks * SC_BLOCK <= SC_SKANK_ATTACK + SC_SKANK_DECAY + 2u * SC_BLOCK);
    sc_skank_bubble(&k, 45, 127); blocks = skank_run(&k, 400, &peak, &step, &first);
    CHECK("skank: bubble shorter, -15..-9 dBFS", blocks && (uint32_t)blocks * SC_BLOCK <= SC_SKANK_ATTACK + SC_BUBBLE_DECAY + 2u * SC_BLOCK
          && peak > 5800 && peak < 11800 && step < 1600);
    int bubble127 = peak;
    sc_skank_chord(&k, hi, 127); skank_run(&k, 400, &peak, &step, 0);
    k.cut[SC_SKANK_LANE] = SC_Q15_ONE; sc_skank_chord(&k, hi, 127); skank_run(&k, 400, &peak_open, &step, 0);
    CHECK("skank: the low-pass darkens a high chord", peak * 10 < peak_open * 8 && SC_BUBBLE_LP < SC_SKANK_LP);
    k.cut[SC_SKANK_LANE] = SC_SKANK_LP;
    sc_skank_chord(&k, am, 127); skank_run(&k, 2, &peak, &step, 0);
    sc_skank_chord(&k, am, 127); int s2; skank_run(&k, 400, &peak, &s2, 0);
    CHECK("skank: retrigger mid-chop, no click", s2 < 1600);
    {   // CC 112 scaling on two fresh voices (same phases): 64 is half of 127, and >= 3 dB over Slice 6b's 64 (~2830)
        static sc_skank a, b; int pa, pb;
        sc_skank_init(&a, sy.inc_tab); sc_skank_init(&b, sy.inc_tab);
        sc_skank_set_level(&b, sc_riddim_cc_q15(64)); sc_ramp_set(&b.level, sc_riddim_cc_q15(64));
        sc_skank_chord(&a, am, 127); skank_run(&a, 400, &pa, &step, 0);
        sc_skank_chord(&b, am, 127); skank_run(&b, 400, &pb, &step, 0);
        CHECK("skank: CC112 = 64 is half of 127, +3 dB over Slice 6b", pb * 100 > pa * 48 && pb * 100 < pa * 52
              && pb > 4000 && pa == peak127);
    }
    sc_skank_set_level(&k, SC_Q15_ONE);
    sc_skank_set_level(&k, 0); sc_skank_chord(&k, am, 127); skank_run(&k, 3, &peak, &step, 0); skank_run(&k, 400, &peak, &step, 0);
    CHECK("skank: level 0 mutes it (ramped)", !peak);
    sc_skank_set_level(&k, SC_Q15_ONE); sc_skank_chord(&k, am, 127); sc_skank_bubble(&k, 45, 127); skank_run(&k, 2, &peak, &step, 0);
    sc_skank_silence(&k);
    CHECK("skank: silence is immediate", sc_skank_quiet(&k) && skank_run(&k, 1, &peak, &step, 0) == 1 && !peak);
    {   // Slice 6c balance: the organ sits forward of the keys, both under the soft clip's knee summed
        static const uint8_t kc[SC_SKANK_NOTES] = { 72, 76, 81 };
        sc_skank_keys(&k, kc, 0);
        CHECK("keys: velocity 0 ignored", sc_skank_quiet(&k) && !k.hits[SC_KEYS_LANE]);
        sc_skank_keys(&k, kc, 127); blocks = skank_run(&k, 400, &peak, &step, &first);
        CHECK("keys: stab -19..-13 dBFS, starts at 0, no click", first > -400 && first < 400 && step < 2400
              && peak > 3600 && peak < 7400 && k.hits[SC_KEYS_LANE] == 1);
        CHECK("keys: rings longer than the organ's chop, then idle", blocks
              && (uint32_t)blocks * SC_BLOCK > SC_SKANK_ATTACK + SC_SKANK_DECAY
              && (uint32_t)blocks * SC_BLOCK <= SC_KEYS_ATTACK + SC_KEYS_DECAY + 2u * SC_BLOCK);
        CHECK("keys: under the organ, organ chord + bubble + keys < -1.6 dBFS", peak * 10 < peak127 * 8
              && peak127 + bubble127 + peak < SC_SOFT_KNEE);
        sc_skank_set_keys(&k, 0); sc_ramp_set(&k.keys, 0);
        sc_skank_keys(&k, kc, 127); skank_run(&k, 400, &peak, &step, 0);
        CHECK("keys: CC113 level 0 mutes the keys", !peak && k.hits[SC_KEYS_LANE] == 2);
        sc_skank_chord(&k, am, 127); skank_run(&k, 400, &peak, &step, 0);
        CHECK("keys: CC113 0 leaves the organ", peak * 10 > peak127 * 8 && peak <= 3 * 3 * SC_SKANK_PEAK / 2);
        sc_ramp_set(&k.keys, SC_Q15_ONE);
        sc_skank_keys(&k, kc, 127); sc_skank_chord(&k, am, 127); skank_run(&k, 2, &peak, &step, 0);
        sc_skank_release(&k); int rb = skank_run(&k, 400, &peak, &step, 0);
        CHECK("keys: a stop releases the keys too, no click", rb && (uint32_t)rb * SC_BLOCK <= 4u * SC_RAMP_LEN + 2u * SC_BLOCK && step < 1600);
        sc_skank_keys(&k, kc, 127); skank_run(&k, 2, &peak, &step, 0); sc_skank_silence(&k);
        CHECK("keys: silence is immediate", sc_skank_quiet(&k) && skank_run(&k, 1, &peak, &step, 0) == 1 && !peak);
    }

    // timing and pattern follow off the groove's clock: one drop stabs 2 and 4, steppers every offbeat eighth
    sc_groove_init(&g, sy.inc_tab, 44100);
    uint32_t at[8], n = 0, last = 0, bub = 0, kat[8], nk = 0, lastk = 0;
    sc_groove_start(&g, 1000);
    for (uint32_t t = 1000; t < 1000 + SC_GROOVE_STEPS * SC_GROOVE_STEP_TICKS; t++) {
        sc_groove_tick(&g, t);
        if (g.organ.hits[SC_KEYS_LANE] != lastk && nk < 8) { kat[nk++] = (t - 1000) / SC_GROOVE_STEP_TICKS; lastk = g.organ.hits[SC_KEYS_LANE]; }
        if (g.organ.hits[0] != last && n < 8) { at[n++] = (t - 1000) / SC_GROOVE_STEP_TICKS; last = g.organ.hits[0];
            if (at[n - 1] == 4) CHECK("skank: one drop, Am in the first half", g.organ.tone[0].inc == sc_pitch_inc(sy.inc_tab, 57));
            if (at[n - 1] == 12) CHECK("skank: one drop, G in the second half", g.organ.tone[0].inc == sc_pitch_inc(sy.inc_tab, 55)); }
    }
    bub = g.organ.hits[1];
    CHECK("skank: one drop on steps 4 and 12, bubble x4", n == 2 && at[0] == 4 && at[1] == 12 && bub == 4);
    CHECK("keys: one drop comps the offbeat eighths 2, 6, 10, 14 (C over A, then G voicing)", nk == 4 && kat[0] == 2
          && kat[1] == 6 && kat[2] == 10 && kat[3] == 14 && g.organ.tone[SC_KEYS_TONE].inc == sc_pitch_inc(sy.inc_tab, 71));
    sc_groove_set_pat(&g, SC_GROOVE_STEPPERS); sc_groove_start(&g, 5000); n = 0; last = g.organ.hits[0]; bub = g.organ.hits[1];
    nk = 0; lastk = g.organ.hits[SC_KEYS_LANE];
    for (uint32_t t = 5000; t < 5000 + SC_GROOVE_STEPS * SC_GROOVE_STEP_TICKS; t++) {
        sc_groove_tick(&g, t);
        if (g.organ.hits[SC_KEYS_LANE] != lastk && nk < 8) { kat[nk++] = (t - 5000) / SC_GROOVE_STEP_TICKS; lastk = g.organ.hits[SC_KEYS_LANE]; }
        if (g.organ.hits[0] != last && n < 8) { at[n++] = (t - 5000) / SC_GROOVE_STEP_TICKS; last = g.organ.hits[0]; }
    }
    CHECK("skank: steppers on 2, 6, 10, 14, bubble x8", n == 4 && at[0] == 2 && at[1] == 6 && at[2] == 10 && at[3] == 14
          && g.organ.hits[1] - bub == 8);
    CHECK("keys: steppers on the backbeats 4 and 12, never with an organ stab", nk == 2 && kat[0] == 4 && kat[1] == 12);
    sc_groove_silence(&g);
    CHECK("skank: groove silence takes the organ too", sc_groove_quiet(&g) && sc_skank_quiet(&g.organ));

    // percussion and fills: shaker / woodblock per pattern, a timbale roll on the last beat of every 4-bar phrase
    for (uint8_t pat = 0; pat < SC_GROOVE_PATS; pat++) {
        sc_groove_init(&g, sy.inc_tab, 44100); sc_groove_set_pat(&g, pat); sc_groove_start(&g, 0);
        uint32_t fill_at[8], nf = 0, shk = 0, blk = 0, lastf = 0;
        for (uint32_t t = 0; t < SC_GROOVE_FILL_BARS * 2u * SC_GROOVE_STEPS * SC_GROOVE_STEP_TICKS; t++) {
            for (uint32_t l = 0; l < SC_DRUM_LANES; l++) g.drums.d[l].amp = 0;   // no render here: mark each hit afresh
            sc_groove_tick(&g, t);
            shk += !!g.drums.d[SC_DRUM_SHAKER].amp; blk += !!g.drums.d[SC_DRUM_BLOCK].amp;
            if (g.drums.d[SC_DRUM_TIMBALE].amp && nf < 8) fill_at[nf++] = t / SC_GROOVE_STEP_TICKS;
            if (g.fills != lastf) lastf = g.fills;
        }
        uint32_t bar = SC_GROOVE_STEPS, ph = SC_GROOVE_FILL_BARS * bar;   // fills: steps 60..63 and 124..127
        CHECK(pat ? "perc: steppers, fills on the last beat of each phrase" : "perc: one drop, fills on the last beat of each phrase",
              g.fills == 2 && nf == 8 && fill_at[0] == ph - 4u && fill_at[3] == ph - 1u && fill_at[4] == 2u * ph - 4u
              && fill_at[7] == 2u * ph - 1u);
        CHECK(pat ? "perc: steppers shaker x12 a bar, no woodblock" : "perc: one drop shaker x8, woodblock x2 a bar",
              pat ? shk == 12u * 8u && !blk : shk == 8u * 8u && blk == 2u * 8u);
        sc_groove_silence(&g);
        CHECK("perc: groove silence takes the percussion too", sc_drums_quiet(&g.drums) && sc_groove_quiet(&g));
    }
}

static void test_sfx(void)   // one-shot sfx: the BUSY triad (950 / 1400 / 1800 Hz, 333 ms each), declicked, -17 dBFS
{
    static sc_sfx s; static int16_t o[50000]; int32_t acc[SC_BLOCK]; uint32_t n = 0;
    sc_sfx_init(&s, 44100);
    sc_sfx_fire(&s, 0); sc_sfx_fire(&s, SC_SFX_COUNT);
    CHECK("sfx: id 0 / out of range ignored, idle quiet", sc_sfx_quiet(&s) && !s.hits);
    sc_sfx_fire(&s, SC_SFX_BUSY);
    while (!sc_sfx_quiet(&s) && n + SC_BLOCK <= 50000u) {
        memset(acc, 0, sizeof acc); sc_sfx_render(&s, acc, SC_BLOCK);
        for (unsigned i = 0; i < SC_BLOCK; i++) o[n + i] = (int16_t)acc[i];
        n += SC_BLOCK;
    }
    int peak = 0; for (uint32_t i = 0; i < n; i++) { int a = o[i] < 0 ? -o[i] : o[i]; if (a > peak) peak = a; }
    CHECK("sfx: BUSY lasts 1.000 s, then quiet", sc_sfx_quiet(&s) && n >= 44100u && n <= 44100u + SC_RAMP_LEN + SC_BLOCK && s.hits == 1);
    CHECK("sfx: BUSY peak <= -17 dBFS, starts from 0, no click", peak <= SC_SFX_PEAK && peak > SC_SFX_PEAK * 9 / 10
          && (o[0] < 0 ? -o[0] : o[0]) < 200 && max_step16(o, n, 0) < 1300);
    static const uint32_t hz[3] = {950, 1400, 1800}; int fok = 1;
    for (int k = 0; k < 3; k++) {   // rising zero crossings across the middle 200 ms of each tone
        uint32_t a = (uint32_t)k * 14685u + 2940u, b = a + 8820u, z = 0;
        for (uint32_t i = a + 1; i < b; i++) z += o[i - 1] < 0 && o[i] >= 0;
        if (z * 5u + 10u < hz[k] || z * 5u > hz[k] + 10u) fok = 0;
    }
    CHECK("sfx: BUSY tones are 950, 1400, 1800 Hz", fok);
    sc_sfx_fire(&s, SC_SFX_BUSY); memset(acc, 0, sizeof acc); sc_sfx_render(&s, acc, SC_BLOCK); sc_sfx_stop(&s);
    for (int b = 0; b < 8 && !sc_sfx_quiet(&s); b++) { memset(acc, 0, sizeof acc); sc_sfx_render(&s, acc, SC_BLOCK); }
    CHECK("sfx: stop ramps it out within 8 blocks", sc_sfx_quiet(&s));
    sc_sfx_fire(&s, SC_SFX_BUSY); sc_sfx_silence(&s); memset(acc, 0, sizeof acc); sc_sfx_render(&s, acc, SC_BLOCK);
    int any = 0; for (unsigned i = 0; i < SC_BLOCK; i++) any |= acc[i] != 0;
    CHECK("sfx: silence is immediate", sc_sfx_quiet(&s) && !any);
    {   /* AIRHORN (the reference take's): legato "duuun du du duuuun" (2.65 s), each blast falling from ~415 Hz to its
         * hold at ~304 Hz; RICOCHET: a crack, then a whistle falling from ~2 kHz to ~850 Hz as it dies away (1.8 s) */
        static int16_t h[120000]; uint32_t m = 0;
#define SFX_RUN(id) do { m = 0; sc_sfx_fire(&s, (id)); while (!sc_sfx_quiet(&s) && m + SC_BLOCK <= 120000u) { \
            memset(acc, 0, sizeof acc); sc_sfx_render(&s, acc, SC_BLOCK); \
            for (unsigned i_ = 0; i_ < SC_BLOCK; i_++) h[m + i_] = (int16_t)acc[i_]; m += SC_BLOCK; } } while (0)
#define PERIOD(at, lo, hi, out) do { int64_t bc_ = INT64_MIN; (out) = 0; for (uint32_t lag_ = (lo); lag_ <= (hi); lag_++) { \
            int64_t c_ = 0; for (uint32_t i_ = (at); i_ < (at) + 1323u; i_++) c_ += (int64_t)h[i_] * h[i_ + lag_]; \
            if (c_ > bc_) { bc_ = c_; (out) = lag_; } } } while (0)
        uint32_t p0, p1, p2, z = 0; int hp = 0, gap = 0;
        SFX_RUN(SC_SFX_AIRHORN);
        for (uint32_t i = 0; i < m; i++) { int a = h[i] < 0 ? -h[i] : h[i]; if (a > hp) hp = a; }
        for (uint32_t i = 2000u; i + 441u < 115000u && i < m; i += 441u) { int a = 0; for (uint32_t q = i; q < i + 441u; q++) a |= h[q] > 300 || h[q] < -300; gap |= !a; }
        PERIOD(1323u, 90u, 160u, p0);    /* 30 ms in: high */
        PERIOD(17640u, 120u, 160u, p1);  /* 400 ms in: the hold */
        CHECK("sfx: AIRHORN lasts 2.65 s, legato (no gap), <= -17 dBFS", sc_sfx_quiet(&s) && m >= 116900u && m <= 116960u + SC_RAMP_LEN + SC_BLOCK
              && !gap && hp <= SC_SFX_PEAK && hp > SC_SFX_PEAK / 2);
        CHECK("sfx: AIRHORN's blast falls from ~415 Hz to its hold at ~304 Hz", p0 >= 104u && p0 <= 114u && p1 >= 144u && p1 <= 146u);
        SFX_RUN(SC_SFX_RICOCHET); hp = 0;
        for (uint32_t i = 0; i < m; i++) { int a = h[i] < 0 ? -h[i] : h[i]; if (a > hp) hp = a; }
        PERIOD(1100u, 18u, 30u, p0);     /* 25 ms in: ~2 kHz (22 samples) */
        PERIOD(66150u, 45u, 60u, p2);    /* 1.5 s in: ~850 Hz (52) */
        int64_t e0 = 0, e1 = 0; for (uint32_t i = 0; i < 4410u; i++) { e0 += (int64_t)h[1000u + i] * h[1000u + i]; e1 += (int64_t)h[66150u + i] * h[66150u + i]; }
        for (uint32_t i = 1; i < 880u; i++) z += (h[i - 1] < 0) != (h[i] < 0);   /* the crack: noise, many crossings */
        CHECK("sfx: RICOCHET lasts 1.8 s, <= -17 dBFS, its crack noisy", sc_sfx_quiet(&s) && m >= 79300u && m <= 79380u + SC_RAMP_LEN + SC_BLOCK
              && hp <= SC_SFX_PEAK && hp > SC_SFX_PEAK / 2 && z > 200u);
        CHECK("sfx: RICOCHET's whistle falls ~2 kHz -> ~850 Hz, ~20 dB quieter", p0 >= 21u && p0 <= 23u && p2 >= 51u && p2 <= 53u && e1 * 100 < e0);
#undef SFX_RUN
#undef PERIOD
    }
}

static int siren_run(sc_siren *s, uint32_t blocks, int *peak, int *step, uint32_t *zc_first, uint32_t *zc_last)
{   // renders until quiet (returns the blocks) or blocks run out (0); zero crossings in the first / last 100 blocks
    static int16_t prev; int32_t acc[SC_BLOCK]; int16_t o[SC_BLOCK]; *peak = *step = 0; *zc_first = *zc_last = 0;
    if (sc_siren_quiet(s)) prev = 0;   // from silence; else continuous with the last call
    for (uint32_t b = 0; b < blocks; b++) {
        memset(acc, 0, sizeof acc); sc_siren_render(s, acc, SC_BLOCK);
        for (unsigned i = 0; i < SC_BLOCK; i++) {
            o[i] = (int16_t)acc[i]; int a = o[i] < 0 ? -o[i] : o[i]; if (a > *peak) *peak = a;
            int16_t q = i ? o[i - 1] : prev; int zc = (q < 0) != (o[i] < 0);
            if (b < 100) *zc_first += zc; else if (b >= blocks - 100) *zc_last += zc;
        }
        int m = max_step16(o, SC_BLOCK, prev); if (m > *step) *step = m; prev = o[SC_BLOCK - 1];
        if (sc_siren_quiet(s)) return (int)b + 1;
    }
    return 0;
}

static void test_siren(void)   // Layer 2: the groove's dub siren
{
    static sc_synth sy; static sc_siren s; static sc_groove g;
    int peak, step; uint32_t z0, z1;
    sc_synth_init(&sy, 44100); sc_siren_init(&s, sy.inc_tab, 44100);
    CHECK("siren: idle quiet", sc_siren_quiet(&s) && siren_run(&s, 1, &peak, &step, &z0, &z1) == 1 && !peak);
    sc_siren_fire(&s, 0);
    CHECK("siren: velocity 0 ignored", sc_siren_quiet(&s) && !s.hits);
    uint32_t glide_blocks = SC_SIREN_GLIDE / SC_BLOCK + 100u;   // the fall, then 100 blocks at the bottom
    sc_siren_fire(&s, 127); int r = siren_run(&s, glide_blocks, &peak, &step, &z0, &z1);
    CHECK("siren: holds, -19..-17 dBFS, no click", !r && peak > 3600 && peak <= SC_SIREN_PEAK && step < 1200 && s.hits == 1);
    CHECK("siren: falls an octave (zero crossings ~2:1)", z1 * 10 > z0 * 4 && z1 * 10 < z0 * 6);
    sc_siren_release(&s); r = siren_run(&s, 400, &peak, &step, &z0, &z1);
CHECK("siren: a downbeat releases it, no click", r && (uint32_t)r * SC_BLOCK <= SC_SIREN_RELEASE + 2u * SC_BLOCK && step < 1200);
    sc_siren_fire(&s, 127); r = siren_run(&s, 4000, &peak, &step, &z0, &z1);
    CHECK("siren: unreleased, it lets go after SC_SIREN_MAX", r && (uint32_t)r * SC_BLOCK >= SC_SIREN_MAX
          && (uint32_t)r * SC_BLOCK <= SC_SIREN_MAX + SC_SIREN_RELEASE + 2u * SC_BLOCK);
    sc_siren_fire(&s, 127); siren_run(&s, 20, &peak, &step, &z0, &z1); sc_siren_stop(&s); r = siren_run(&s, 400, &peak, &step, &z0, &z1);
    CHECK("siren: a groove stop takes it out in ~6 ms", r && (uint32_t)r * SC_BLOCK <= 4u * SC_RAMP_LEN + 2u * SC_BLOCK);
    sc_siren_set_level(&s, 0); sc_ramp_set(&s.level, 0); sc_siren_fire(&s, 127); siren_run(&s, 200, &peak, &step, &z0, &z1);
    CHECK("siren: CC114 level 0 mutes it", !peak);
    sc_ramp_set(&s.level, SC_Q15_ONE); sc_siren_fire(&s, 127); siren_run(&s, 5, &peak, &step, &z0, &z1); sc_siren_silence(&s);
    CHECK("siren: silence is immediate", sc_siren_quiet(&s) && siren_run(&s, 1, &peak, &step, &z0, &z1) == 1 && !peak);

    // in the groove: once every 2 phrases (bars 8 and 16), from beat 3 of the last bar, released at the downbeat;
    // 17 bars rendered through the mix at 120 BPM: nothing clipped, under the soft clip's knee
    for (uint8_t pat = 0; pat < SC_GROOVE_PATS; pat++) {
        static int16_t dry[SC_BLOCK]; uint32_t clips = 0, fired[4], nf = 0, last = 0, rel = 0; int gp = 0;
        sc_groove_init(&g, sy.inc_tab, 44100); sc_groove_set_pat(&g, pat); sc_groove_start(&g, 0);
        uint32_t bars = 17, nblk = (uint32_t)((uint64_t)bars * 2u * 44100u / SC_BLOCK);
        for (uint32_t b = 0; b < nblk; b++) {
            uint32_t tick = (uint32_t)((uint64_t)b * SC_BLOCK * 48u / 44100u);   // 120 BPM: 48 ticks a second
            sc_groove_tick(&g, tick);
            if (g.siren.hits != last && nf < 4) { fired[nf++] = tick / SC_GROOVE_STEP_TICKS; last = g.siren.hits; }
            if (nf && g.siren.stage == SC_SIREN_REL && !rel) rel = tick / SC_GROOVE_STEP_TICKS;
            memset(dry, 0, sizeof dry); sc_groove_mix(&g, dry, SC_BLOCK, &clips);
            for (unsigned i = 0; i < SC_BLOCK; i++) { int a = dry[i] < 0 ? -dry[i] : dry[i]; if (a > gp) gp = a; }
        }
        CHECK(pat ? "siren: steppers fires on bars 8 and 16, beat 3" : "siren: one drop fires on bars 8 and 16, beat 3",
              nf == 2 && fired[0] == 7u * 16u + 8u && fired[1] == 15u * 16u + 8u && g.siren.hits == 2);
        CHECK("siren: the next downbeat releases it", rel == 8u * 16u);
        CHECK("siren: 17 bars with the siren, no dry clip, under the knee", !clips && gp < SC_SOFT_KNEE);
        sc_groove_stop(&g); sc_siren_fire(&g.siren, 127);
        sc_groove_silence(&g);
        CHECK("siren: groove silence (panic) takes the siren too", sc_siren_quiet(&g.siren) && sc_groove_quiet(&g));
    }
}

static void test_groove(void)   // after test_bank: the engine groove, driven by the clash cues
{
    static sc_midi_router r; static sc_engine e; int16_t out[SC_BLOCK];
    sc_bank ok, none; sc_bank_load(&ok, bank_raw, SC_RIDDIM_BYTES); sc_bank_load(&none, 0, 0);
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &none);
    #define CC10(cc, v) sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB9, (cc), (v))
    CHECK("groove: idle, quiet, AUTO", sc_groove_quiet(&e.groove) && e.groove.mode == SC_GROOVE_AUTO && sc_engine_quiet(&e));
    CC10(SC_CC_CLASH_START, 127); play_until(&e, SC_CLASH_PLAYING, out);
    CHECK("groove: empty bank, round start plays it", e.groove.playing && e.groove.starts == 1 && e.riddim.missing == 1);
    int peak = 0;
    for (int b = 0; b < 2756; b++) {                    // 2 s at 120 BPM: one bar of sixteenths
        sc_engine_render(&e, out, SC_BLOCK);
        for (unsigned i = 0; i < SC_BLOCK; i++) { int a = out[i] < 0 ? -out[i] : out[i]; if (a > peak) peak = a; }
    }
    CHECK("groove: a bar of steps, audible, nothing clipped", e.groove.steps >= 16 && e.groove.steps <= 17 && peak > 4000
          && !e.dry_clips && !e.bus.clips && e.groove.drums.hits > 0 && e.groove.bass.notes > 0 && !sc_engine_quiet(&e));
    CHECK("groove: the organ skanks and the keys comp in the bar, peak < -2 dBFS", e.groove.organ.hits[0] == 2 && e.groove.organ.hits[1] == 4 && e.groove.organ.hits[SC_KEYS_LANE] == 4
          && peak < 26000 && !e.bus.soft);
    CC10(SC_CC_GROOVE_ORGAN, 0); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("groove: CC112 organ level", e.groove.organ.level.target == 0);
    CC10(SC_CC_GROOVE_KEYS, 0); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("groove: CC113 keys level, organ's untouched", e.groove.organ.keys.target == 0 && e.groove.organ.level.target == 0);
    CC10(SC_CC_GROOVE_KEYS, 127); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("groove: CC113 back to unity", e.groove.organ.keys.target == SC_Q15_ONE);
    CC10(SC_CC_GROOVE_SIREN, 0); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("groove: CC114 siren level, keys' untouched", e.groove.siren.level.target == 0 && e.groove.organ.keys.target == SC_Q15_ONE);
    CC10(SC_CC_GROOVE_SIREN, 127); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("groove: CC114 back to unity", e.groove.siren.level.target == SC_Q15_ONE);
    CC10(SC_CC_GROOVE_ORGAN, 127);
    CC10(SC_CC_GROOVE_PAT, 127); CC10(SC_CC_GROOVE_LEVEL, 0); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("groove: CC110 pattern, CC109 level", e.groove.pat == SC_GROOVE_STEPPERS && e.groove.level.target == 0);
    CC10(SC_CC_GROOVE_LEVEL, 127); CC10(SC_CC_CLASH_RELOAD, 127); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("groove: reload pulls it", !e.groove.playing && e.groove.fader.target == 0);
    for (int b = 0; b < 160; b++) sc_engine_render(&e, out, SC_BLOCK);   // past the fade, inside the reload's beat
    CHECK("groove: pulled -> faded, silent", sc_groove_quiet(&e.groove));
    play_until(&e, SC_CLASH_PLAYING, out);
    CHECK("groove: restarts with the round", e.groove.playing && e.groove.starts == 2);
    for (int b = 0; b < 300; b++) sc_engine_render(&e, out, SC_BLOCK);   // into the round: the organ sounding
    sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB9, SC_CC_ALL_SOUND_OFF, 0); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("groove: panic silences it, organ too, at once", sc_groove_quiet(&e.groove) && sc_skank_quiet(&e.groove.organ)
          && panic_settled(&e, out));
    // a bank with a riddim: AUTO leaves the round to it; CC111 >= 64 plays the groove alongside
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &ok);
    CC10(SC_CC_CLASH_START, 127); play_until(&e, SC_CLASH_PLAYING, out); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("groove: AUTO yields to the bank's riddim", !e.groove.starts && e.riddim.state == SC_RID_PLAY);
    CHECK("groove duck: off while AUTO yields", e.riddim.duck.target == SC_Q15_ONE && sc_ramp_gain(&e.riddim.duck) == SC_Q15_ONE);
    CC10(SC_CC_GROOVE_MODE, 127); CC10(SC_CC_CLASH_ABORT, 127); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("groove: CC111 ON, abort fades the riddim", e.groove.mode == SC_GROOVE_ON && e.clash.state == SC_CLASH_IDLE);
    CC10(SC_CC_CLASH_START, 127); play_until(&e, SC_CLASH_PLAYING, out); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("groove: ON plays with the riddim", e.groove.playing && e.groove.starts == 1 && e.riddim.state == SC_RID_PLAY);
    for (int b = 0; b < 16; b++) sc_engine_render(&e, out, SC_BLOCK);
    CHECK("groove duck: ON over the riddim caps it, CC107 kept", sc_ramp_gain(&e.riddim.duck) == SC_RIDDIM_DUCK_Q15
          && e.riddim.pre.target == SC_RIDDIM_PRE_Q15);
    sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB9, SC_CC_ALL_NOTES_OFF, 0);
    for (int b = 0; b < 1000; b++) sc_engine_render(&e, out, SC_BLOCK);
    CHECK("groove: all-notes-off fades it, quiet", sc_groove_quiet(&e.groove) && !e.groove.playing);
    CHECK("groove duck: released after the groove stops", e.riddim.duck.target == SC_Q15_ONE && sc_ramp_gain(&e.riddim.duck) == SC_Q15_ONE);
    CC10(SC_CC_CLASH_ABORT, 127); sc_engine_render(&e, out, SC_BLOCK);
    CC10(SC_CC_CLASH_START, 127); play_until(&e, SC_CLASH_PLAYING, out);
    for (int b = 0; b < 16; b++) sc_engine_render(&e, out, SC_BLOCK);
    CHECK("groove duck: back on with the next round", e.groove.playing && sc_ramp_gain(&e.riddim.duck) == SC_RIDDIM_DUCK_Q15);
    sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB9, SC_CC_ALL_SOUND_OFF, 0); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("groove duck: panic reopens it at once", !e.groove.playing && sc_ramp_gain(&e.riddim.duck) == SC_Q15_ONE
          && e.riddim.duck.target == SC_Q15_ONE && panic_settled(&e, out));
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024);
    CHECK("groove duck: init open", e.riddim.duck.target == SC_Q15_ONE && sc_ramp_gain(&e.riddim.duck) == SC_Q15_ONE);
    #undef CC10
}

static int gtr_run(sc_guitar *g, uint32_t blocks, int *peak, int *step)   // blocks until quiet (0: still sounding)
{
    static int32_t acc[SC_BLOCK]; int prev = 0; *peak = *step = 0;
    for (uint32_t b = 0; b < blocks; b++) {
        memset(acc, 0, sizeof acc); sc_guitar_render(g, acc, SC_BLOCK);
        for (unsigned i = 0; i < SC_BLOCK; i++) {
            int a = acc[i] < 0 ? -acc[i] : acc[i], d = acc[i] - prev; d = d < 0 ? -d : d;
            if (a > *peak) *peak = a;
            if (d > *step) *step = d;
            prev = acc[i];
        }
        if (sc_guitar_quiet(g)) return (int)b + 1;
    }
    return 0;
}

static void test_guitar(void)   // Slice 7: the groove's skank / stuck-line guitar chop
{
    static sc_synth sy; static sc_guitar k; static sc_groove g;
    static const uint8_t am[SC_GUITAR_NOTES] = { 64, 69, 72 }, rest[SC_GUITAR_NOTES] = { 0, 0, 0 };
    int peak, step, r;
    sc_synth_init(&sy, 44100); sc_guitar_init(&k, sy.inc_tab);
    CHECK("guitar: idle quiet", sc_guitar_quiet(&k) && gtr_run(&k, 1, &peak, &step) == 1 && !peak);
    sc_guitar_chop(&k, am, 0); sc_guitar_chop(&k, rest, 100); sc_guitar_line(&k, 0, 100);
    CHECK("guitar: velocity 0, rests ignored", sc_guitar_quiet(&k) && !k.hits[SC_GTR_CHOP] && !k.hits[SC_GTR_LINE]);
    sc_guitar_chop(&k, am, 127); r = gtr_run(&k, 400, &peak, &step);
    printf("   guitar chop: peak %d, step %d\n", peak, step);
    CHECK("guitar: chop -24..-17 dBFS, staccato, ramped", r && (uint32_t)r * SC_BLOCK <= SC_GUITAR_DECAY + 4u * SC_BLOCK
          && peak > 2000 && peak <= 4600 && step < 4000 && k.hits[SC_GTR_CHOP] == 1);
    sc_guitar_line(&k, 57, 127); r = gtr_run(&k, 400, &peak, &step);
    printf("   guitar line: peak %d, step %d\n", peak, step);
    CHECK("guitar: stuck line <= -22 dBFS, muted", r && (uint32_t)r * SC_BLOCK <= SC_LINE_DECAY + 4u * SC_BLOCK
          && peak > 800 && peak <= 2600 && k.hits[SC_GTR_LINE] == 1);
    sc_guitar_chop(&k, am, 127); gtr_run(&k, 2, &peak, &step); sc_guitar_release(&k); r = gtr_run(&k, 400, &peak, &step);
    CHECK("guitar: a groove stop chokes it in ~6 ms", r && (uint32_t)r * SC_BLOCK <= 4u * SC_RAMP_LEN + 3u * SC_BLOCK);
    sc_ramp_set(&k.level, 0); sc_guitar_chop(&k, am, 127); gtr_run(&k, 200, &peak, &step);
    CHECK("guitar: CC115 level 0 mutes it", !peak);
    sc_ramp_set(&k.level, SC_Q15_ONE); sc_guitar_chop(&k, am, 127); sc_guitar_line(&k, 57, 127); gtr_run(&k, 3, &peak, &step);
    sc_guitar_silence(&k);
    CHECK("guitar: silence is immediate", sc_guitar_quiet(&k) && gtr_run(&k, 1, &peak, &step) == 1 && !peak);
    // in the groove: chop / line steps per pattern, never on the organ's skank; 17 bars with and without it
    static const uint16_t want_chop[SC_GROOVE_PATS] = { 0x2020, 0x2020 }, want_line[SC_GROOVE_PATS] = { 0x0202, 0x0808 };
    for (uint8_t pat = 0; pat < SC_GROOVE_PATS; pat++) {
        int gp[2] = { 0, 0 }; uint32_t clips = 0;
        for (int with = 0; with < 2; with++) {
            static int16_t dry[SC_BLOCK]; uint16_t chop = 0, line = 0, skank = 0; uint32_t lc = 0, ll = 0, lk = 0;
            sc_groove_init(&g, sy.inc_tab, 44100); sc_groove_set_pat(&g, pat); sc_groove_start(&g, 0);
            if (!with) sc_ramp_set(&g.guitar.level, 0);
            uint32_t nblk = (uint32_t)((uint64_t)17u * 2u * 44100u / SC_BLOCK);
            for (uint32_t b = 0; b < nblk; b++) {
                uint32_t tick = (uint32_t)((uint64_t)b * SC_BLOCK * 48u / 44100u);
                sc_groove_tick(&g, tick);
                uint32_t st = (g.steps - 1u) % SC_GROOVE_STEPS;
                if (g.steps <= SC_GROOVE_STEPS) {      // the first bar: which steps each lane fired on
                    if (g.guitar.hits[SC_GTR_CHOP] != lc) { chop |= (uint16_t)(1u << st); lc = g.guitar.hits[SC_GTR_CHOP]; }
                    if (g.guitar.hits[SC_GTR_LINE] != ll) { line |= (uint16_t)(1u << st); ll = g.guitar.hits[SC_GTR_LINE]; }
                    if (g.organ.hits[SC_SKANK_LANE] != lk) { skank |= (uint16_t)(1u << st); lk = g.organ.hits[SC_SKANK_LANE]; }
                }
                memset(dry, 0, sizeof dry); sc_groove_mix(&g, dry, SC_BLOCK, &clips);
                for (unsigned i = 0; i < SC_BLOCK; i++) { int a = dry[i] < 0 ? -dry[i] : dry[i]; if (a > gp[with]) gp[with] = a; }
            }
            if (with) {
                CHECK(pat ? "guitar: steppers chops a 16th after 2 and 4, line on 3 / 11" : "guitar: one drop chops a 16th after 2 and 4, line on 1 / 9",
                      chop == want_chop[pat] && line == want_line[pat] && g.guitar.hits[SC_GTR_CHOP] == 34 && g.guitar.hits[SC_GTR_LINE] == 34);
                CHECK("guitar: never on the organ's skank", !(chop & skank) && skank);
                sc_groove_stop(&g); for (int b = 0; b < 400; b++) { memset(dry, 0, sizeof dry); sc_groove_mix(&g, dry, SC_BLOCK, &clips); }
                CHECK("guitar: groove stop chokes it, groove quiet", sc_guitar_quiet(&g.guitar) && sc_groove_quiet(&g));
                sc_groove_start(&g, 0); sc_groove_tick(&g, 48); sc_groove_silence(&g);
                CHECK("guitar: groove silence (panic) takes it", sc_guitar_quiet(&g.guitar) && sc_groove_quiet(&g));
            }
        }
        printf("   guitar pat %u: groove peak %d without, %d with (%d LSB)\n", pat, gp[0], gp[1], gp[1] - gp[0]);
        CHECK(pat ? "guitar: steppers 17 bars, no dry clip, under the knee, +< 0.5 dB" : "guitar: one drop 17 bars, no dry clip, <= -5.3 dBFS, +< 0.5 dB",
              !clips && gp[1] < (pat ? SC_SOFT_KNEE : 17760) && gp[1] * 100 < gp[0] * 106);
    }
}

static void test_section(void)   // after test_bank: round-section callouts / stabs from the fixture bank
{
    static sc_midi_router r; static sc_engine e; int16_t out[SC_BLOCK];
    sc_bank ok, none; sc_bank_load(&ok, bank_raw, SC_RIDDIM_BYTES); sc_bank_load(&none, 0, 0);
    sc_section_bank(&e.section, &ok);
    CHECK("section: slots are the bank's non-loop entries (the kick twice)", e.section.callout == 0 && e.section.stab == 0);
    sc_section_bank(&e.section, &none);
    CHECK("section: empty bank, no slots", e.section.callout == SC_SECTION_NONE && e.section.stab == SC_SECTION_NONE);
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    #define CC10(cc, v) sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB9, (cc), (v))
    #define PHRASE_BLOCKS 11025                     // 4 bars at 120 BPM: 8 s of blocks
    // absent bank: cues counted, silent; the groove (AUTO) still plays the round
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &none);
    CC10(SC_CC_CLASH_START, 127); play_until(&e, SC_CLASH_PLAYING, out); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("section: no bank, the callout is missing, silent", !e.section.callouts && e.section.missing == 1 && sc_section_quiet(&e.section));
    for (int b = 0; b < PHRASE_BLOCKS + 8; b++) sc_engine_render(&e, out, SC_BLOCK);
    CHECK("section: no bank, the phrase stab is missing, silent", !e.section.stabs && e.section.missing == 2 && sc_section_quiet(&e.section) && e.groove.playing);
    // the fixture bank: a callout on the round start, a stab on each phrase downbeat after it
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &ok);
    CC10(SC_CC_CLASH_START, 127); play_until(&e, SC_CLASH_PLAYING, out);
    uint32_t t0 = e.clash.t0; sc_engine_render(&e, out, SC_BLOCK);
    CHECK("section: round start fires the callout", e.section.callouts == 1 && !e.section.stabs && e.section.shot.played == 1 && e.section.on);
    uint32_t at = 0; int peak = 0;
    for (int b = 0; b < 2 * PHRASE_BLOCKS + 8; b++) {
        uint32_t was = e.section.stabs; sc_engine_render(&e, out, SC_BLOCK);
        if (e.section.stabs != was && !at) at = e.clock.tick - t0;
        for (unsigned i = 0; i < SC_BLOCK; i++) { int a = out[i] < 0 ? -out[i] : out[i]; if (a > peak) peak = a; }
    }
    CHECK("section: a stab on each phrase downbeat (bars 5, 9)", e.section.stabs == 2 && at >= SC_SECTION_PHRASE && at <= SC_SECTION_PHRASE + 1u);
    CHECK("section: cues with the riddim, nothing clipped", !e.dry_clips && !e.bus.clips && e.riddim.state == SC_RID_PLAY);
    CC10(SC_CC_CLASH_STAMP, 127); sc_engine_render(&e, out, SC_BLOCK);
    uint32_t sp = e.shot.played;
    for (int b = 0; b < PHRASE_BLOCKS + 8; b++) sc_engine_render(&e, out, SC_BLOCK);
    CHECK("section: stabs never steal the stamp's player", e.section.stabs == 3 && e.shot.played == sp && sp >= 1);
    play_until(&e, SC_CLASH_JUDGE, out);
    CHECK("section: round end stops the timer", !e.section.on);
    uint32_t miss = e.section.missing, pl = e.section.shot.played;
    CC10(SC_CC_SECTION_LEVEL, 0); CC10(SC_CC_CLASH_VERDICT, 0); play_until(&e, SC_CLASH_PLAYING, out); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("section: CC116 level 0, the callout skipped (counted)", e.section.level.target == 0 && e.section.callouts == 1
          && e.section.missing == miss + 1u && e.section.shot.played == pl);
    CC10(SC_CC_SECTION_LEVEL, 127);
    for (int b = 0; b < PHRASE_BLOCKS + 8; b++) sc_engine_render(&e, out, SC_BLOCK);
    CHECK("section: CC116 unity, the phrase stab again", e.section.level.target == SC_Q15_ONE && e.section.stabs == 4);
    CC10(SC_CC_CLASH_RELOAD, 127); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("section: reload stops it (timer off, ramped)", !e.section.on);
    play_until(&e, SC_CLASH_PLAYING, out); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("section: the pull-up's restart calls out again", e.section.callouts == 2 && e.section.on);
    sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB9, SC_CC_ALL_SOUND_OFF, 0); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("section: panic silences it at once", sc_section_quiet(&e.section) && !e.section.on && panic_settled(&e, out));
    sc_engine_bank(&e, &none); sc_section_start(&e.section, e.clock.tick);
    CHECK("section: bank pulled, start falls back silent", sc_section_quiet(&e.section) && e.section.callouts == 2);
    #undef PHRASE_BLOCKS
    #undef CC10
}

// Bluetooth audio in (btin.h): a writer fills the ring, the reader mixes into a dry block
static void bt_fill(sc_btin *b, int16_t l, int16_t r, uint32_t n) { int16_t f[2] = {l, r}; while (n--) sc_btin_write(b, f, 1); }
static int bt_mix0(sc_btin *b, int16_t *d, uint32_t n, uint32_t *clips) { memset(d, 0, n * 2u); sc_btin_mix(b, d, n, clips); return d[n - 1]; }
static void bt_square(sc_btin *b, uint32_t n, uint32_t *ph) { for (; n; n--, (*ph)++) { int16_t v = (*ph & 32u) ? 8000 : -8000; int16_t f[2] = {v, v}; sc_btin_write(b, f, 1); } }
static int bt_peak(const int16_t *x, uint32_t n) { int p = 0; for (uint32_t i = 0; i < n; i++) { int a = x[i] < 0 ? -x[i] : x[i]; if (a > p) p = a; } return p; }

static void test_btin(void)
{
    static int16_t ring[2 * 256]; static sc_btin b; int16_t d[256]; uint32_t clips = 0;
    CHECK("btin: bad buffers refused", !sc_btin_init(&b, 0, 256) && !sc_btin_init(&b, ring, 100) && !sc_btin_init(&b, ring, 1));
    CHECK("btin: init", sc_btin_init(&b, ring, 256) && sc_btin_quiet(&b) && !sc_btin_avail(&b));
    memset(d, 0, sizeof d); sc_btin_mix(&b, d, 64, &clips);
    CHECK("btin: empty ring adds nothing", !bt_peak(d, 64) && !b.underruns);
    // fold + headroom: L 20000 / R 0 folds to 10000, -6 dB nominal -> ~5000; fades in over SC_BTIN_FADE
    bt_fill(&b, 20000, 0, 256);
    CHECK("btin: overrun counted, full ring", sc_btin_write(&b, d, 1) == 0 && b.overruns == 1 && sc_btin_avail(&b) == 256);
    bt_mix0(&b, d, 128, &clips);
    int step = 0; for (unsigned i = 1; i < SC_BTIN_FADE; i++) { int s2 = d[i] - d[i - 1]; if (s2 > step) step = s2; }
    int nom = sc_mul_q15(10000, SC_BTIN_Q15);
    CHECK("btin: fade-in from 0, bounded steps", d[0] < nom / 32 && step <= nom / (int)SC_BTIN_FADE + 2);
    CHECK("btin: mono fold at -6 dB nominal", d[SC_BTIN_FADE] == nom && d[127] == nom && nom >= 4999 && nom <= 5001);
    // underrun: 128 left, a 256 read starves mid-block; the held sample fades to exact 0 over SC_BTIN_FADE
    bt_mix0(&b, d, 256, &clips);
    int mono = 1; for (unsigned i = 128; i < 128 + SC_BTIN_FADE; i++) mono &= d[i] <= d[i - 1] && d[i - 1] - d[i] <= nom / (int)SC_BTIN_FADE + 2;
    int zero = 1; for (unsigned i = 128 + SC_BTIN_FADE; i < 256; i++) zero &= d[i] == 0;
    CHECK("btin underrun: counted once, held sample fades out, no click", b.underruns == 1 && d[127] == nom && mono && zero && sc_btin_quiet(&b));
    bt_mix0(&b, d, 256, &clips);
    CHECK("btin underrun: stays silent, one event", !bt_peak(d, 256) && b.underruns == 1);
    // recovery: frames return, fade back in
    bt_fill(&b, 20000, 0, 200); bt_mix0(&b, d, 200, &clips);
    CHECK("btin recovery: fades in, back to nominal", d[0] < nom / 32 && d[199] == nom && !b.starved && b.underruns == 1);
    // clipping: full-scale folds without wrap; -6 dB nominal leaves full scale unclipped
    bt_fill(&b, 32767, 32767, 100); bt_mix0(&b, d, 100, &clips);
    CHECK("btin headroom: full-scale in -> ~-6 dBFS, no clip", d[99] == sc_mul_q15(sc_mul_q15(32767, SC_Q15_ONE), SC_BTIN_Q15) && d[99] >= 16383 && clips == 0);
    bt_fill(&b, -32768, -32768, 100); bt_mix0(&b, d, 100, &clips);
    CHECK("btin fold: negative full scale, no wrap", d[99] == sc_mul_q15(sc_mul_q15(-32768, SC_Q15_ONE), SC_BTIN_Q15) && d[99] <= -16383 && clips == 0);
    bt_fill(&b, 32767, 32767, 32); for (unsigned i = 0; i < 32; i++) d[i] = 30000; sc_btin_mix(&b, d, 32, &clips);
    CHECK("btin saturation: hot dry block clips at full scale, counted", d[31] == 32767 && clips > 0);
    // CC 107 ceiling: the groove duck caps -6 dB nominal at the CC 107 = 32 level (-12 dB)
    sc_btin_duck(&b, 1); bt_fill(&b, 20000, 20000, 256); bt_mix0(&b, d, 256, &clips);
    CHECK("btin duck: capped at the CC 107 = 32 ceiling", sc_ramp_gain(&b.duck) == SC_RIDDIM_DUCK_Q15 && d[255] == sc_mul_q15(20000, SC_RIDDIM_DUCK_Q15));
    sc_btin_duck(&b, 0); for (int k = 0; k < 20; k++) { bt_fill(&b, 20000, 20000, 256); bt_mix0(&b, d, 256, &clips); }
    CHECK("btin duck: reopens to nominal", d[255] == sc_mul_q15(20000, SC_BTIN_Q15));
    // panic: buffered frames dropped, gain to 0 over SC_RAMP_LEN even with new frames coming
    bt_fill(&b, 20000, 20000, 200); sc_btin_panic(&b);
    CHECK("btin panic: read position reset", !sc_btin_avail(&b) && b.rd == b.wr && b.gain.target == 0);
    bt_fill(&b, 20000, 20000, 256); bt_mix0(&b, d, 256, &clips);
    int pz = 1; for (unsigned i = SC_RAMP_LEN; i < 256; i++) pz &= d[i] == 0;
    CHECK("btin panic: gain ramps to 0, stays shut", pz && d[0] != 0);
    sc_btin_open(&b); bt_fill(&b, 20000, 20000, 128); bt_mix0(&b, d, 128, &clips);
    CHECK("btin open: back to nominal", d[127] == sc_mul_q15(20000, SC_BTIN_Q15));

    // engine: mixed into dry after the section; MASTER, mute, CC 120 and the groove duck all reach it
    static sc_midi_router r; static sc_engine e; int16_t out[SC_BLOCK]; uint32_t ph = 0; int pk = 0;
    sc_bank none; sc_bank_load(&none, 0, 0);
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &none);
    sc_btin_init(&b, ring, 256); sc_engine_attach_btin(&e, &b);
    for (int k = 0; k < 64; k++) { bt_square(&b, SC_BLOCK, &ph); sc_engine_render(&e, out, SC_BLOCK); }
    pk = bt_peak(out, SC_BLOCK);   // 4000 nominal. Upper bound 4450 (was 4100, before the drift filter): asrc.h's 16-tap
                                   // windowed-sinc lowpass (fc 0.9 Nyquist) rings on an ideal square's edges (Gibbs):
                                   // measured 4408 (+10.2 %), not gain. A real stream is band-limited and does not ring so
    CHECK("btin engine: square at -6 dB through the bus", pk >= 3900 && pk <= 4450 && !sc_engine_quiet(&e) && !e.dry_clips);
    static sc_ramp m; int16_t x[SC_BLOCK];
    sc_ramp_set(&m, SC_Q15_ONE); bt_square(&b, SC_BLOCK, &ph); sc_engine_render(&e, x, SC_BLOCK); sc_ramp_master(&m, x, SC_BLOCK, 2048);
    bt_square(&b, SC_BLOCK, &ph); sc_engine_render(&e, x, SC_BLOCK); sc_ramp_master(&m, x, SC_BLOCK, 2048);
    int half = bt_peak(x, SC_BLOCK);
    bt_square(&b, SC_BLOCK, &ph); sc_engine_render(&e, x, SC_BLOCK); sc_ramp_master(&m, x, SC_BLOCK, 0);
    bt_square(&b, SC_BLOCK, &ph); sc_engine_render(&e, x, SC_BLOCK); sc_ramp_master(&m, x, SC_BLOCK, 0);
    CHECK("btin MASTER: half knob halves it, 0 silences", half >= pk / 2 - 40 && half <= pk / 2 + 40 && !bt_peak(x, SC_BLOCK));
    sc_engine_mute(&e, 1);
    for (int k = 0; k < 4; k++) { bt_square(&b, SC_BLOCK, &ph); sc_engine_render(&e, out, SC_BLOCK); }
    CHECK("btin engine mute: master ramp shuts it", !bt_peak(out, SC_BLOCK));
    sc_engine_mute(&e, 0);
    for (int k = 0; k < 4; k++) { bt_square(&b, SC_BLOCK, &ph); sc_engine_render(&e, out, SC_BLOCK); }
    bt_square(&b, 100, &ph);
    sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB9, SC_CC_ALL_SOUND_OFF, 0); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("btin CC 120: gain to 0, ring dropped", b.gain.target == 0 && !sc_btin_avail(&b));
    int shut = 1;
    for (uint32_t t = 0; e.hold && t < 8192; t += SC_BLOCK) {   // while the lines empty: the master stays shut
        bt_square(&b, SC_BLOCK, &ph); sc_engine_render(&e, out, SC_BLOCK);
        if (t >= SC_RAMP_LEN + SC_BLOCK && e.hold) shut &= !bt_peak(out, SC_BLOCK) && !sc_ramp_gain(&b.gain);
    }
    CHECK("btin CC 120: silent, BT gain 0 through the hold", shut && !e.hold && sc_ramp_done(&e.tail));
    for (int k = 0; k < 16; k++) { bt_square(&b, SC_BLOCK, &ph); sc_engine_render(&e, out, SC_BLOCK); }
    CHECK("btin CC 120: reopens with the master", !e.hold && b.gain.target == SC_BTIN_Q15 && bt_peak(out, SC_BLOCK) >= 3900);
    sc_groove_start(&e.groove, e.clock.tick);
    for (int k = 0; k < 16; k++) { bt_square(&b, SC_BLOCK, &ph); sc_engine_render(&e, out, SC_BLOCK); }
    CHECK("btin engine: groove ducks it with the riddim", e.groove.playing && sc_ramp_gain(&b.duck) == SC_RIDDIM_DUCK_Q15
          && b.duck.target == e.riddim.duck.target);
    sc_engine_panic(&e); sc_engine_attach_btin(&e, 0);
}

// Bluetooth audio-in feeder (btin_feed.h): one writer, CPU2 while it runs, CPU0 otherwise; pulls only the room
static uint32_t bt_overreach(void *ctx, int16_t *lr, uint32_t max) { (void)ctx; memset(lr, 0, max * 4u); return max + 5u; }
static void test_btin_feed(void)
{
    static int16_t ring[2 * 512]; static sc_btin b; sc_btin_feed f; sc_btin_tone t = {8000, 0, 0};
    sc_cpu2 barred, c; sc_cpu2_ops ops = { m_start, m_alive, 0, 0, 0 }; int16_t d[256]; uint32_t clips = 0, n;
    sc_btin_init(&b, ring, 512); sc_cpu2_init(&barred, 0);
    sc_btin_feed_init(&f, &b, &barred, 0, 0);
    CHECK("btin feed: no source, nothing written", sc_btin_feed_poll(&f, SC_BTIN_CPU0) == 0);
    f.pull = sc_btin_tone_pull; f.ctx = &t;
    CHECK("btin feed: nothing paced, nothing written", sc_btin_feed_poll(&f, SC_BTIN_CPU0) == 0);
    sc_btin_tone_pace(&t, 300);
    CHECK("btin feed barred: CPU2 refused, CPU0 writes", sc_btin_feed_poll(&f, SC_BTIN_CPU2) == 0 &&
          sc_btin_feed_poll(&f, SC_BTIN_CPU0) == 300 && f.owner == SC_BTIN_CPU0 && !f.handoffs);
    CHECK("btin tone: triangle L, R at half", ring[0] == -8000 && ring[1] == -4000 && ring[100] == 8000 && ring[101] == 4000);
    sc_btin_tone_pace(&t, 1000); n = sc_btin_feed_poll(&f, SC_BTIN_CPU0);
    CHECK("btin feed: pulls only the room, never overruns", n == 212 && sc_btin_avail(&b) == 512 && !b.overruns && t.budget == 788);
    bt_mix0(&b, d, 256, &clips);
    CHECK("btin feed: the tone reaches the dry block, no clip", bt_peak(d, 256) > 1000 && !clips);
    up = beat = 1; sc_cpu2_init(&c, &ops); sc_cpu2_poll(&c); sc_cpu2_poll(&c); f.cpu2 = &c;
    CHECK("btin feed CPU2 running: CPU0 refused, CPU2 writes, one handoff", sc_btin_feed_poll(&f, SC_BTIN_CPU0) == 0 &&
          sc_btin_feed_poll(&f, SC_BTIN_CPU2) == 256 && f.owner == SC_BTIN_CPU2 && f.handoffs == 1);
    bt_mix0(&b, d, 256, &clips); beat = 0;
    for (unsigned i = 0; i < SC_CPU2_MISS_LIMIT; i++) sc_cpu2_poll(&c);
    CHECK("btin feed CPU2 fallback: CPU0 takes over, same stream", c.state == SC_CPU2_FALLBACK && sc_btin_feed_poll(&f, SC_BTIN_CPU2) == 0 &&
          sc_btin_feed_poll(&f, SC_BTIN_CPU0) == 256 && f.owner == SC_BTIN_CPU0 && f.handoffs == 2 && t.budget == 276 && !b.overruns);
    up = beat = 0;
    bt_mix0(&b, d, 256, &clips); f.pull = bt_overreach; f.cpu2 = &barred;
    CHECK("btin feed: an overreaching source is clamped to the room", sc_btin_feed_poll(&f, SC_BTIN_CPU0) == 256 && !b.overruns);
    CHECK("btin feed: frames counted", f.frames == 300 + 212 + 256 + 256 + 256);
    for (unsigned i = 0; i < 3; i++) bt_mix0(&b, d, 256, &clips);   // drained, then starved and faded out
    bt_fill(&b, 8000, 8000, b.prefill - 1u); bt_mix0(&b, d, 64, &clips);
    CHECK("btin prefill: a starved reader waits for half the ring (the servo target)", b.starved && !bt_peak(d, 64) && sc_btin_avail(&b) == b.prefill - 1u);
    bt_fill(&b, 8000, 8000, 1); bt_mix0(&b, d, 64, &clips);
    CHECK("btin prefill: resumes once it is buffered", !b.starved && bt_peak(d, 64) > 0 && b.prefill == 256u);
}

// Reader-side drift correction (asrc.h): the table, DC, the audio band and sub-bass on every phase, and the closed
// loop through sc_btin at ±1000 ppm with SBC-sized bursts: no underrun, overrun or click; trim converges.
static double asrc_gain_db(double hz, uint32_t frac)
{
    static sc_asrc a; double si = 0, so = 0; const double w = 2.0 * 3.14159265358979 * hz / 44100.0;
    sc_asrc_init(&a, 0, 1); a.frac = frac;
    for (uint32_t n = 0; n < 32u + 44100u; n++) {               // 1 s: a whole number of periods at integer Hz
        int16_t x = (int16_t)lrint(16000.0 * sin(w * n)); sc_asrc_push(&a, x);
        if (n < 32u) continue;
        double y = sc_asrc_out(&a); si += (double)x * x; so += y * y;
    }
    return 10.0 * log10(so / si);
}
static int asrc_drift(double ppm, int32_t *trim, uint32_t *fill_lo, uint32_t *fill_hi, int *d2max, sc_btin *b)
{
    static int16_t ring[2 * 4096]; int16_t d[SC_BLOCK], f[2 * 128]; double acc = 0, ph = 0;
    const double w = 2.0 * 3.14159265358979 * 1000.0 / 44100.0, rate = 1.0 + ppm * 1e-6;
    int y1 = 0, y2 = 0, have = 0; uint32_t blocks = 120u * 44100u / SC_BLOCK;   // 120 s
    sc_btin_init(b, ring, 4096); *fill_lo = 4096; *fill_hi = 0; *d2max = 0;
    for (uint32_t k = 0; k < blocks; k++) {
        for (acc += SC_BLOCK * rate; acc >= 128.0; acc -= 128.0) {               // the source: 128-frame SBC bursts
            for (uint32_t i = 0; i < 128u; i++, ph += w) { f[2 * i] = f[2 * i + 1] = (int16_t)lrint(16000.0 * sin(ph)); }
            sc_btin_write(b, f, 128);
        }
        memset(d, 0, sizeof d); uint32_t clips = 0; sc_btin_mix(b, d, SC_BLOCK, &clips);
        if (k < blocks / 2u) continue;                                           // the last 60 s: settled
        uint32_t fl = sc_btin_avail(b); if (fl < *fill_lo) *fill_lo = fl; if (fl > *fill_hi) *fill_hi = fl;
        for (uint32_t i = 0; i < SC_BLOCK; i++) {
            if (have >= 2) { int dd = d[i] - 2 * y1 + y2; if (dd < 0) dd = -dd; if (dd > *d2max) *d2max = dd; }
            y2 = y1; y1 = d[i]; have++;
        }
    }
    *trim = b->src.trim;
    return !b->underruns && !b->overruns;
}
static void test_asrc(void)
{
    int rows = 1, shift = 1, bound = 1;
    for (unsigned p = 0; p <= 32u; p++) {
        int32_t sum = 0, abs = 0; for (unsigned k = 0; k < 16u; k++) { sum += sc_asrc_fir[p][k]; abs += sc_asrc_fir[p][k] < 0 ? -sc_asrc_fir[p][k] : sc_asrc_fir[p][k]; }
        rows &= sum == 32768; bound &= abs < 65536 - 16;
    }
    for (unsigned k = 1; k < 16u; k++) shift &= sc_asrc_fir[32][k] == sc_asrc_fir[0][k - 1u];
    CHECK("asrc table: every row sums to 32768, |row| < 2^16, end row = row 0 one tap on", rows && bound && shift && sizeof sc_asrc_fir == 1056u);
    static sc_asrc a; int dc = 1;
    static const uint32_t fr[] = { 0u, 0x08000000u, 0x40000000u, 0x80000000u, 0xC0000000u, 0x12345678u, 0xFFFFF000u };
    static const int16_t lv[] = { 12345, 32767, -32768, -1, 0 };
    for (unsigned i = 0; i < 7u; i++) for (unsigned j = 0; j < 5u; j++) { sc_asrc_init(&a, 0, 1); sc_asrc_prime(&a, lv[j]); a.frac = fr[i]; dc &= sc_asrc_out(&a) == lv[j]; }
    CHECK("asrc DC: bit-exact on every phase, full scale both ways", dc);
    double sub = 0, band = 0, hf = 0, top = 0;
    for (unsigned i = 0; i < 7u; i++) {
        static const double sb[] = { 30, 40, 60 }, ab[] = { 1000, 5000, 10000 };
        for (unsigned j = 0; j < 3u; j++) { double g = fabs(asrc_gain_db(sb[j], fr[i])); if (g > sub) sub = g; g = fabs(asrc_gain_db(ab[j], fr[i])); if (g > band) band = g; }
        double g = fabs(asrc_gain_db(15000, fr[i])); if (g > hf) hf = g;
        g = asrc_gain_db(18000, fr[i]); if (-g > top) top = -g;
    }
    printf("   asrc response, worst over 7 phases: 30-60 Hz %.4f dB, 1-10 kHz %.4f dB, 15 kHz %.3f dB, 18 kHz -%.2f dB\n", sub, band, hf, top);
    CHECK("asrc sub-bass: 30/40/60 Hz within 0.01 dB on every phase", sub < 0.01);
    CHECK("asrc audio band: 1/5/10 kHz within 0.05 dB on every phase", band < 0.05);
    CHECK("asrc top: 15 kHz within 0.25 dB, 18 kHz rolled off < 3 dB", hf < 0.25 && top < 3.0);
    // servo: trim follows the fill, low-passed, clamped at 1200 ppm
    sc_asrc_init(&a, 2048, 1024);
    for (unsigned k = 0; k < 20000u; k++) sc_asrc_servo(&a, 4096);
    int clamp = a.trim > 0 && a.trim <= SC_ASRC_TRIM_MAX && a.trim > SC_ASRC_TRIM_MAX - 8192;
    for (unsigned k = 0; k < 20000u; k++) sc_asrc_servo(&a, 0);
    CHECK("asrc servo: full fill -> +1200 ppm, empty -> -1200 ppm, clamped", clamp && a.trim < 0 && a.trim >= -SC_ASRC_TRIM_MAX && a.trim < -SC_ASRC_TRIM_MAX + 8192);
    uint32_t need0, f0; a.trim = 0; a.frac = 0; need0 = sc_asrc_need(&a, &f0);
    uint32_t f1; a.trim = 1000; a.frac = 0xFFFFFF00u; uint32_t need2 = sc_asrc_need(&a, &f1);
    uint32_t f2; a.trim = -1000; a.frac = 100u; uint32_t needz = sc_asrc_need(&a, &f2);
    CHECK("asrc need: 1 at trim 0, 2 on a carry, 0 on a borrow", need0 == 1u && f0 == 0u && need2 == 2u && f1 == 0xFFFFFF00u + 1000u && needz == 0u && f2 == (uint32_t)(100 - 1000));
    // closed loop at the tolerance and at 0, through the real 4,096-frame ring
    static const double ppm[] = { 1000, -1000, 250, 0 };
    for (unsigned i = 0; i < 4u; i++) {
        static sc_btin b; int32_t trim; uint32_t lo, hi; int d2;
        int ok = asrc_drift(ppm[i], &trim, &lo, &hi, &d2, &b);
        double got = (double)trim / 4294967296.0 * 1e6;
        char name[96]; snprintf(name, sizeof name, "asrc drift %+g ppm: no underrun/overrun, trim %+.1f ppm, fill %u..%u, no click (d2 %d)", ppm[i], got, lo, hi, d2);
        CHECK(name, ok && fabs(got - ppm[i]) < 20.0 && lo > 128u && hi < 4096u - 128u && d2 < 250);
    }
}


#define CC10X(cc, v) sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB9, (cc), (v))
// ---- Clash mode v1: the clock's source, chained volleys, the crate, the Bluetooth tune's fallback ----
static uint32_t last_go(const sc_clash *c) { return c->log[(c->nlog - 1u) % SC_CLASH_LOG].tick; }   // last entry tick

static int32_t bpm_st[2];   // the high-pass states of the unit tests' tap
static int16_t bpm_click(uint32_t t, uint32_t period) { uint32_t p = t % period; return p < 441u ? (int16_t)((p / 22u) & 1u ? -12000 : 12000) : 0; }
static void bpm_feed_s(sc_bpm *b, uint32_t *t, uint32_t period, uint32_t secs)   // clicks (0: silence), fed and worked
{
    int16_t x[SC_BLOCK];
    for (uint32_t i = 0; i < secs * 44100u / SC_BLOCK; i++) {
        for (uint32_t j = 0; j < SC_BLOCK; j++, (*t)++) x[j] = period ? bpm_click(*t, period) : 0;
        sc_bpm_feed(b, sc_bpm_energy(bpm_st, x, SC_BLOCK), SC_BLOCK, 0); sc_bpm_work(b);
    }
}
#define bpm_usb_s(e, t, p, secs, nt) bpm_usb_n(e, t, p, (secs) * 44100u / SC_BLOCK, nt)
static int bpm_near(uint32_t v, uint32_t want) { return v * 1000u >= want * 985u && v * 1000u <= want * 1015u; }   // 1.5 %
static void bpm_usb_n(sc_engine *e, uint32_t *t, uint32_t period, uint32_t blocks, uint32_t *nudge_tick)   // USB clicks, rendered
{
    static int16_t out[SC_BLOCK], mono[SC_BLOCK];
    for (uint32_t i = 0; i < blocks; i++) {
        for (uint32_t j = 0; j < SC_BLOCK; j++, (*t)++) mono[j] = bpm_click(*t, period);
        const uint32_t was = e->clock.bpm_x100;
        sc_usbroute_block(&e->usbr, SC_BLOCK); sc_engine_usb_block(e, mono); sc_engine_render(e, out, SC_BLOCK);
        if (nudge_tick && e->clock.bpm_x100 != was) *nudge_tick = e->clock.tick;
    }
}
static void test_bpm(void)
{
    _Static_assert(sizeof(sc_bpm) <= SC_BPM_RAM_BYTES, "sc_bpm exceeds SC_BPM_RAM_BYTES");
    static sc_bpm b; uint32_t t = 0;
    sc_bpm_init(&b, 44100); sc_bpm_bar(&b, 0, SC_CLK_BAR_TICKS, 12000);
    CHECK("bpm: 60..180 BPM lags held", b.nlag <= SC_BPM_NLAG && b.k_x100 / (b.lag_lo + 1u) >= SC_BPM_MAX_X100 && b.k_x100 / (b.lag_lo + b.nlag - 1u) <= SC_BPM_MIN_X100);
    bpm_feed_s(&b, &t, 35280, 10);
    CHECK("bpm: 75 BPM clicks lock within 1.5 %", b.state == SC_BPM_LOCKED && bpm_near(b.lock_x100, 7500) && b.conf >= SC_BPM_CONF_MIN);
    CHECK("bpm: DISPLAY never moves the clock", !sc_bpm_bar(&b, SC_CLK_BAR_TICKS, SC_CLK_BAR_TICKS, 11000) && !b.nudges);
    uint32_t f0 = b.folds; bpm_feed_s(&b, &t, 17640, 10);
    CHECK("bpm: double-time (150) against a 75 lock: the lock holds", b.state == SC_BPM_LOCKED && bpm_near(b.lock_x100, 7500) && f0 <= b.folds);
    bpm_feed_s(&b, &t, 17640, 2);
    uint32_t rs = b.restarts; bpm_feed_s(&b, &t, 0, 1);
    CHECK("bpm: 1 s of silence (a break): the lock kept", b.restarts == rs && b.state == SC_BPM_LOCKED);
    bpm_feed_s(&b, &t, 0, 2);
    CHECK("bpm: a 1.5 s+ gap (between tracks): restarted, no stale lock", b.restarts > rs && b.state == SC_BPM_SEARCH && !b.lock_x100);
    bpm_feed_s(&b, &t, 35280, 10);
    CHECK("bpm: ...and the next track locks afresh", b.state == SC_BPM_LOCKED && bpm_near(b.lock_x100, 7500));
    sc_bpm_reset(&b); sc_bpm_bar(&b, 0, SC_CLK_BAR_TICKS, 8000);
    bpm_feed_s(&b, &t, 33075, 10);
    CHECK("bpm: 80 BPM locks", b.state == SC_BPM_LOCKED && bpm_near(b.lock_x100, 8000));
    f0 = b.folds; bpm_feed_s(&b, &t, 16538, 10);
    CHECK("bpm: double-time (160) against an 80 lock: the lock holds", b.state == SC_BPM_LOCKED && bpm_near(b.lock_x100, 8000));
    sc_bpm_cmd(&b, SC_BPM_CMD_MODE, SC_BPM_FOLLOW);
    uint32_t v = sc_bpm_bar(&b, 2u * SC_CLK_BAR_TICKS, SC_CLK_BAR_TICKS, 12000);
    CHECK("bpm: FOLLOW: the lock at a bar line", v == b.lock_x100 && !sc_bpm_bar(&b, 2u * SC_CLK_BAR_TICKS + 5u, SC_CLK_BAR_TICKS, 12000));
    CHECK("bpm: FOLLOW: within the hysteresis, no nudge", !sc_bpm_bar(&b, 3u * SC_CLK_BAR_TICKS, SC_CLK_BAR_TICKS, b.lock_x100 + SC_BPM_HYST_X100 - 1u));
    CHECK("bpm: FOLLOW hysteresis 1.5 BPM: 1 BPM off no nudge, 2 BPM off one", !sc_bpm_bar(&b, 4u * SC_CLK_BAR_TICKS, SC_CLK_BAR_TICKS, b.lock_x100 + 100u)
          && sc_bpm_bar(&b, 5u * SC_CLK_BAR_TICKS, SC_CLK_BAR_TICKS, b.lock_x100 + 200u) == b.lock_x100);
    {   // the skank's triplet flip: 3:2 and 2:3 against a lock fold onto it
        static sc_bpm s; uint32_t ts = 0;
        sc_bpm_init(&s, 44100); sc_bpm_bar(&s, 0, SC_CLK_BAR_TICKS, 7000);
        bpm_feed_s(&s, &ts, 37800, 10);
        const int l70 = s.state == SC_BPM_LOCKED && bpm_near(s.lock_x100, 7000); uint32_t f = s.folds;
        bpm_feed_s(&s, &ts, 25200, 10);
        CHECK("bpm: 3:2 (105 heard) against a 70 lock: folded, the lock holds", l70 && s.state == SC_BPM_LOCKED && bpm_near(s.lock_x100, 7000) && s.folds > f);
        sc_bpm_reset(&s); sc_bpm_bar(&s, 0, SC_CLK_BAR_TICKS, 10500);
        bpm_feed_s(&s, &ts, 25200, 10); f = s.folds; const int l105 = s.state == SC_BPM_LOCKED && bpm_near(s.lock_x100, 10500);
        bpm_feed_s(&s, &ts, 37800, 10);
        CHECK("bpm: 2:3 (70 heard) against a 105 lock: folded, the lock holds", l105 && s.state == SC_BPM_LOCKED && bpm_near(s.lock_x100, 10500) && s.folds > f);
        // the felt window: a one-drop heard at 2x (140) or 1/2x (60, from scratch) reads 70 / 120
        sc_bpm_reset(&s); sc_bpm_bar(&s, 0, SC_CLK_BAR_TICKS, 12000); bpm_feed_s(&s, &ts, 18900, 10);
        const int w140 = s.state == SC_BPM_LOCKED && bpm_near(s.lock_x100, 7000);
        sc_bpm_reset(&s); sc_bpm_bar(&s, 0, SC_CLK_BAR_TICKS, 12000); bpm_feed_s(&s, &ts, 44100, 10);
        const int w60 = s.state == SC_BPM_LOCKED && bpm_near(s.lock_x100, 6000);
        sc_bpm_reset(&s); sc_bpm_bar(&s, 0, SC_CLK_BAR_TICKS, 12000); bpm_feed_s(&s, &ts, 20354, 10);   // 130 heard: Real Situation's 2x
        const int w130 = s.state == SC_BPM_LOCKED && bpm_near(s.lock_x100, 6500);
        CHECK("bpm: felt window 60-120: 140 heard locks 70, 60 stays 60, 130 locks 65", w140 && w60 && w130);
        // post-guard: a ~65 lock hearing its 3:2 (97.5) folds to the lock; a 2:3 off a ~110 lock that lands past 120 is folded back
        f0 = s.folds; bpm_feed_s(&s, &ts, 27138, 6);
        CHECK("bpm: post-guard: 3:2 (97.5) off a 65 lock folds onto it, the lock in the window", s.state == SC_BPM_LOCKED && bpm_near(s.lock_x100, 6500)
              && s.folds > f0 && s.lock_x100 >= SC_BPM_FELT_LO && s.lock_x100 <= SC_BPM_FELT_HI);
        sc_bpm_reset(&s); sc_bpm_bar(&s, 0, SC_CLK_BAR_TICKS, 12000); bpm_feed_s(&s, &ts, 22252, 8);   // 118.9 heard
        uint32_t hi = 0; for (uint32_t i = 0; i < 10u * 44100u / SC_BLOCK; i++) {
            int16_t y[SC_BLOCK]; for (uint32_t j = 0; j < SC_BLOCK; j++, ts++) y[j] = bpm_click(ts, 21600);   // 122.5 heard: past the top
            sc_bpm_feed(&s, sc_bpm_energy(bpm_st, y, SC_BLOCK), SC_BLOCK, 0); sc_bpm_work(&s);
            for (uint32_t k = 0; k < s.n_hist; k++) if (s.hist[k] > hi) hi = s.hist[k];
            if (s.lock_x100 > hi) hi = s.lock_x100;
        }
        CHECK("bpm: post-guard clamp: no estimate or lock past 120 (122.5 heard)", hi && hi <= SC_BPM_FELT_HI);
        // ~3 s to the first estimate
        sc_bpm_reset(&s); sc_bpm_bar(&s, 0, SC_CLK_BAR_TICKS, 12000);
        uint32_t first = 0; { int16_t y[SC_BLOCK];
          for (uint32_t i = 0; i < 6u * 44100u / SC_BLOCK && !s.analyses; i++, first += SC_BLOCK) {
              for (uint32_t j = 0; j < SC_BLOCK; j++, ts++) y[j] = bpm_click(ts, 26460);
              sc_bpm_feed(&s, sc_bpm_energy(bpm_st, y, SC_BLOCK), SC_BLOCK, 0); sc_bpm_work(&s);
          } }
        CHECK("bpm: the first estimate after ~3 s of audio (not 4.5)", s.analyses == 1u && first >= 29u * 4410u && first <= 34u * 4410u);
        // the high-pass tap: a loud bass swelling at 78 BPM under quiet 90 BPM skank clicks: the clicks win
        sc_bpm_reset(&s); sc_bpm_bar(&s, 0, SC_CLK_BAR_TICKS, 12000);
        { int16_t y[SC_BLOCK]; int32_t hs[2] = {0, 0};
          for (uint32_t i = 0; i < 12u * 44100u / SC_BLOCK; i++) {
              for (uint32_t j = 0; j < SC_BLOCK; j++, ts++) {
                  const float ph = (float)(ts % 33923u) / 33923.0f, env = ph < 0.25f ? ph * 4.0f : ph < 0.5f ? 2.0f - ph * 4.0f : 0.0f;
                  y[j] = (int16_t)(14000.0f * env * sinf(6.2831853f * 55.0f * (float)ts / 44100.0f) + (float)bpm_click(ts, 29400) / 4.0f);
              }
              sc_bpm_feed(&s, sc_bpm_energy(hs, y, SC_BLOCK), SC_BLOCK, 0); sc_bpm_work(&s);
          } }
        CHECK("bpm: high-pass tap: 90 BPM skank over a 78 BPM bass swell locks 90", s.state == SC_BPM_LOCKED && bpm_near(s.lock_x100, 9000));
        // lock-in: SC_BPM_LOCK_N agreeing estimates, not fewer
        sc_bpm_reset(&s); sc_bpm_bar(&s, 0, SC_CLK_BAR_TICKS, 12000);
        uint32_t good_at_lock = 0; int16_t x[SC_BLOCK];
        for (uint32_t i = 0; i < 12u * 44100u / SC_BLOCK && s.state != SC_BPM_LOCKED; i++) {
            for (uint32_t j = 0; j < SC_BLOCK; j++, ts++) x[j] = bpm_click(ts, 26460);
            sc_bpm_feed(&s, sc_bpm_energy(bpm_st, x, SC_BLOCK), SC_BLOCK, 0); sc_bpm_work(&s);
            good_at_lock = s.analyses - s.lowconf;
        }
        CHECK("bpm: lock-in takes 4 agreeing estimates", s.state == SC_BPM_LOCKED && good_at_lock >= SC_BPM_LOCK_N && SC_BPM_LOCK_N >= 4u);
        // slew: the music drifts 100 -> 101.5 (in tolerance): the lock follows at <= 1 BPM an analysis
        uint32_t prev = s.lock_x100, maxstep = 0;
        for (uint32_t i = 0; i < 8u * 44100u / SC_BLOCK; i++) {
            for (uint32_t j = 0; j < SC_BLOCK; j++, ts++) x[j] = bpm_click(ts, 26069);
            sc_bpm_feed(&s, sc_bpm_energy(bpm_st, x, SC_BLOCK), SC_BLOCK, 0); sc_bpm_work(&s);
            const uint32_t st = s.lock_x100 > prev ? s.lock_x100 - prev : prev - s.lock_x100; if (st > maxstep) maxstep = st; prev = s.lock_x100;
        }
        CHECK("bpm: a drifting tempo: the lock slews (<= 1 BPM a step) and arrives", s.state == SC_BPM_LOCKED && maxstep <= SC_BPM_SLEW_X100
              && bpm_near(s.lock_x100, 10150));
    }
    sc_bpm_cmd(&b, SC_BPM_CMD_MODE, SC_BPM_DISPLAY);
    for (int i = 0; i < 4; i++) { sc_bpm_cmd(&b, SC_BPM_CMD_TAP, 0); sc_bpm_feed(&b, 0, 22050, SC_BPM_HOLD_NOSTREAM); }   // a tap each 0.5 s
    CHECK("bpm: tap tempo (4 taps at 0.5 s): 120, due at the next bar", b.tap_x100 == 12000 && b.pending == 12000
          && !sc_bpm_bar(&b, 5u * SC_CLK_BAR_TICKS + 7u, SC_CLK_BAR_TICKS, 9000) && sc_bpm_bar(&b, 6u * SC_CLK_BAR_TICKS, SC_CLK_BAR_TICKS, 9000) == 12000);
    // the engine: USB audio in, route off (no frames delivered), then routed; CPU2 (mock) runs the worker
    static sc_evq q; static sc_engine u; sc_cpu2_ops ops = { m_start, m_alive, 0, m_run, m_wait }; sc_cpu2 c; static sc_bpm eb;
    sc_cpu2_init(&c, &ops); up = 1; beat = 1; sc_cpu2_poll(&c); sc_cpu2_poll(&c);
    sc_evq_init(&q); sc_engine_init(&u, 44100, 12000, &q, &c, dub_buf, 1024); sc_engine_attach_bpm(&u, &eb); sc_engine_usb_in(&u, 1);
    t = 0; bpm_usb_s(&u, &t, 29400, 1, 0);
    CHECK("bpm engine: USB route off (no samples): held, nothing fed", eb.hold == SC_BPM_HOLD_USB_OFF && eb.w == 0);
    sc_event arm = { u.clock.tick, SC_EV_BPM, 0, SC_PORT_LOCAL, SC_BPM_CMD_ARM, 0, SC_TRACK_GLOBAL }; sc_evq_push(&q, &arm);
    sc_usbroute_want(&u.usbr, 1); uint32_t nt = 0; bpm_usb_s(&u, &t, 29400, 14, &nt);
    CHECK("bpm engine: routed, 90 BPM: locked, ARM set the clock once, on a bar line", eb.hold == SC_BPM_HOLD_NONE && eb.state == SC_BPM_LOCKED
          && bpm_near(eb.lock_x100, 9000) && u.clock.bpm_x100 == eb.lock_x100 && eb.nudges == 1 && eb.mode == SC_BPM_DISPLAY && nt % SC_CLK_BAR_TICKS == 0);
    const uint32_t lk = eb.lock_x100; uint32_t w = eb.w;
    sc_usbroute_want(&u.usbr, 0); bpm_usb_s(&u, &t, 29400, 1, 0);
    CHECK("bpm engine: route off again: held, the history and lock frozen", eb.hold == SC_BPM_HOLD_USB_OFF && eb.w - w < 4u && eb.state == SC_BPM_LOCKED && eb.lock_x100 == lk);
    sc_usbroute_want(&u.usbr, 1); bpm_usb_s(&u, &t, 29400, 1, 0);
    const uint8_t cs = u.clash.state; uint8_t why[3];
    u.clash.state = SC_CLASH_JUDGE; w = eb.w; bpm_usb_s(&u, &t, 29400, 1, 0); why[0] = eb.hold; const uint32_t wj = eb.w - w;
    u.clash.state = SC_CLASH_RELOAD; u.clash.t0 = u.clock.tick; w = eb.w;   // a pull-up just begun (its reload timer from here)
    bpm_usb_n(&u, &t, 29400, 64, 0);
    why[1] = eb.hold; const uint32_t wp = eb.w - w;
    u.clash.state = cs; u.scrub.duck = 1; w = eb.w; bpm_usb_s(&u, &t, 29400, 1, 0); why[2] = eb.hold; u.scrub.duck = 0;
    CHECK("bpm engine: judging / pull-up / rewind hold, nothing fed", why[0] == SC_BPM_HOLD_JUDGE && why[1] == SC_BPM_HOLD_PULLUP
          && why[2] == SC_BPM_HOLD_REWIND && wj == 0 && wp == 0 && eb.w == w && eb.lock_x100 == lk);
    sc_engine_live(&u, 1); bpm_usb_s(&u, &t, 29400, 1, 0);
    CHECK("bpm engine: live MIDI under audible USB audio: the audio wins, still listening", eb.hold == SC_BPM_HOLD_NONE);
    sc_engine_usb_in(&u, 0); w = eb.w; bpm_usb_s(&u, &t, 29400, 1, 0);
    CHECK("bpm engine: live MIDI notes, no stream: held (live)", eb.hold == SC_BPM_HOLD_LIVE && eb.w == w && eb.state == SC_BPM_LOCKED);
    sc_engine_live(&u, 0); bpm_usb_s(&u, &t, 29400, 1, 0);
    CHECK("bpm engine: the crate / synth alone: held (no stream)", eb.hold == SC_BPM_HOLD_NOSTREAM);
    // no CPU2: the worker never runs on CPU0
    static sc_engine n0; static sc_bpm nb; sc_evq_init(&q);
    sc_engine_init(&n0, 44100, 12000, &q, 0, dub_buf, 1024); sc_engine_attach_bpm(&n0, &nb); sc_engine_usb_in(&n0, 1); sc_usbroute_want(&n0.usbr, 1);
    t = 0; bpm_usb_s(&n0, &t, 29400, 8, 0);
    CHECK("bpm engine: no CPU2: held (no CPU2), no analysis on CPU0", nb.hold == SC_BPM_HOLD_NO_CPU2 && nb.analyses == 0 && n0.clock.bpm_x100 == 12000);
}
// clkauto: USB clicks (0: none), MIDI clock at clk_bpm from SC_PORT_UART (0: none), notes each 0.5 s (from that port)
static void ca_run(sc_engine *e, sc_evq *q, uint32_t *t, uint32_t usb_period, uint32_t clk_bpm, int notes, uint32_t secs)
{
    static int16_t out[SC_BLOCK], mono[SC_BLOCK];
    for (uint32_t i = 0; i < secs * 44100u / SC_BLOCK; i++) {
        const uint64_t a = *t, b = a + SC_BLOCK;
        if (clk_bpm && b * clk_bpm * 24u / 2646000u > a * clk_bpm * 24u / 2646000u) {
            sc_event c = { e->clock.tick, SC_EV_CLOCK, 0, SC_PORT_UART, 0, 0, SC_TRACK_GLOBAL }; sc_evq_push(q, &c);
        }
        if (notes && a % 22050u < SC_BLOCK) {
            sc_event on = { e->clock.tick, SC_EV_NOTE_ON, 0, SC_PORT_UART, 60, 100, SC_TRACK_SYNTH }, off = on;
            off.type = SC_EV_NOTE_OFF; off.d2 = 0; sc_evq_push(q, &on); sc_evq_push(q, &off);
        }
        if (usb_period) {
            for (uint32_t j = 0; j < SC_BLOCK; j++) mono[j] = bpm_click((uint32_t)a + j, usb_period);
            sc_usbroute_block(&e->usbr, SC_BLOCK); sc_engine_usb_block(e, mono);
        } else sc_usbroute_block(&e->usbr, SC_BLOCK);
        sc_engine_render(e, out, SC_BLOCK);
        *t += SC_BLOCK;
    }
}
static void test_clkauto(void)
{
    static sc_evq q; static sc_engine e; static sc_bpm b; sc_cpu2_ops ops = { m_start, m_alive, 0, m_run, m_wait }; sc_cpu2 c;
    sc_cpu2_init(&c, &ops); up = 1; beat = 1; sc_cpu2_poll(&c); sc_cpu2_poll(&c);
    sc_evq_init(&q); sc_engine_init(&e, 44100, 12000, &q, &c, dub_buf, 1024); sc_engine_attach_bpm(&e, &b);
    uint32_t t = 0;
    ca_run(&e, &q, &t, 0, 100, 0, 2);
    CHECK("clkauto: off (default): MIDI clock ignored, INT", !e.cauto.on && e.csrc.src == SC_CLK_INT && e.cauto.tier == SC_CLKA_INT);
    sc_event au = { e.clock.tick, SC_EV_BPM, 0, SC_PORT_LOCAL, SC_BPM_CMD_AUTO, 1, SC_TRACK_GLOBAL }; sc_evq_push(&q, &au);
    ca_run(&e, &q, &t, 0, 100, 0, 3);
    CHECK("clkauto: MIDI clock without notes: ignored, INT", e.cauto.on && e.cauto.tier == SC_CLKA_INT && e.csrc.src == SC_CLK_INT && e.clock.bpm_x100 == 12000);
    ca_run(&e, &q, &t, 0, 100, 1, 3);
    CHECK("clkauto: MIDI clock + notes: 2nd tier, the port followed", e.cauto.tier == SC_CLKA_MIDI && e.csrc.src == SC_PORT_UART + 1u
          && e.csrc.bpm_x100 >= 9900 && e.csrc.bpm_x100 <= 10100 && e.echo.bpm_x100 == e.csrc.bpm_x100);
    sc_echo_set_sync(&e.echo, 1);   // TEMPO SYNC on (a division)
    sc_engine_usb_in(&e, 1); sc_usbroute_want(&e.usbr, 1);
    ca_run(&e, &q, &t, 29400, 100, 1, 14);
    CHECK("clkauto: BT / USB locked: 1st tier over MIDI, INT at the lock", e.cauto.tier == SC_CLKA_AUDIO && e.csrc.src == SC_CLK_INT
          && b.state == SC_BPM_LOCKED && bpm_near(b.lock_x100, 9000) && e.clock.bpm_x100 == b.lock_x100);
    CHECK("clkauto: echo TEMPO SYNC on follows the audio-locked clock", e.echo.bpm_x100 == e.clock.bpm_x100 && e.echo.sync_ms > 0.0f);
    CHECK("clkauto: telemetry: beat / tick in range, onsets measured near the beat", e.cauto.beat < 4u && e.cauto.tick_in_beat < SC_PPQN
          && e.cauto.onsets > 10u && e.cauto.onset_off_x16 >= -12 * 16 && e.cauto.onset_off_x16 <= 12 * 16);
    const uint32_t lk = e.clock.bpm_x100, sw = e.cauto.switches;
    sc_usbroute_want(&e.usbr, 0); ca_run(&e, &q, &t, 29400, 100, 1, 1);
    CHECK("clkauto: a 1 s USB dropout: the audio tier rides it out", e.cauto.tier == SC_CLKA_AUDIO && e.clock.bpm_x100 == lk && e.cauto.switches == sw);
    sc_usbroute_want(&e.usbr, 1); ca_run(&e, &q, &t, 29400, 100, 1, 1);
    e.scrub.duck = 1; ca_run(&e, &q, &t, 29400, 100, 1, 3); const uint8_t rh = b.hold; e.scrub.duck = 0;
    CHECK("clkauto: a 3 s rewind: frozen, no switch, the tempo kept", e.cauto.tier == SC_CLKA_AUDIO && e.clock.bpm_x100 == lk && e.cauto.switches == sw && rh == SC_BPM_HOLD_REWIND);
    sc_event tp = { e.clock.tick, SC_EV_TEMPO, 0, SC_PORT_LOCAL, 0, 0, SC_TRACK_GLOBAL };
    sc_usbroute_want(&e.usbr, 0); ca_run(&e, &q, &t, 29400, 100, 1, 3);
    CHECK("clkauto: USB lost past the dropout hold: the lock dropped, MIDI (2nd)", e.cauto.tier == SC_CLKA_MIDI && e.cauto.demotes == 1u
          && b.state == SC_BPM_SEARCH && e.csrc.src == SC_PORT_UART + 1u);
    ca_run(&e, &q, &t, 0, 0, 1, 1);
    CHECK("clkauto: MIDI clock stops: INT (3rd), the measured tempo carried", e.cauto.tier == SC_CLKA_INT && e.csrc.src == SC_CLK_INT
          && e.clock.bpm_x100 >= 9900 && e.clock.bpm_x100 <= 10100);
    // echo: a tempo set mid-bar reaches a synced echo only at the bar line
    { int16_t o[SC_BLOCK]; for (int i = 0; i < 200 && e.cauto.tick_in_beat != 5u; i++) sc_engine_render(&e, o, SC_BLOCK); }   // mid-bar
    const uint32_t eb = e.echo.bpm_x100; tp.tick = e.clock.tick; tp.d1 = 14000u >> 8; tp.d2 = 14000u & 255u; sc_evq_push(&q, &tp);
    { int16_t o[SC_BLOCK]; sc_engine_render(&e, o, SC_BLOCK); sc_engine_render(&e, o, SC_BLOCK); }
    const uint32_t mid = e.echo.bpm_x100;
    ca_run(&e, &q, &t, 0, 0, 0, 3);
    CHECK("clkauto: echo sync on: a tempo change waits for the bar line", e.clock.bpm_x100 == 14000 && mid == eb && e.echo.bpm_x100 == 14000);
    // TEMPO SYNC off: the RATE knob sets the delay, whatever the clock does
    sc_echo_set_sync(&e.echo, SC_ECHO_FREE); sc_echo_set_rate(&e.echo, 100);
    tp.tick = e.clock.tick; tp.d1 = 9000u >> 8; tp.d2 = 9000u & 255u; sc_evq_push(&q, &tp); ca_run(&e, &q, &t, 0, 0, 0, 3);
    CHECK("clkauto: echo sync off: the RATE knob, no clock sync", e.echo.sync == SC_ECHO_FREE && e.echo.sync_ms == 0.0f
          && e.echo.rate > 0.78f && e.echo.rate < 0.79f && e.clock.bpm_x100 == 9000);
    sc_clkauto_set(&e.cauto, &e.csrc, &e.clock, 0);
    ca_run(&e, &q, &t, 0, 100, 1, 2);
    sc_event c40 = { e.clock.tick, SC_EV_CC, 9, SC_PORT_LOCAL, SC_CC_BPM_SYNC, 127, SC_TRACK_SHOT }; sc_evq_push(&q, &c40); ca_run(&e, &q, &t, 0, 0, 0, 1);
    const int on40 = e.cauto.on; c40.tick = e.clock.tick; c40.d2 = 70; sc_evq_push(&q, &c40); ca_run(&e, &q, &t, 0, 0, 0, 1);
    CHECK("clkauto: CC 40: 127 AUTO on, 70 FOLLOW (AUTO off)", on40 && !e.cauto.on && b.mode == SC_BPM_FOLLOW);
    c40.tick = e.clock.tick; c40.d2 = 0; sc_evq_push(&q, &c40); ca_run(&e, &q, &t, 0, 0, 0, 1);
    CHECK("clkauto: AUTO off again (opt-out): MIDI clock + notes ignored", !e.cauto.on && e.csrc.src == SC_CLK_INT && e.clock.bpm_x100 == 9000);
}
static void test_clocksrc(void)
{
    sc_clock k; sc_clocksrc s;
    sc_clock_init(&k, 44100, 12000); sc_clocksrc_init(&s);
    CHECK("clocksrc: INT by default, the sample clock runs", s.src == SC_CLK_INT && sc_clocksrc_block(&s, &k, 22050) == 24 && k.tick == 24);
    CHECK("clocksrc: INT ignores MIDI clock (counted)", !sc_clocksrc_rt(&s, &k, 0xF8, SC_PORT_USB) && k.tick == 24 && s.ignored == 1);
    sc_clocksrc_tempo(&s, &k, 50); CHECK("clocksrc: the tempo seam clamps (INT)", k.bpm_x100 == 2000);
    sc_clocksrc_tempo(&s, &k, 12000);
    sc_clocksrc_set(&s, sc_clocksrc_cc(40));   // CC 117 = 40: USB
    CHECK("clocksrc: CC 117 picks USB; samples no longer tick", s.src == SC_CLK_USB && !sc_clocksrc_block(&s, &k, 44100) && k.tick == 24);
    CHECK("clocksrc: a sender with no transport: its ticks alone run it", sc_clocksrc_rt(&s, &k, 0xF8, SC_PORT_USB) && k.tick == 25);
    uint32_t ig = s.ignored;
    CHECK("clocksrc: TRS / BLE clock and Start ignored (source-port filter)", !sc_clocksrc_rt(&s, &k, 0xF8, SC_PORT_UART)
          && !sc_clocksrc_rt(&s, &k, 0xFA, SC_PORT_BLE) && k.tick == 25 && s.ignored == ig + 2);
    sc_clocksrc_rt(&s, &k, 0xFA, SC_PORT_USB);
    CHECK("clocksrc: Start lands on the next bar line", k.tick == 96 && s.running);
    sc_clocksrc_rt(&s, &k, 0xFC, SC_PORT_USB);
    for (int i = 0; i < 10; i++) sc_clocksrc_rt(&s, &k, 0xF8, SC_PORT_USB);
    CHECK("clocksrc: Stop holds the clock (ticks after it do not count)", k.tick == 96 && !s.running);
    sc_clocksrc_rt(&s, &k, 0xFB, SC_PORT_USB);
    uint32_t acc = 0;   // 120 BPM: a tick every 918.75 samples, in whole-sample blocks
    for (int i = 0; i < 24 * 4; i++) { uint32_t n = (uint32_t)((i + 1) * 91875 / 100) - acc; acc += n; sc_clocksrc_block(&s, &k, n); sc_clocksrc_rt(&s, &k, 0xF8, SC_PORT_USB); }
    CHECK("clocksrc: Continue runs on; 96 ticks a bar", k.tick == 192 && !s.quiet);
    CHECK("clocksrc: tempo measured within 1 % (display)", s.bpm_x100 >= 11880 && s.bpm_x100 <= 12120);
    sc_clocksrc_tempo(&s, &k, 9000);
    CHECK("clocksrc: the tempo seam leaves an external source alone", k.bpm_x100 == 12000);
    const uint32_t lost = s.lost;   // (the 1 s with no ticks after CC 117 already counted one)
    sc_clocksrc_block(&s, &k, 22050);
    CHECK("clocksrc: the source going quiet holds the clock, counted once", s.quiet && s.lost == lost + 1u && k.tick == 192);
    sc_clocksrc_block(&s, &k, 44100); CHECK("clocksrc: ...once", s.lost == lost + 1u);
    sc_clocksrc_set(&s, SC_CLK_INT);
    CHECK("clocksrc: back to INT: the sample clock from where it was", s.running && sc_clocksrc_block(&s, &k, 22050) == 24 && k.tick == 216);
    sc_clocksrc_set(&s, 200); CHECK("clocksrc: out of range clamps to the last port", s.src == SC_CLK_BLE);
}

static void test_clash_mode(void)
{
    static sc_midi_router r; static sc_engine e; int16_t out[SC_BLOCK];
    sc_bank none; sc_bank_load(&none, 0, 0);
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &none);
    CC10X(SC_CC_CLASH_MODE, 127); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("clash mode: CC 118 turns it on while idle", e.clash.cfg.chain == 1);
    for (int b = 0; b < 1000; b++) sc_engine_render(&e, out, SC_BLOCK);   // off the bar line: tick 21
    const uint32_t go = e.clock.tick;
    CC10X(SC_CC_CLASH_START, 127); play_until(&e, SC_CLASH_PLAYING, out);
    const uint32_t v0 = last_go(&e.clash);
    CHECK("clash mode: GO arms, the first volley starts on a bar line a bar or more on", go % SC_CLASH_BAR && v0 % SC_CLASH_BAR == 0
          && v0 >= go + e.clash.cfg.arm_ticks && v0 < go + e.clash.cfg.arm_ticks + SC_CLASH_BAR && e.clash.side == 0 && e.clash.round == 0);
    CC10X(SC_CC_CLASH_MODE, 0); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("clash mode: CC 118 refused mid-clash (counted)", e.clash.cfg.chain == 1 && e.clash.rejected == 1);
    uint32_t starts = e.groove.starts;
    for (int b = 0; b < 100000 && e.clash.round == 0; b++) sc_engine_render(&e, out, SC_BLOCK);
    CHECK("clash mode: 16 bars on, side B's volley, no JUDGE between", e.clash.state == SC_CLASH_PLAYING && e.clash.side == 1
          && e.clash.round == 1 && last_go(&e.clash) == v0 + 16u * SC_CLASH_BAR && e.groove.starts == starts + 1);
    for (int b = 0; b < 400; b++) sc_engine_render(&e, out, SC_BLOCK);
    CC10X(SC_CC_CLASH_RELOAD, 127); play_until(&e, SC_CLASH_RELOAD, out); play_until(&e, SC_CLASH_PLAYING, out);
    const uint32_t pu = last_go(&e.clash);
    CHECK("clash mode: a pull-up restarts the volley on a bar line", pu % SC_CLASH_BAR == 0 && e.clash.side == 1 && e.clash.round == 1);
    for (int b = 0; b < 400000 && e.clash.state != SC_CLASH_JUDGE; b++) sc_engine_render(&e, out, SC_BLOCK);
    CHECK("clash mode: judged after the pair (side A's volley, side B's)", e.clash.round == 1 && e.clash.side == 1 && last_go(&e.clash) % SC_CLASH_BAR == 0);
    CC10X(SC_CC_CLASH_VERDICT, 1); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("clash mode: side B's win: the next pair, side A first", e.clash.state == SC_CLASH_ARMED && e.clash.wins[1] == 1
          && e.clash.round == 2 && e.clash.side == 0);
    for (int k = 0; k < (int)SC_CLASH_CREW; k++) {
        for (int b = 0; b < 800000 && e.clash.state != SC_CLASH_JUDGE; b++) sc_engine_render(&e, out, SC_BLOCK);
        CC10X(SC_CC_CLASH_VERDICT, 0); sc_engine_render(&e, out, SC_BLOCK);
    }
    CHECK("clash mode: three pairs won by side A knock out the crew: done", e.clash.state == SC_CLASH_DONE
          && e.clash.wins[0] == SC_CLASH_CREW && e.clash.round == 7);
    // external clock: volleys follow USB's ticks, not samples
    CC10X(SC_CC_CLOCK_SRC, 32); sc_engine_render(&e, out, SC_BLOCK);
    #define RT(st, port) sc_midi_ingress(&r, (port), e.clock.tick, (st), 0, 0)
    RT(0xFA, SC_PORT_USB); sc_engine_render(&e, out, SC_BLOCK);
    CC10X(SC_CC_CLASH_START, 127);
    for (int b = 0; b < 20000; b++) sc_engine_render(&e, out, SC_BLOCK);   // ~14 s with no ticks
    CHECK("clash mode: an external source with no ticks holds the clash armed", e.clash.state == SC_CLASH_ARMED && e.csrc.src == SC_CLK_USB);
    for (int t = 0; t < 2 * 96 && e.clash.state == SC_CLASH_ARMED; t++) { RT(0xF8, SC_PORT_USB); RT(0xF8, SC_PORT_BLE); sc_engine_render(&e, out, SC_BLOCK); }
    const uint32_t x0 = last_go(&e.clash);
    CHECK("clash mode: USB ticks start the volley on a bar line, BLE's ignored", e.clash.state == SC_CLASH_PLAYING && x0 % SC_CLASH_BAR == 0 && e.csrc.ignored >= 96);
    for (uint32_t t = 0; t < 16u * SC_CLASH_BAR - 1u; t++) { RT(0xF8, SC_PORT_USB); sc_engine_render(&e, out, SC_BLOCK); }
    CHECK("clash mode: a tick short of 16 bars, still side A", e.clash.round == 0 && e.clash.side == 0);
    RT(0xF8, SC_PORT_USB); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("clash mode: the 1,536th tick hands the volley to side B", e.clash.round == 1 && e.clash.side == 1 && last_go(&e.clash) == x0 + 16u * SC_CLASH_BAR);
    RT(0xFC, SC_PORT_USB);
    for (int b = 0; b < 3000; b++) sc_engine_render(&e, out, SC_BLOCK);
    CHECK("clash mode: Stop holds the volley where it is", e.clash.round == 1 && e.clock.tick == x0 + 16u * SC_CLASH_BAR);
    sc_engine_panic(&e);
    CHECK("clash mode: a panic ends it, Clash mode and the source kept", e.clash.state == SC_CLASH_IDLE && e.clash.cfg.chain && e.csrc.src == SC_CLK_USB);
    #undef RT
}

static void test_crate(void)
{
    static sc_crate c, d;
    sc_crate_fill(&c, 0, 1);
    CHECK("patrec crate: no bank, empty: NONE", c.n == 0 && sc_crate_pull(&c) == SC_CRATE_NONE);
    c.n = 5; for (uint8_t i = 0; i < 5; i++) c.idx[i] = (uint8_t)(10 + i);
    c.last = SC_CRATE_NONE; sc_crate_seed(&c, 1234);
    d = c; const uint32_t deals = c.deals;
    uint32_t seen = 0; uint8_t first[5]; int ok = 1;
    for (int i = 0; i < 5; i++) { uint8_t x = sc_crate_pull(&c); first[i] = x; ok &= x >= 10 && x < 15 && !(seen >> (x - 10) & 1u); seen |= 1u << (x - 10); }
    CHECK("patrec crate: a deal pulls every riddim once, none repeated", ok && seen == 0x1Fu && sc_crate_left(&c) == 0 && c.deals == deals);
    int same = 1; for (int i = 0; i < 5; i++) same &= sc_crate_pull(&d) == first[i];
    CHECK("patrec crate: the same seed deals the same order (deterministic)", same);
    int back2back = 0, full = 1; uint8_t prev = first[4];
    for (int deal = 0; deal < 50; deal++) {
        seen = 0;
        for (int i = 0; i < 5; i++) { uint8_t x = sc_crate_pull(&c); if (i == 0 && x == prev) back2back++; seen |= 1u << (x - 10); prev = x; }
        full &= seen == 0x1Fu;
    }
    CHECK("patrec crate: exhausted, it reshuffles: 50 deals, each complete, never a repeat across the seam", full && !back2back && c.deals == deals + 50u);
    sc_crate_seed(&d, 99); int diff = 0; sc_crate e2 = d; sc_crate_seed(&e2, 1234);
    for (int i = 0; i < 5; i++) diff |= sc_crate_pull(&d) != sc_crate_pull(&e2);
    CHECK("patrec crate: another seed, another order", diff);
    c.n = 1; c.idx[0] = 7; c.last = 7; sc_crate_seed(&c, 5);
    CHECK("patrec crate: a crate of one plays it every time", sc_crate_pull(&c) == 7 && sc_crate_pull(&c) == 7);
    sc_bank ok2; sc_bank_load(&ok2, bank_raw, SC_RIDDIM_BYTES); sc_crate_fill(&c, &ok2, 3);
    unsigned loops = 0; sc_sample x;
    for (uint32_t i = 0; i < ok2.count; i++) loops += sc_bank_get(&ok2, i, &x) && (x.flags & SC_BANK_LOOP);
    CHECK("patrec crate: filled with the bank's loops only", c.n == loops && loops >= 1 && !c.skipped);
    // the engine: a pull before each volley's start, so the start plays and tracks it
    static sc_midi_router r; static sc_engine e; int16_t out[SC_BLOCK];
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &ok2); e.clash.cfg.chain = 1;
    CC10X(SC_CC_CLASH_START, 127); play_until(&e, SC_CLASH_PLAYING, out);
    CHECK("round lock: round 1's A volley plays deal slot 0", e.crate.idx[0] == e.riddim.idx && e.clash.cfg.riddim == e.crate.idx[0]
          && e.crate.last == e.crate.idx[0] && e.riddim.missing == 0 && !e.clash.repeats);
    for (int b = 0; b < 100000 && e.clash.round == 0; b++) sc_engine_render(&e, out, SC_BLOCK);
    CHECK("round lock: side B answers on slot 0, no repeat penalty", e.clash.side == 1 && e.clash.state == SC_CLASH_PLAYING
          && e.clash.cfg.riddim == e.crate.idx[0] && !e.clash.repeats && !e.clash.pen[1]);
    play_until(&e, SC_CLASH_JUDGE, out); CC10X(SC_CC_CLASH_VERDICT, 2); play_until(&e, SC_CLASH_PLAYING, out);
    CHECK("round lock: round 2 plays slot 1 (wrapping)", e.clash.round == 2 && e.clash.side == 0 && e.clash.cfg.riddim == e.crate.idx[1u % e.crate.n]
          && e.clash.repeats == (e.crate.n == 1u));
    { static sc_engine z; sc_bank none; sc_bank_load(&none, 0, 0);
      sc_engine_init(&z, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&z, &none); z.clash.cfg.chain = 1;
      sc_crate zc = z.crate; CHECK("round lock: an empty crate slots NONE", sc_crate_slot(&zc, 3) == SC_CRATE_NONE); }
    // live DAW MIDI in: the round-locked deal and the A-to-B NEXT are held (counted), the riddim playing stays
    sc_engine_live(&e, 1); const uint8_t keep = e.riddim.idx; const uint32_t lh = e.handoff.held[SC_HO_LIVE];
    play_until(&e, SC_CLASH_JUDGE, out); CC10X(SC_CC_CLASH_VERDICT, 2); play_until(&e, SC_CLASH_PLAYING, out);
    for (int b = 0; b < 100000 && e.clash.side == 0; b++) sc_engine_render(&e, out, SC_BLOCK);
    CHECK("live: the crate deal held, the riddim stays, the side handoff held as LIVE", e.live_held >= 1u && e.riddim.idx == keep
          && e.handoff.held[SC_HO_LIVE] > lh && e.handoff.why == SC_HO_LIVE);
    sc_engine_live(&e, 0);
}

static void bt_feed(sc_btin *b, uint32_t n) { bt_fill(b, 8000, 8000, n); }
static void tune_run(sc_engine *e, int16_t *out, uint32_t blocks, int feed)
{
    for (uint32_t i = 0; i < blocks; i++) { if (feed) bt_feed(e->bt, SC_BLOCK); sc_engine_render(e, out, SC_BLOCK); }
}
static void test_next_owed(void)   // hw 2026-12-23: a pull-up's duck on a volley boundary held its NEXT: the old tune played on
{
    static sc_midi_router r; static sc_engine e; static sc_btin b; static int16_t ring[2 * 4096]; int16_t out[SC_BLOCK];
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); e.clash.cfg.chain = 1;
    sc_btin_init(&b, ring, 4096); sc_engine_attach_btin(&e, &b);
    bt_feed(&b, 2048); tune_run(&e, out, 1000, 1);
    CC10X(SC_CC_CLASH_START, 127);
    for (int i = 0; i < 20000 && e.clash.state != SC_CLASH_PLAYING; i++) tune_run(&e, out, 1, 1);
    CHECK("next owed: BT plays, the first volley on", e.tune == SC_TUNE_BT && e.clash.state == SC_CLASH_PLAYING && e.clash.round == 0);
    const uint32_t req = e.handoff.req, fade = e.handoff.held[SC_HO_FADE];
    // one song a round: side A to B asks nothing
    for (int i = 0; i < 100000 && e.clash.round == 0; i++) tune_run(&e, out, 1, 1);
    tune_run(&e, out, 50, 1);
    CHECK("next owed: A to B (the same round): no NEXT", e.clash.round == 1 && e.clash.side == 1 && e.handoff.req == req && !e.next_owed);
    // the round's end (side B's volley over, into its judge), a pull-up's duck starting on its block (its ramp still
    // moving: the gate's FADE): held and owed, then asked once the ramp is done (still in the judge)
#define B_END() for (int i = 0; i < 100000 && e.clash.state == SC_CLASH_PLAYING; i++) { \
        if (e.clash.side == 1u && e.clock.tick + 1u - e.clash.t0 >= e.clash.cfg.round_ticks) e.scrub.duck ^= 1u; \
        tune_run(&e, out, 1, 1); } \
    e.scrub.duck = 1;   /* (its last tick toggled: the ramp still moving on the boundary's block; then held) */
    B_END()
    CHECK("next owed: the round's end in a duck's ramp: its NEXT held (FADE) and owed", e.clash.state == SC_CLASH_JUDGE
          && e.handoff.req == req && e.handoff.held[SC_HO_FADE] == fade + 1u && e.next_owed && !e.next_late);
    for (int i = 0; i < 2000 && e.next_owed; i++) tune_run(&e, out, 1, 1);
    CHECK("next owed: the ramp done: NEXT asked once, late, inside its 2 bars", e.handoff.req == req + 1u && e.handoff.why == SC_HO_OK
          && e.next_late == 1u && !e.next_lost && e.clash.state == SC_CLASH_JUDGE);
    e.scrub.duck = 0; CC10X(SC_CC_CLASH_VERDICT, 2); tune_run(&e, out, 500, 1);
    CHECK("next owed: nothing more into the next round", e.handoff.req == req + 1u && !e.next_owed && e.clash.round == 2);
    // the next round: A to B nothing; its end owed, then the source gone from BT: dropped (counted), never a late skip
    for (int i = 0; i < 100000 && e.clash.round == 2; i++) tune_run(&e, out, 1, 1);
    CHECK("next owed: A to B again: nothing", e.clash.round == 3 && e.handoff.req == req + 1u);
    B_END()
    CHECK("next owed: the next round's end in a duck's ramp: owed", e.next_owed);
    sc_engine_usb_in(&e, 1); tune_run(&e, out, 1, 1);           // USB audio in before the fade ends: no longer BT's
    e.scrub.duck = 0; tune_run(&e, out, 200, 1);
    CHECK("next owed: the source gone from BT while owed: dropped (lost), no NEXT", e.next_lost == 1u && e.next_late == 1u && e.handoff.req == req + 1u);
    sc_engine_usb_in(&e, 0);
#undef B_END
}
static void test_live_bt(void)   // hw 2026-12-21: a paused phone's silent frames must not keep live MIDI notes cut
{
    static sc_evq q; static sc_engine e; static int16_t ring[2 * 4096]; static sc_btin b; int16_t out[SC_BLOCK];
    sc_evq_init(&q); sc_engine_init(&e, 44100, 12000, &q, 0, dub_buf, 1024); sc_btin_init(&b, ring, 4096); sc_engine_attach_btin(&e, &b);
    bt_feed(&b, 2048); tune_run(&e, out, 1000, 1); sc_engine_live(&e, 1);
    sc_event n = { e.clock.tick, SC_EV_NOTE_ON, 0, SC_PORT_USB, 60, 100, SC_TRACK_SYNTH }; sc_evq_push(&q, &n); tune_run(&e, out, 1, 1);
    CHECK("live bt: the stream audible: live notes cut", sc_engine_source(&e) == SC_SRC_BT && e.live_muted == 1 && e.live_cut);
    for (uint32_t i = 0; i < 3u * 44100u / SC_BLOCK; i++) { bt_fill(&b, 0, 0, SC_BLOCK); sc_engine_render(&e, out, SC_BLOCK); }   // 3 s: the ring's tone drains first
    n.tick = e.clock.tick; sc_evq_push(&q, &n); bt_fill(&b, 0, 0, SC_BLOCK); sc_engine_render(&e, out, SC_BLOCK);
    uint32_t act = 0; for (uint32_t k = 0; k < SC_VOICES; k++) act += e.synth.v[k].active | e.synth.v[k].pending;
    CHECK("live bt: paused (silent clean frames) 2 s: still BT, live notes play", sc_engine_source(&e) == SC_SRC_BT && !e.live_cut
          && e.live_muted == 1 && act == 1);
}

static void test_tune(void)   // Clash mode: the Bluetooth stream as the volley's tune, the synth groove's fallback
{
    static sc_midi_router r; static sc_engine e; static int16_t ring[2 * 4096]; static sc_btin b; int16_t out[SC_BLOCK];
    sc_bank none; sc_bank_load(&none, 0, 0);
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &none); e.clash.cfg.chain = 1;
    sc_btin_init(&b, ring, 4096); sc_engine_attach_btin(&e, &b);
    bt_feed(&b, 2048); tune_run(&e, out, 1000, 1);   // ~0.7 s clean
    CC10X(SC_CC_CLASH_START, 127); tune_run(&e, out, 1, 1);
    CHECK("tune: GO with the stream running clean: it is the tune", e.tune == SC_TUNE_BT);
    while (e.clash.state != SC_CLASH_PLAYING) tune_run(&e, out, 1, 1);
    tune_run(&e, out, 100, 1);
    CHECK("tune: the volley starts with no groove (the stream plays it)", !e.groove.playing && !e.groove.starts && !b.starved);
    tune_run(&e, out, 64, 0);         // the ring drains (~46 ms) ...
    for (int i = 0; i < 2000 && e.tune == SC_TUNE_BT; i++) tune_run(&e, out, 1, 0);
    CHECK("tune: the fallback waits out the grace (250 ms starved)", e.bt_dry >= SC_TUNE_GRACE(44100u) && e.bt_dry < SC_TUNE_GRACE(44100u) + SC_BLOCK);
    const uint32_t at = e.tune_at;
    CHECK("tune: starved past the grace: the synth falls back, on the next beat", e.tune == SC_TUNE_SYNTH && e.tune_falls == 1
          && e.tune_pending == 1 && at % SC_PPQN == 0);
    tune_run(&e, out, 1400, 0);       // a beat at 120 BPM
    CHECK("tune: the groove comes in on the beat, the stream held silent", e.groove.playing && e.groove.t0 == at && b.duck.target == 0 && !e.tune_pending);
    int max = 0; for (int i = 0; i < 2000; i++) { tune_run(&e, out, 1, 0); for (unsigned j = 0; j < SC_BLOCK; j++) { int a = out[j] < 0 ? -out[j] : out[j]; if (a > max) max = a; } }
    CHECK("tune: the fallback is audible and clean", max > 4000 && !e.dry_clips && !e.bus.clips);
    bt_feed(&b, 2048); tune_run(&e, out, 700, 1);   // back: ~0.5 s clean
    CHECK("tune: the stream back clean: a hand-back pending on the next bar", e.tune == SC_TUNE_SYNTH && e.tune_pending == 2 && e.tune_at % SC_CLASH_BAR == 0);
    tune_run(&e, out, 30, 0); tune_run(&e, out, 2756 / 8 + 30, 0);
    CHECK("tune: it drops again before the bar: the synth carries on", e.tune == SC_TUNE_SYNTH && !e.tune_pending && e.groove.playing);
    bt_feed(&b, 2048);
    for (int i = 0; i < 6000 && e.tune != SC_TUNE_BT; i++) tune_run(&e, out, 1, 1);
    CHECK("tune: on the bar line the stream takes the tune back, the groove fades", e.tune == SC_TUNE_BT && e.tune_backs == 1 && !e.groove.playing
          && e.clock.tick % SC_CLASH_BAR < 2u);
    tune_run(&e, out, 200, 1);
    CHECK("tune: the stream fades back in (unducked)", b.duck.target == SC_Q15_ONE && !b.starved);
    const uint32_t r0 = e.clash.round;
    for (int i = 0; i < 100000 && e.clash.round == r0; i++) tune_run(&e, out, 1, 1);
    CHECK("tune: the next volley keeps the stream as its tune", e.tune == SC_TUNE_BT && !e.groove.playing && e.tune_falls == 1);
    for (int i = 0; i < 400000 && e.clash.state != SC_CLASH_JUDGE; i++) tune_run(&e, out, 1, 1);
    tune_run(&e, out, 2, 0);
    CHECK("tune: the clash over: back to BANK, the stream released", e.tune == SC_TUNE_BANK && b.duck.target != 0);
    // with the stream absent from GO: v0.2's riddim / groove, no fallback counted
    CC10X(SC_CC_CLASH_VERDICT, 2); tune_run(&e, out, 1, 0);
    tune_run(&e, out, 3000, 0); CC10X(SC_CC_CLASH_START, 127); tune_run(&e, out, 1, 0);
    while (e.clash.state != SC_CLASH_PLAYING) tune_run(&e, out, 1, 0);
    tune_run(&e, out, 1, 0);
    CHECK("tune: no stream at GO: BANK, the groove plays (empty bank)", e.tune == SC_TUNE_BANK && e.groove.playing && e.tune_falls == 1);
}

// ---- Clash mode v2 slice 1: turn-handoff crate pulls (AVRCP NEXT gated to volley boundaries / re-pulls) ----
static void ho_cmd(sc_midi_router *r, const sc_engine *e, uint8_t cmd)
{
    sc_event ev = { e->clock.tick, SC_EV_CLASH, 0, 0, cmd, 0, SC_TRACK_GLOBAL }; sc_evq_push(&r->in, &ev);
}
// The band kills sit in the mixer before the FX chain: killed, the dry block (what the sends hear) goes quiet while
// the Space Echo's tail rings on; the bus HPF is the preamp's other half, still a bus insert
static void test_kill_pre_fx(void)
{
    static sc_midi_router r; static sc_engine e; int16_t out[SC_BLOCK]; sc_bank none; sc_bank_load(&none, 0, 0);
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &none);
    sc_event n = { 0, SC_EV_NOTE_ON, 0, SC_PORT_LOCAL, 48, 110, SC_TRACK_SYNTH }; sc_evq_push(&r.in, &n);
    CC10X(SC_CC_ECHO_SEND, 127); tune_run(&e, out, 300, 0);
    int32_t pk = 0, ret = 0; for (uint32_t i = 0; i < SC_BLOCK; i++) { pk |= e.dry[i]; ret |= e.fx_ret[i]; }
    CHECK("kill pre-FX: the note in the dry block, the echo returning", pk && ret);
    for (uint8_t c = SC_CC_ISO_SUB; c <= SC_CC_ISO_TOPS; c++) CC10X(c, 127);
    tune_run(&e, out, 40, 0);                // past the 10 ms ramps
    int32_t big = 0; ret = 0;
    for (uint32_t i = 0; i < SC_BLOCK; i++) { const int32_t a = e.dry[i] < 0 ? -e.dry[i] : e.dry[i]; if (a > big) big = a; ret |= e.fx_ret[i]; }
    CHECK("kill pre-FX: every band killed: the dry block (the sends' input) silent, the echo's tail rings on",
          e.pre.kill == 15u && big <= 2 && ret);
    { CC10X(SC_CC_DSIREN, 127); int32_t sp = 0;   // the dub siren comes in after the band kills: never cut by them
      for (int b = 0; b < 60; b++) { sc_engine_render(&e, out, SC_BLOCK); for (uint32_t i = 0; i < SC_BLOCK; i++) { int32_t a = e.dry[i] < 0 ? -e.dry[i] : e.dry[i]; if (a > sp) sp = a; } }
      CHECK("kill pre-FX: every band killed, the dub siren still sounds (in the dry block: the sends carry it)", e.pre.kill == 15u && sp > 2000);
      CC10X(SC_CC_DSIREN, 0); for (int b = 0; b < 4000 && !sc_siren_quiet(&e.dsiren); b++) sc_engine_render(&e, out, SC_BLOCK); }
    for (uint8_t c = SC_CC_ISO_SUB; c <= SC_CC_ISO_TOPS; c++) CC10X(c, 0);
    tune_run(&e, out, 200, 0);
    CHECK("kill pre-FX: opened, the isolator settles out (bypassed again)", !e.pre.kill && !e.pre.iso_on);
    CHECK("kill pre-FX: the bus insert is the sweep's and the phaser's (no HPF, no isolator)", e.bus.insert != 0 && !e.pre.hpf.on);
    // the sends: the Space Echo's HPF (CC 25) and the spring's (CC 91) apart, each in front of its own send
    CC10X(SC_CC_HPF, 127); CC10X(SC_CC_SPRING_HPF, 60); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("send HPFs: CC 25 the echo's, CC 91 the spring's, apart", e.pre.hpf.step == 10 && e.spring_hpf.step == 5
          && e.pre.hpf.on && e.spring_hpf.on && sc_cc_fx(SC_CC_SPRING_HPF));
    { static int16_t in[SC_BLOCK], a[SC_BLOCK]; static sc_hpf h; int32_t ph = 0; uint64_t ein = 0, eout = 0;
      sc_hpf_init(&h); sc_hpf_set(&h, 8);    // 3 kHz on a 100 Hz tone: down 18 dB/oct for 5 octaves
      for (uint32_t b = 0; b < 400; b++) {
          for (uint32_t i = 0; i < SC_BLOCK; i++) { in[i] = (int16_t)(sinf((float)ph * 6.2831853f / 441.0f) * 16000.0f); ph = (ph + 1) % 441; }
          sc_hpf_run(&h, in, a, SC_BLOCK);
          if (b >= 100) for (uint32_t i = 0; i < SC_BLOCK; i++) { ein += (uint64_t)((int32_t)in[i] * in[i]); eout += (uint64_t)((int32_t)a[i] * a[i]); }
      }
      CHECK("send HPF: 3 kHz takes a 100 Hz tone down past 40 dB", eout * 10000u < ein);
      sc_hpf_set(&h, 0); for (uint32_t b = 0; b < 40; b++) sc_hpf_run(&h, in, a, SC_BLOCK);
      CHECK("send HPF: Flat fades out and rests", !h.on); }
    CC10X(SC_CC_HPF, 0); CC10X(SC_CC_SPRING_HPF, 0); tune_run(&e, out, 40, 0);
    CHECK("send HPFs: Flat, both rest (the sends the dry block itself)", !e.pre.hpf.on && !e.spring_hpf.on);
}
static void test_stage_c(void)   // the phaser, the dub siren, the REWIND + fader slam combo, USB silence parity
{
    static sc_phaser p; static int32_t a[SC_BLOCK], b0[SC_BLOCK];
    sc_phaser_init(&p, 44100); int same = 1;
    for (uint32_t i = 0; i < SC_BLOCK; i++) a[i] = b0[i] = (int32_t)(i * 997u % 20000u) - 10000;
    sc_phaser_process(&p, a, SC_BLOCK); for (uint32_t i = 0; i < SC_BLOCK; i++) same &= a[i] == b0[i];
    CHECK("phaser: depth 0 bypassed, bit-exact", same && !p.blocks);
    sc_phaser_set_depth(&p, 127); sc_phaser_set_rate(&p, 64);
    int32_t ph = 0, mx = 0, step_before = 0, step_tog = 0, prev = 0; uint32_t diff = 0;
    for (uint32_t blk = 0; blk < 400; blk++) {
        if (blk == 200) sc_phaser_set_stages(&p, 127);
        for (uint32_t i = 0; i < SC_BLOCK; i++) { const int32_t w = ph & 0xFFFF; a[i] = (w < 32768 ? w : 65535 - w) - 16384; ph += 1486; }   // ~1 kHz triangle, -6 dBFS
        for (uint32_t i = 0; i < SC_BLOCK; i++) b0[i] = a[i];
        sc_phaser_process(&p, a, SC_BLOCK);
        for (uint32_t i = 0; i < SC_BLOCK; i++) {
            const int32_t s = a[i] > prev ? a[i] - prev : prev - a[i]; prev = a[i];
            if (blk > 20 && blk < 200 && s > step_before) step_before = s;
            if (blk >= 200 && blk < 220 && s > step_tog) step_tog = s;
            if ((a[i] < 0 ? -a[i] : a[i]) > mx) mx = a[i] < 0 ? -a[i] : a[i];
            diff += a[i] != b0[i];
        }
    }
    CHECK("phaser: on, it changes the bus, bounded (no overflow)", diff > 1000u && mx <= 32767 && p.blocks == 400);
    CHECK("phaser: 4 -> 6 stages crossfades (no step past the sweep's own)", step_tog <= step_before + step_before / 4 && sc_ramp_done(&p.tap));
    sc_phaser_set_depth(&p, 0); for (uint32_t blk = 0; blk < 40; blk++) sc_phaser_process(&p, a, SC_BLOCK);
    for (uint32_t i = 0; i < SC_BLOCK; i++) b0[i] = a[i];
    sc_phaser_process(&p, a, SC_BLOCK); same = 1; for (uint32_t i = 0; i < SC_BLOCK; i++) same &= a[i] == b0[i];
    CHECK("phaser: depth back to 0: bypassed again, states cleared", same && !p.on);
    static sc_midi_router r; sc_event ev;
    sc_midi_init(&r, 0x07, 0, 0xFFFF); sc_midi_set_track_chan(&r, SC_TRACK_FX, 3); sc_evq_pop(&r.in, &ev);
    CHECK("stage c: siren / phaser CCs gated to the FX channel", sc_midi_tracks_of(&r, 3, SC_EV_CC, SC_CC_DSIREN) == 1u << SC_TRACK_FX
          && !sc_midi_tracks_of(&r, 9, SC_EV_CC, SC_CC_DSIREN) && sc_midi_tracks_of(&r, 3, SC_EV_CC, SC_CC_PHASER_DEPTH) == 1u << SC_TRACK_FX
          && !sc_midi_tracks_of(&r, 9, SC_EV_CC, SC_CC_PHASER_RATE) && sc_cc_fx(SC_CC_DSIREN_LEVEL) && !sc_cc_fx(SC_CC_RIDDIM_PRE));
    // the engine: the siren into the sends, the combo (BT the source, as test_handoff)
    static sc_engine e; static int16_t ring[2 * 4096]; static sc_btin bt; int16_t out[SC_BLOCK];
    sc_bank none; sc_bank_load(&none, 0, 0);
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &none); e.clash.cfg.chain = 1;
    sc_btin_init(&bt, ring, 4096); sc_engine_attach_btin(&e, &bt); bt_feed(&bt, 2048); tune_run(&e, out, 1000, 1);
    CC10X(SC_CC_ECHO_SEND, 127); CC10X(SC_CC_DSIREN, 127); tune_run(&e, out, 200, 1);
    int ret = 0; for (uint32_t i = 0; i < SC_BLOCK; i++) ret |= e.fx_ret[i] != 0;
    CHECK("dub siren: CC 18 fires it, the Space Echo's send carries it", !sc_siren_quiet(&e.dsiren) && e.dsiren.hits == 1 && ret);
    CC10X(SC_CC_DSIREN, 0); tune_run(&e, out, 200, 1);
    CHECK("dub siren: CC 18 released: quiet", sc_siren_quiet(&e.dsiren));
    CC10X(SC_CC_SFX, SC_SFX_BUSY); tune_run(&e, out, 20, 1);
    CHECK("sfx: CC 42 fires BUSY on the FX channel", !sc_sfx_quiet(&e.sfx) && e.sfx.hits == 1 && sc_cc_fx(SC_CC_SFX));
    CC10X(SC_CC_SFX, 0); tune_run(&e, out, 20, 1);
    CHECK("sfx: CC 42 at 0 stops it", sc_sfx_quiet(&e.sfx));
    const uint32_t rq = e.handoff.req;
    CC10X(SC_CC_REWIND, 127); CC10X(SC_CC_REWIND, 0); tune_run(&e, out, 2, 1);   // CC 92 (FX CCs follow the shots)
    CC10X(SC_CC_RIDDIM_PRE, 0); CC10X(SC_CC_RIDDIM_PRE, 127); tune_run(&e, out, 2, 1);
    CHECK("combo: CC 92 REWIND then a fader slam between volleys: one NEXT now", e.scrub.rewinds == 1 && e.combos == 1 && !e.combo_pending
          && e.handoff.req == rq + 1u);
    ho_cmd(&r, &e, SC_CLASH_REWIND); tune_run(&e, out, 2, 1); sc_engine_live(&e, 1);
    const uint32_t hl = e.handoff.held[SC_HO_LIVE];
    CC10X(SC_CC_RIDDIM_PRE, 0); CC10X(SC_CC_RIDDIM_PRE, 127); tune_run(&e, out, 2, 1); sc_engine_live(&e, 0);
    CHECK("combo: under live MIDI the NEXT is held (LIVE, counted)", e.combos == 2 && e.handoff.req == rq + 1u && e.handoff.held[SC_HO_LIVE] == hl + 1u);
    CC10X(SC_CC_RIDDIM_PRE, 0); tune_run(&e, out, 2, 1); CC10X(SC_CC_RIDDIM_PRE, 127); tune_run(&e, out, 2, 1);
    CHECK("combo: a slam with no REWIND before it: nothing", e.combos == 2 && e.handoff.req == rq + 1u);
    ho_cmd(&r, &e, SC_CLASH_REWIND); tune_run(&e, out, 2, 1); while (e.clock.tick - e.combo_rw_at <= SC_COMBO_TICKS) tune_run(&e, out, 1, 1);   // > a bar later
    CC10X(SC_CC_RIDDIM_PRE, 0); CC10X(SC_CC_RIDDIM_PRE, 127); tune_run(&e, out, 2, 1);
    CHECK("combo: a slam past the bar after the REWIND: nothing", e.combos == 2 && e.handoff.req == rq + 1u);
    CC10X(SC_CC_CLASH_START, 127); while (e.clash.state != SC_CLASH_PLAYING) tune_run(&e, out, 1, 1);
    tune_run(&e, out, 50, 1); const uint32_t r2 = e.handoff.req; e.combo_pending = 1; tune_run(&e, out, 50, 1);
    CHECK("combo: mid-volley it waits (never mid-volley)", e.combo_pending && e.handoff.req == r2);
    for (int i = 0; i < 400000 && e.clash.side == 0; i++) tune_run(&e, out, 1, 1);
    CHECK("combo: ...the A-to-B boundary's NEXT serves it (one NEXT)", !e.combo_pending && e.handoff.req == r2 + 1u);
    // reload cancels it: a REWIND in the reload is held (no arm); one armed just before, then slammed: held (RELOAD), dropped
    CC10X(SC_CC_CLASH_RELOAD, 127); for (int i = 0; i < 64 && e.clash.state != SC_CLASH_RELOAD; i++) tune_run(&e, out, 1, 1);
    const uint32_t r3 = e.handoff.req, c3 = e.combos, hr = e.handoff.held[SC_HO_RELOAD], sr = e.scrub.held[SC_HO_RELOAD], rw0 = e.combo_rw_at;
    CC10X(SC_CC_REWIND, 127); CC10X(SC_CC_REWIND, 0); tune_run(&e, out, 2, 1);
    CHECK("combo: CC 92 REWIND in a reload: held (RELOAD), not armed", e.clash.state == SC_CLASH_RELOAD && e.combo_rw_at == rw0
          && e.scrub.held[SC_HO_RELOAD] == sr + 1u);
    e.combo_armed = 1; e.combo_rw_at = e.clock.tick;   // as if accepted just before the reload
    CC10X(SC_CC_RIDDIM_PRE, 0); CC10X(SC_CC_RIDDIM_PRE, 127); tune_run(&e, out, 2, 1);
    CHECK("combo: slam in a reload: the NEXT held (RELOAD, counted), the combo dropped", e.clash.state == SC_CLASH_RELOAD
          && e.combos == c3 + 1u && !e.combo_pending && !e.combo_armed && e.handoff.req == r3 && e.handoff.held[SC_HO_RELOAD] == hr + 1u);
    tune_run(&e, out, 4, 1);
    CHECK("combo: ...no late NEXT while the reload runs", e.handoff.req == r3 && !e.combo_pending);
    // USB audio: a silent stream (2 s) no longer cuts live MIDI notes, as BT's pause
    static sc_evq q; static sc_engine u; static int32_t z[2 * SC_BLOCK]; int16_t mono[SC_BLOCK]; sc_evq_init(&q);
    sc_engine_init(&u, 44100, 12000, &q, 0, dub_buf, 1024); sc_engine_usb_in(&u, 1); sc_engine_live(&u, 1);
    sc_event n = { 0, SC_EV_NOTE_ON, 0, SC_PORT_USB, 60, 100, SC_TRACK_SYNTH }; sc_evq_push(&q, &n); sc_engine_render(&u, out, SC_BLOCK);
    uint32_t act0 = 0; for (uint32_t k = 0; k < SC_VOICES; k++) act0 += u.synth.v[k].active | u.synth.v[k].pending;
    CHECK("usb hush: route off, USB streaming: live notes play (no ducking)", u.live_muted == 0 && act0 == 1);
    sc_event off = n; off.type = SC_EV_NOTE_OFF; off.tick = u.clock.tick; sc_evq_push(&q, &off); sc_engine_render(&u, out, SC_BLOCK);
    sc_usbroute_want(&u.usbr, 1); for (int i = 0; i < 64 && !u.usbr.route; i++) { sc_usbroute_block(&u.usbr, SC_BLOCK); sc_engine_render(&u, out, SC_BLOCK); }
    n.tick = u.clock.tick; sc_evq_push(&q, &n); sc_engine_render(&u, out, SC_BLOCK);
    CHECK("usb hush: route on, a fresh USB stream cuts live notes", u.usbr.route && u.live_muted == 1);
    for (uint32_t i = 0; i < 3u * 44100u / SC_BLOCK; i++) { sc_usbroute_fold(&u.usbr, z, mono, SC_BLOCK); sc_engine_usb_block(&u, mono); sc_engine_render(&u, out, SC_BLOCK); }
    n.tick = u.clock.tick; sc_evq_push(&q, &n); sc_engine_render(&u, out, SC_BLOCK);
    uint32_t act = 0; for (uint32_t k = 0; k < SC_VOICES; k++) act += u.synth.v[k].active | u.synth.v[k].pending;
    CHECK("usb hush: 2 s of USB silence: live notes play", u.live_muted == 1 && !u.live_cut && act >= 1 && u.usbr.hush >= 2u * 44100u);
}
static void test_handoff(void)
{
    CHECK("handoff: source priority USB > BT > synth", sc_src_pick(1, 1) == SC_SRC_USB && sc_src_pick(1, 0) == SC_SRC_USB
          && sc_src_pick(0, 1) == SC_SRC_BT && sc_src_pick(0, 0) == SC_SRC_SYNTH);
    CHECK("handoff: the gate: reload over fade over mid-volley over source", sc_handoff_gate(1, 1, 1, SC_SRC_BT) == SC_HO_RELOAD
          && sc_handoff_gate(0, 1, 1, SC_SRC_BT) == SC_HO_FADE && sc_handoff_gate(0, 0, 0, SC_SRC_BT) == SC_HO_MIDVOLLEY
          && sc_handoff_gate(0, 0, 1, SC_SRC_USB) == SC_HO_NOT_BT && sc_handoff_gate(0, 0, 1, SC_SRC_SYNTH) == SC_HO_NOT_BT
          && sc_handoff_gate(0, 0, 1, SC_SRC_BT) == SC_HO_OK);
    static sc_midi_router r; static sc_engine e; static int16_t ring[2 * 4096]; static sc_btin b; int16_t out[SC_BLOCK];
    sc_bank none; sc_bank_load(&none, 0, 0);
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &none); e.clash.cfg.chain = 1;
    sc_btin_init(&b, ring, 4096); sc_engine_attach_btin(&e, &b);
    static sc_bpm hb; sc_engine_attach_bpm(&e, &hb);   // (no CPU2: held, so only a skip restarts it)
    CHECK("handoff: nothing asked at boot, no USB in", e.handoff.req == 0 && !e.usb_live && sc_engine_source(&e) == SC_SRC_SYNTH);
    bt_feed(&b, 2048); tune_run(&e, out, 1000, 1);
    CHECK("handoff: the stream clean, idle: the source is BT", sc_engine_source(&e) == SC_SRC_BT);
    CC10X(SC_CC_CLASH_START, 127);
    while (e.clash.state != SC_CLASH_PLAYING) tune_run(&e, out, 1, 1);
    tune_run(&e, out, 50, 1);
    CHECK("handoff: the first volley is no handoff (the stream already plays it)", e.tune == SC_TUNE_BT && e.handoff.req == 0);
    uint32_t rej = e.clash.rejected, tf = e.tune_falls, tb = e.tune_backs; const uint32_t t_at = e.tune_at;
    ho_cmd(&r, &e, SC_CLASH_REPULL); tune_run(&e, out, 1, 1);
    CHECK("handoff: a re-pull mid-volley is refused (counted), no NEXT", hb.restarts == 0 && e.handoff.req == 0 && e.handoff.held[SC_HO_MIDVOLLEY] == 1
          && e.clash.rejected == rej + 1u);
    CHECK("handoff: ... and the v1 fallback timing untouched", e.tune == SC_TUNE_BT && e.tune_falls == tf && e.tune_backs == tb && e.tune_at == t_at);
    // reload suppression: a pull-up mid-volley, a re-pull inside it, and the restart: no NEXT
    CC10X(SC_CC_CLASH_RELOAD, 127); tune_run(&e, out, 1, 1);
    CHECK("handoff: in the reload", e.clash.state == SC_CLASH_RELOAD);
    ho_cmd(&r, &e, SC_CLASH_REPULL); tune_run(&e, out, 1, 1);
    CHECK("handoff: a re-pull in a reload is held back as RELOAD", e.handoff.req == 0 && e.handoff.held[SC_HO_RELOAD] == 1);
    while (e.clash.state == SC_CLASH_RELOAD) tune_run(&e, out, 1, 1);
    tune_run(&e, out, 20, 1);
    CHECK("handoff: the pull-up's restart asks nothing", e.clash.state == SC_CLASH_PLAYING && e.handoff.req == 0 && e.clash.round == 0);
    // one song a round: side A to B asks nothing; the round's end (B to the next pair's A) exactly one NEXT, on the
    // block the next volley starts
    for (int i = 0; i < 100000 && e.clash.round == 0; i++) tune_run(&e, out, 1, 1);
    CHECK("handoff: A to B, the same round: no NEXT", e.clash.round == 1 && e.handoff.req == 0);
    int seen_mid = 0;
    for (int i = 0; i < 300000 && e.clash.state != SC_CLASH_JUDGE; i++) { tune_run(&e, out, 1, 1); seen_mid |= e.clash.state != SC_CLASH_JUDGE && e.handoff.req; }
    CHECK("handoff: the round's end asks NEXT once, as side B's volley ends, not before", !seen_mid && e.handoff.req == 1
          && e.handoff.why == SC_HO_OK && e.clash.round == 1 && e.handoff.repulls == 0);
    CC10X(SC_CC_CLASH_VERDICT, 2);
    for (int i = 0; i < 100000 && e.clash.state != SC_CLASH_PLAYING; i++) tune_run(&e, out, 1, 1);
    tune_run(&e, out, 500, 1);
    CHECK("handoff: ... and nothing more inside the volley", e.handoff.req == 1);
    // synth fallback: the stream starves; the next boundary is no handoff
    for (int i = 0; i < 4000 && e.tune != SC_TUNE_SYNTH; i++) tune_run(&e, out, 1, 0);
    CHECK("handoff: the stream starved: the synth is the source", e.tune == SC_TUNE_SYNTH && sc_engine_source(&e) == SC_SRC_SYNTH);
    uint32_t held = e.handoff.held[SC_HO_NOT_BT] + e.handoff.held[SC_HO_FADE];
    // (a pair is judged after side B's volley: a tie, and the next pair's start is the next handoff)
    for (int i = 0; i < 300000 && e.clash.round < 4; i++) {
        if (e.clash.state == SC_CLASH_JUDGE) CC10X(SC_CC_CLASH_VERDICT, 2);
        tune_run(&e, out, 1, 0);
    }
    CHECK("handoff: the round's end on the synth fallback asks no NEXT (held back)", e.clash.round == 4 && e.handoff.req == 1
          && e.handoff.held[SC_HO_NOT_BT] + e.handoff.held[SC_HO_FADE] == held + 1u);
    // the stream back, but USB audio in present: USB has priority, no NEXT to the phone
    bt_feed(&b, 2048);
    for (int i = 0; i < 20000 && e.tune != SC_TUNE_BT; i++) tune_run(&e, out, 1, 1);
    sc_engine_usb_in(&e, 1);
    CHECK("handoff: USB in over the stream", e.tune == SC_TUNE_BT && sc_engine_source(&e) == SC_SRC_USB);
    for (int i = 0; i < 300000 && e.clash.round < 6; i++) {
        if (e.clash.state == SC_CLASH_JUDGE) CC10X(SC_CC_CLASH_VERDICT, 2);
        tune_run(&e, out, 1, 1);
    }
    CHECK("handoff: a round's end with USB the source asks no NEXT", e.clash.round == 6 && e.handoff.req == 1 && e.handoff.why == SC_HO_NOT_BT);
    sc_engine_usb_in(&e, 0);
    // between volleys (JUDGE): an explicit re-pull with the stream clean is a NEXT
    for (int i = 0; i < 400000 && e.clash.state != SC_CLASH_JUDGE; i++) tune_run(&e, out, 1, 1);
    tune_run(&e, out, 600, 1);
    ho_cmd(&r, &e, SC_CLASH_REPULL); tune_run(&e, out, 1, 1);
    CHECK("handoff: a re-pull between volleys asks NEXT (after the round's own)", hb.restarts == 3u && e.clash.state == SC_CLASH_JUDGE && e.handoff.req == 3 && e.handoff.repulls == 1);
    sc_engine_usb_in(&e, 1); ho_cmd(&r, &e, SC_CLASH_REPULL); tune_run(&e, out, 1, 1);
    CHECK("handoff: ... but not with USB the source", hb.restarts == 3u && e.handoff.req == 3 && e.handoff.why == SC_HO_NOT_BT);
    // v2 slice 2: the bindings. CC 119 (a press) and the clash page's ARP are SC_CLASH_REPULL, through the same gate
    sc_engine_usb_in(&e, 0);
    CC10X(SC_CC_CLASH_REPULL, 0); tune_run(&e, out, 1, 1);
    CHECK("repull: CC 119 released asks nothing", e.handoff.req == 3 && e.handoff.repulls == 1);
    CC10X(SC_CC_CLASH_REPULL, 127); tune_run(&e, out, 1, 1);
    CHECK("repull: CC 119 pressed between volleys asks NEXT", e.handoff.req == 4 && e.handoff.repulls == 2 && e.handoff.why == SC_HO_OK);
    sc_event hv = sc_hud_event(SC_HUD_REPULL);
    CHECK("repull: the page's ARP is the re-pull, lit between volleys, not mid-volley",
          hv.d1 == SC_CLASH_REPULL && hv.d2 == 0 && (sc_hud_allowed(&e.clash) >> SC_HUD_REPULL & 1u));
    sc_evq_push(&r.in, &hv); tune_run(&e, out, 1, 1);
    CHECK("repull: ... and asks NEXT through the queue", e.handoff.req == 5 && e.handoff.repulls == 3);
    sc_clash lit = e.clash; lit.state = SC_CLASH_PLAYING;
    CHECK("repull: not lit while a volley plays", !(sc_hud_allowed(&lit) >> SC_HUD_REPULL & 1u));
    CC10X(SC_CC_CLASH_ABORT, 127); tune_run(&e, out, 600, 1);
    CC10X(SC_CC_CLASH_START, 127);
    for (int i = 0; i < 20000 && e.clash.state != SC_CLASH_PLAYING; i++) tune_run(&e, out, 1, 1);
    CHECK("repull: a fresh clash playing", e.clash.state == SC_CLASH_PLAYING);
    rej = e.clash.rejected; uint32_t mid = e.handoff.held[SC_HO_MIDVOLLEY];
    CC10X(SC_CC_CLASH_REPULL, 127); tune_run(&e, out, 1, 1);
    CHECK("repull: CC 119 mid-volley refused (counted), no NEXT", e.handoff.req == 5 && e.handoff.held[SC_HO_MIDVOLLEY] == mid + 1u
          && e.clash.rejected == rej + 1u);
}

// ---- Clash mode v2 slice 3: BACK and the clock-gated REWIND hold (scrub.h) ----
static uint8_t hstep(sc_hold *h, const sc_scrub *s, uint32_t ms, uint32_t tick, uint8_t bt)
{
    sc_hold_in in = { ms, tick, 12000u, bt }; return sc_hold_step(h, s->req, s->cancel, &in);   // 120 BPM: a tick 20.8 ms
}
static void test_scrub(void)
{
    // the main loop's hold, alone: 120 BPM, REWIND 4 beats = 96 ticks (2 s), cap 2 x 2 s + 250 ms
    sc_scrub s = { 0 }; sc_hold h = { 0 }; int ok = 1, n = 0;
    CHECK("scrub: beats clamp (0: 2, max 8)", sc_scrub_ticks(0) == 48 && sc_scrub_ticks(3) == 72 && sc_scrub_ticks(50) == 192);
    sc_scrub_try(&s, SC_HO_OK, SC_SCRUB_BACK, 0);
    CHECK("scrub: BACK is one tap, once", hstep(&h, &s, 0, 0, 1) == SC_ACT_BACK && hstep(&h, &s, 5, 0, 1) == SC_ACT_NONE && h.st == SC_HOLD_IDLE);
    sc_scrub_try(&s, SC_HO_OK, SC_SCRUB_REWIND, 4);
    CHECK("scrub: REWIND presses, the duck window opens, the SFX hook counted",
          hstep(&h, &s, 100, 1000, 1) == SC_ACT_PRESS && h.ticks == 96 && h.cap_ms == 4250 && sc_hold_duck(&h) && s.sfx == 1);
    for (uint32_t t = 1; t < 96; t++) { uint8_t a = hstep(&h, &s, 100 + t * 21u, 1000 + t, 1); n += a == SC_ACT_REFRESH; ok &= a == SC_ACT_NONE || a == SC_ACT_REFRESH; }
    CHECK("scrub: 95 ticks held: one refresh at 1 s, no per-tick presses, no release", ok && n == 1 && h.refreshes == 1 && h.st == SC_HOLD_ON);
    CHECK("scrub: the 96th tick releases (TICKS)", hstep(&h, &s, 2116, 1096, 1) == SC_ACT_RELEASE && h.why == SC_REL_TICKS && sc_hold_duck(&h));
    CHECK("scrub: the duck holds a beat after the release", hstep(&h, &s, 2300, 1119, 1) == SC_ACT_NONE && sc_hold_duck(&h)
          && hstep(&h, &s, 2310, 1120, 1) == SC_ACT_NONE && !sc_hold_duck(&h));
    // a frozen clock (external, quiet or stopped mid-hold): refreshes on wall time, then the cap releases
    sc_scrub_try(&s, SC_HO_OK, SC_SCRUB_REWIND, 2); hstep(&h, &s, 5000, 2000, 1); n = 0; ok = 1;
    for (uint32_t ms = 5000; ms < 7250; ms += 10) { uint8_t a = hstep(&h, &s, ms, 2000, 1); n += a == SC_ACT_REFRESH; ok &= a != SC_ACT_RELEASE; }
    CHECK("scrub: ticks frozen: a refresh each second, held to the cap", ok && n == 2 && h.st == SC_HOLD_ON);
    CHECK("scrub: ... the wall-clock cap releases (CAP)", hstep(&h, &s, 7250, 2000, 1) == SC_ACT_RELEASE && h.why == SC_REL_CAP);
    CHECK("scrub: ... the tail ends on its wall beat (500 ms) with the clock frozen", hstep(&h, &s, 7749, 2000, 1) == SC_ACT_NONE && sc_hold_duck(&h)
          && hstep(&h, &s, 7750, 2000, 1) == SC_ACT_NONE && !sc_hold_duck(&h));
    // a cancel (ABORT, START, MIDI Stop); the source leaving Bluetooth; a second request mid-hold
    sc_scrub_try(&s, SC_HO_OK, SC_SCRUB_REWIND, 8); hstep(&h, &s, 9000, 3000, 1);
    CHECK("scrub: 8 beats at 120 BPM: the cap 2 x 4 s + 250 ms, over the 6 s ceiling", h.ticks == 192 && h.cap_ms == SC_SCRUB_CAP_MS);
    sc_scrub_try(&s, SC_HO_OK, SC_SCRUB_BACK, 0);
    CHECK("scrub: a request mid-hold is ignored (busy), the hold runs on", hstep(&h, &s, 9010, 3001, 1) == SC_ACT_NONE && h.busy == 1 && h.st == SC_HOLD_ON);
    sc_scrub_cancel(&s);
    CHECK("scrub: a cancel releases at once (CANCEL), the duck cleared with no tail", hstep(&h, &s, 9020, 3002, 1) == SC_ACT_RELEASE && h.why == SC_REL_CANCEL
          && h.st == SC_HOLD_TAIL && !sc_hold_duck(&h));
    sc_scrub_try(&s, SC_HO_OK, SC_SCRUB_REWIND, 2);
    CHECK("scrub: a new hold may start in the tail", hstep(&h, &s, 9030, 3003, 1) == SC_ACT_PRESS);
    CHECK("scrub: the link or the source gone releases (LINK), the duck cleared with no tail", hstep(&h, &s, 9040, 3004, 0) == SC_ACT_RELEASE
          && h.why == SC_REL_LINK && !sc_hold_duck(&h));
    hstep(&h, &s, 10000, 4000, 1);
    sc_scrub_try(&s, SC_HO_OK, SC_SCRUB_REWIND, 2); sc_scrub_cancel(&s);
    CHECK("scrub: a request and a cancel in one pass: no stale press", hstep(&h, &s, 10010, 4001, 1) == SC_ACT_NONE && h.st == SC_HOLD_IDLE && h.busy == 2);
    sc_scrub_try(&s, SC_HO_OK, SC_SCRUB_REWIND, 2); hstep(&h, &s, 10020, 4002, 1); sc_hold_refused(&h);
    ok = 1; for (uint32_t t = 0; t < 400; t++) ok &= hstep(&h, &s, 10030 + t * 21u, 4003 + t, 1) == SC_ACT_NONE;
    CHECK("scrub: a refused press: idle, no refresh, no release ever", ok && h.st == SC_HOLD_IDLE && h.rel[SC_REL_TICKS] == 1 && h.rel[SC_REL_CAP] == 1
          && h.rel[SC_REL_CANCEL] == 1 && h.rel[SC_REL_LINK] == 1 && !sc_hold_duck(&h));
    CHECK("scrub: every press taken has exactly one release (none lost)", h.presses == h.rel[SC_REL_TICKS] + h.rel[SC_REL_CAP] + h.rel[SC_REL_CANCEL] + h.rel[SC_REL_LINK]);
    // the engine's gate: between volleys only, never in a reload, the source BT; its own counters, not NEXT's
    static sc_midi_router r; static sc_engine e; static int16_t ring[2 * 4096]; static sc_btin b; int16_t out[SC_BLOCK];
    sc_bank none; sc_bank_load(&none, 0, 0);
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &none); e.clash.cfg.chain = 1;
    sc_btin_init(&b, ring, 4096); sc_engine_attach_btin(&e, &b);
    sc_event ev = { 0, SC_EV_CLASH, 0, 0, SC_CLASH_BACK, 0, SC_TRACK_GLOBAL };
    sc_evq_push(&r.in, &ev); tune_run(&e, out, 1, 0);
    CHECK("scrub: BACK with no stream refused (NOT_BT)", e.scrub.req == 0 && e.scrub.held[SC_HO_NOT_BT] == 1);
    bt_feed(&b, 2048); tune_run(&e, out, 1000, 1);
    sc_evq_push(&r.in, &ev); tune_run(&e, out, 1, 1);
    CHECK("scrub: BACK idle, the stream clean: asked (seq 1, kind BACK), no NEXT", e.scrub.req >> 16 == (1u << 8 | SC_SCRUB_BACK)
          && e.scrub.backs == 1 && e.handoff.req == 0);
    ev.d1 = SC_CLASH_REWIND; ev.d2 = 4; sc_evq_push(&r.in, &ev); tune_run(&e, out, 1, 1);
    CHECK("scrub: REWIND idle: 4 beats = 96 ticks, the SFX hook", (e.scrub.req & 0xFFFFFFu) == ((uint32_t)SC_SCRUB_REWIND << 16 | 96u)
          && e.scrub.rewinds == 1 && e.scrub.sfx == 1);
    uint32_t c0 = e.scrub.cancel, rq = e.scrub.req, rej = e.clash.rejected, tf = e.tune_falls;
    CC10X(SC_CC_CLASH_START, 127); tune_run(&e, out, 1, 1);
    CHECK("scrub: GO cancels a hold (START)", e.scrub.cancel == c0 + 1u);
    while (e.clash.state != SC_CLASH_PLAYING) tune_run(&e, out, 1, 1);
    tune_run(&e, out, 50, 1);
    { const uint32_t rw = e.scrub.rewinds;
      sc_evq_push(&r.in, &ev); tune_run(&e, out, 1, 1);
      CHECK("scrub: a mid-volley REWIND (the pull-up) taken: the BT tune rewound", e.scrub.req != rq && e.scrub.rewinds == rw + 1u
            && e.clash.rejected == rej);
      rq = e.scrub.req; }
    ev.d1 = SC_CLASH_BACK; sc_evq_push(&r.in, &ev); tune_run(&e, out, 1, 1);
    CHECK("scrub: mid-volley BACK refused (counted), nothing asked", e.scrub.req == rq && e.scrub.held[SC_HO_MIDVOLLEY] == 1
          && e.clash.rejected == rej + 1u && e.tune_falls == tf);
    CC10X(SC_CC_CLASH_RELOAD, 127); tune_run(&e, out, 1, 1);
    ev.d1 = SC_CLASH_REWIND; sc_evq_push(&r.in, &ev); tune_run(&e, out, 1, 1);
    CHECK("scrub: in a reload REWIND is held back as RELOAD", e.clash.state == SC_CLASH_RELOAD && e.scrub.req == rq && e.scrub.held[SC_HO_RELOAD] == 1);
    CC10X(SC_CC_CLASH_ABORT, 127); tune_run(&e, out, 600, 1);
    CHECK("scrub: ABORT cancels a hold", e.scrub.cancel == c0 + 2u);
    sc_engine_usb_in(&e, 1); sc_evq_push(&r.in, &ev); tune_run(&e, out, 1, 1);
    CHECK("scrub: USB audio in the source: refused (NOT_BT)", e.scrub.req == rq && e.scrub.held[SC_HO_NOT_BT] == 2);
    sc_engine_usb_in(&e, 0);
    // MIDI Stop from the chosen external port cancels; a Stop from another port does not
    #define RT(st, port) sc_midi_ingress(&r, (port), e.clock.tick, (st), 0, 0)
    CC10X(SC_CC_CLOCK_SRC, 32); RT(0xFA, SC_PORT_USB); tune_run(&e, out, 1, 1);
    RT(0xFC, SC_PORT_BLE); tune_run(&e, out, 1, 1);
    CHECK("scrub: a Stop from another port: no cancel", e.csrc.running && e.scrub.cancel == c0 + 2u);
    RT(0xFC, SC_PORT_USB); tune_run(&e, out, 1, 1);
    CHECK("scrub: MIDI Stop on the chosen port cancels a hold", !e.csrc.running && e.scrub.cancel == c0 + 3u);
    RT(0xFC, SC_PORT_USB); tune_run(&e, out, 1, 1);
    CHECK("scrub: ... a second Stop is no new cancel", e.scrub.cancel == c0 + 3u);
    #undef RT
}
// ---- Clash mode v2 slice 4: the A2DP duck while scrubbed, the record-rewind SFX ----
static void test_scrub_duck(void)   // after test_bank: bank_raw holds the baked fixture (index 0: KICK, a one-shot)
{
    // btin alone: down to -18 dB and back up, ramped (no step bigger than the DC's own ramp slope), the groove ceiling kept
    static int16_t ring[2 * 4096]; static sc_btin b; int16_t d[256], prev = 0; uint32_t clips = 0; int st = 0;
    sc_btin_init(&b, ring, 4096);
    for (int k = 0; k < 20; k++) { bt_fill(&b, 20000, 20000, 256); bt_mix0(&b, d, 256, &clips); }
    const int open = d[255]; prev = d[255];
    for (int k = 0; k < 20; k++) { sc_btin_duck(&b, SC_BTIN_SCRUB); bt_fill(&b, 20000, 20000, 256); bt_mix0(&b, d, 256, &clips); int m = max_step(d, 256, prev); prev = d[255]; st = m > st ? m : st; }
    CHECK("scrub duck: onset ramps the stream to -18 dB", sc_ramp_gain(&b.duck) == SC_SCRUB_DUCK_Q15 && d[255] == sc_mul_q15(20000, SC_SCRUB_DUCK_Q15)
          && open == sc_mul_q15(20000, SC_BTIN_Q15) && !clips);
    for (int k = 0; k < 20; k++) { sc_btin_duck(&b, SC_BTIN_OPEN); bt_fill(&b, 20000, 20000, 256); bt_mix0(&b, d, 256, &clips); int m = max_step(d, 256, prev); prev = d[255]; st = m > st ? m : st; }
    CHECK("scrub duck: release ramps back to nominal", sc_ramp_gain(&b.duck) == SC_Q15_ONE && d[255] == open);
    CHECK("scrub duck: no click either way (each step under 1/16 of the level)", st > 0 && st < open / 16);
    sc_btin_duck(&b, SC_BTIN_SCRUB); for (int k = 0; k < 20; k++) { bt_fill(&b, 20000, 20000, 256); bt_mix0(&b, d, 256, &clips); }
    sc_btin_duck(&b, SC_BTIN_CEIL);  for (int k = 0; k < 20; k++) { bt_fill(&b, 20000, 20000, 256); bt_mix0(&b, d, 256, &clips); }
    CHECK("scrub duck: released under a groove: up to the CC 107 = 32 ceiling, no further", sc_ramp_gain(&b.duck) == SC_RIDDIM_DUCK_Q15);
    sc_btin_duck(&b, SC_BTIN_HOLD);  for (int k = 0; k < 20; k++) { bt_fill(&b, 20000, 20000, 256); bt_mix0(&b, d, 256, &clips); }
    sc_btin_duck(&b, SC_BTIN_SCRUB); for (int k = 0; k < 20; k++) { bt_fill(&b, 20000, 20000, 256); bt_mix0(&b, d, 256, &clips); }
    CHECK("scrub duck: from held silent, up to -18 dB (ramped)", sc_ramp_gain(&b.duck) == SC_SCRUB_DUCK_Q15 && b.duck.target == SC_SCRUB_DUCK_Q15);

    // the engine reads scrub.duck each block: onset, release, USB in, the synth fallback's hold wins
    static sc_midi_router r; static sc_engine e; static sc_btin eb; static int16_t ering[2 * 4096]; int16_t out[SC_BLOCK];
    sc_bank ok; sc_bank_load(&ok, bank_raw, SC_RIDDIM_BYTES);
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &ok); e.clash.cfg.chain = 1;
    sc_btin_init(&eb, ering, 4096); sc_engine_attach_btin(&e, &eb);
    bt_feed(&eb, 2048); tune_run(&e, out, 1000, 1);
    CHECK("scrub duck: engine: open with no window", eb.duck.target == SC_Q15_ONE && e.scrub.sfx_idx == SC_SCRUB_SFX_NONE);
    e.scrub.duck = 1; tune_run(&e, out, 1, 1);
    CHECK("scrub duck: engine: the window opens the duck on the next block", eb.duck.target == SC_SCRUB_DUCK_Q15);
    tune_run(&e, out, 50, 1);
    CHECK("scrub duck: engine: held at -18 dB through the window", sc_ramp_gain(&eb.duck) == SC_SCRUB_DUCK_Q15 && e.tune_falls == 0);
    sc_engine_usb_in(&e, 1); tune_run(&e, out, 1, 1);
    CHECK("scrub duck: engine: USB audio in: not ducked by a stale window", eb.duck.target == SC_Q15_ONE);
    sc_engine_usb_in(&e, 0); tune_run(&e, out, 1, 1);
    e.scrub.duck = 0; tune_run(&e, out, 1, 1);
    CHECK("scrub duck: engine: the window cleared: released at once (ramped)", eb.duck.target == SC_Q15_ONE);
    tune_run(&e, out, 200, 1);   // SC_RIDDIM_DUCK_OUT: 4096 samples
    CHECK("scrub duck: engine: back to nominal", sc_ramp_gain(&eb.duck) == SC_Q15_ONE);
    e.scrub.duck = 1; e.tune = SC_TUNE_SYNTH; sc_engine_render(&e, out, SC_BLOCK);   // tune_block resets it after the duck
    CHECK("scrub duck: engine: the synth fallback's hold wins over the window", eb.duck.target == 0);
    e.tune = SC_TUNE_BANK; e.scrub.duck = 0; tune_run(&e, out, 200, 1);   // out of the hold's fade

    // the SFX: one per REWIND accepted, none for BACK or a refusal; no slot / not in the bank: counted, silent
    sc_event ev = { 0, SC_EV_CLASH, 0, 0, SC_CLASH_REWIND, 2, SC_TRACK_GLOBAL };
    uint32_t p0 = e.shot.played;
    sc_evq_push(&r.in, &ev); tune_run(&e, out, 1, 1);
    CHECK("scrub sfx: no slot set: the cue counted missed, nothing played", e.scrub.sfx == 1 && e.scrub.sfx_miss == 1 && e.shot.played == p0);
    CHECK("scrub sfx: a slot not in the bank refused, NONE taken", !sc_engine_scrub_sfx_slot(&e, 200, 100) && e.scrub.sfx_idx == SC_SCRUB_SFX_NONE
          && sc_engine_scrub_sfx_slot(&e, SC_SCRUB_SFX_NONE, 0) && e.scrub.sfx_vel == 1);
    CHECK("scrub sfx: slot 0 (KICK) set", sc_engine_scrub_sfx_slot(&e, 0, 200) && e.scrub.sfx_idx == 0 && e.scrub.sfx_vel == 127);
    sc_evq_push(&r.in, &ev); tune_run(&e, out, 1, 1);
    CHECK("scrub sfx: an accepted REWIND fires it once", e.scrub.sfx == 2 && e.scrub.sfx_miss == 1 && e.shot.played == p0 + 1u && e.shot.idx == 0);
    ev.d1 = SC_CLASH_BACK; sc_evq_push(&r.in, &ev); tune_run(&e, out, 1, 1);
    CHECK("scrub sfx: BACK fires none", e.scrub.backs == 1 && e.scrub.sfx == 2 && e.shot.played == p0 + 1u);
    CC10X(SC_CC_CLASH_START, 127); while (e.clash.state != SC_CLASH_PLAYING) tune_run(&e, out, 1, 1);
    tune_run(&e, out, 50, 1); uint32_t p1 = e.shot.played;
    ev.d1 = SC_CLASH_REWIND; sc_evq_push(&r.in, &ev); tune_run(&e, out, 1, 1);
    CHECK("scrub sfx: a mid-volley REWIND (the pull-up) fires it too", e.scrub.sfx == 3 && e.shot.played == p1 + 1u && e.scrub.held[SC_HO_MIDVOLLEY] == 0);
    sc_bank none; sc_bank_load(&none, 0, 0); sc_engine_bank(&e, &none);
    CC10X(SC_CC_CLASH_ABORT, 127); tune_run(&e, out, 600, 1); sc_evq_push(&r.in, &ev); tune_run(&e, out, 1, 1);
    CHECK("scrub sfx: the slot gone with the bank: counted missed, nothing played", e.scrub.sfx == 4 && e.scrub.sfx_miss == 2 && e.shot.played == p1 + 1u);
}
// v2 slice 5: a bank shaped like the baked one (BASS, SKANK loops, HORN, then REWIND last: a 16 kHz one-shot), so the
// boot rule and the SFX can be checked without .staging/ (the real rewind.wav is local only)
static uint32_t sfx_raw[(12u + 12u * 4u + 4u * 2u * 3u + 2u * 1600u) / 4u + 4u];
static uint32_t sfx_bank(uint16_t count)   // count 3: the bank without REWIND; 4: with it (index 3)
{
    static const uint32_t fr[4] = { 4, 4, 4, 1600 };   // REWIND: 0.1 s of a 400 Hz square at 17000 (-5.7 dBFS)
    static const uint16_t fl[4] = { SC_BANK_LOOP, SC_BANK_LOOP, 0, 0 };
    uint8_t *b = (uint8_t *)sfx_raw; uint32_t off = SC_BANK_HEAD + SC_BANK_ENTRY * count;
    memset(sfx_raw, 0, sizeof sfx_raw); memcpy(b, "SCRB", 4); b[4] = 1; b[6] = (uint8_t)count;
    for (uint16_t i = 0; i < count; i++) {
        uint8_t *en = b + SC_BANK_HEAD + SC_BANK_ENTRY * i; uint32_t o = off;
        en[0] = (uint8_t)o; en[1] = (uint8_t)(o >> 8); en[4] = (uint8_t)fr[i]; en[5] = (uint8_t)(fr[i] >> 8);
        en[8] = 0x80; en[9] = 0x3E; en[10] = (uint8_t)fl[i];   // 16000 Hz
        int16_t *pcm = (int16_t *)(b + o);
        for (uint32_t k = 0; k < fr[i]; k++) pcm[k] = i == 3u ? ((k / 20u) & 1u ? -17000 : 17000) : 1000;
        off += (fr[i] * 2u + 3u) & ~3u;
    }
    b[8] = (uint8_t)off; b[9] = (uint8_t)(off >> 8);
    return off;
}
static void test_bank_pcm8(void)   // flags bit1: signed 8-bit frames, a byte each, played as v * 256
{
    static uint32_t raw[(SC_BANK_HEAD + SC_BANK_ENTRY + 2000u) / 4u + 1u]; uint8_t *b = (uint8_t *)raw;
    const uint32_t fr = 2000u, off = SC_BANK_HEAD + SC_BANK_ENTRY, len = off + fr;
    memset(raw, 0, sizeof raw); memcpy(b, "SCRB", 4); b[4] = 1; b[6] = 1; b[8] = (uint8_t)len; b[9] = (uint8_t)(len >> 8);
    uint8_t *en = b + SC_BANK_HEAD; en[0] = (uint8_t)off; en[4] = (uint8_t)fr; en[5] = (uint8_t)(fr >> 8);
    en[8] = 0x80; en[9] = 0x3E; en[10] = SC_BANK_PCM8;                                   // 16000 Hz, 8-bit
    for (uint32_t k = 0; k < fr; k++) ((int8_t *)(b + off))[k] = k & 1u ? -100 : 64;
    sc_bank bk; sc_sample x;
    CHECK("bank pcm8: an 8-bit entry (a byte a frame) loads", sc_bank_load(&bk, raw, len) == SC_BANK_OK
          && sc_bank_get(&bk, 0, &x) && x.frames == fr && (x.flags & SC_BANK_PCM8));
    en[10] = 0;
    CHECK("bank pcm8: the same frames as 16-bit run past the end: refused", sc_bank_load(&bk, raw, len) == SC_BANK_BAD_ENTRY);
    en[10] = SC_BANK_PCM8; sc_bank_load(&bk, raw, len);
    static sc_shot s; int16_t out[1200]; sc_shot_init(&s, 16000, &bk); sc_shot_trigger(&s, 0, 127);
    sc_shot_render(&s, out, 1200);
    const int16_t g = (int16_t)(127 << 8);
    CHECK("bank pcm8: plays v * 256 (64 -> 16384, -100 -> -25600) at the velocity's gain",
          s.pcm8 && out[1000] == sc_mul_q15(16384, g) && out[1001] == sc_mul_q15(-25600, g));
    sc_shot_render(&s, out, 1200);
    CHECK("bank pcm8: it ends on its frames (one play)", !s.active && s.played == 1u);
}
static void test_scrub_sfx(void)
{
    static sc_midi_router r; static sc_engine e; static sc_btin eb; static int16_t ering[2 * 4096]; int16_t out[SC_BLOCK];
    sc_bank b3, b4; sc_sample x;
    CHECK("sfx bank: without REWIND loads (3)", sc_bank_load(&b3, sfx_raw, sfx_bank(3)) == SC_BANK_OK && b3.count == 3);
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &b3); e.clash.cfg.chain = 1;
    // the boot rule (app.c): the baked REWIND index, taken only if the bank loaded holds it
    CHECK("sfx boot: REWIND index absent from the bank: refused, stays NONE",
          !sc_engine_scrub_sfx_slot(&e, 3, SC_SCRUB_SFX_VEL) && e.scrub.sfx_idx == SC_SCRUB_SFX_NONE);
    CHECK("sfx boot: no REWIND baked (NONE): taken, off", sc_engine_scrub_sfx_slot(&e, SC_SCRUB_SFX_NONE, SC_SCRUB_SFX_VEL)
          && e.scrub.sfx_idx == SC_SCRUB_SFX_NONE);
    CHECK("sfx bank: with REWIND loads (4)", sc_bank_load(&b4, sfx_raw, sfx_bank(4)) == SC_BANK_OK && b4.count == 4
          && sc_bank_get(&b4, 3, &x) && x.frames == 1600 && x.rate == 16000 && !(x.flags & SC_BANK_LOOP));
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &b4); e.clash.cfg.chain = 1;
    sc_btin_init(&eb, ering, 4096); sc_engine_attach_btin(&e, &eb);
    CHECK("sfx boot: REWIND in the bank: slot 3 at the default velocity",
          sc_engine_scrub_sfx_slot(&e, 3, SC_SCRUB_SFX_VEL) && e.scrub.sfx_idx == 3 && e.scrub.sfx_vel == SC_SCRUB_SFX_VEL);
    bt_feed(&eb, 2048); tune_run(&e, out, 1000, 1);
    // an accepted REWIND: one one-shot of slot 3, under the bus's -6 dB shot gain, done once its frames run out
    sc_event ev = { 0, SC_EV_CLASH, 0, 0, SC_CLASH_REWIND, 2, SC_TRACK_GLOBAL };
    uint32_t p0 = e.shot.played, rj = e.shot.rejected; int pk = 0;
    sc_evq_push(&r.in, &ev); tune_run(&e, out, 1, 1);
    CHECK("sfx: an accepted REWIND plays slot 3 once, as a one-shot", e.scrub.sfx == 1 && !e.scrub.sfx_miss
          && e.shot.played == p0 + 1u && e.shot.idx == 3 && !e.shot.loop && e.shot.rejected == rj);
    for (uint32_t i = 0; i < 4410u / SC_BLOCK + 4u; i++) {   // 0.1 s at 16 kHz -> 4410 output samples, plus slack
        bt_feed(&eb, SC_BLOCK); sc_engine_render(&e, out, SC_BLOCK);
        for (uint32_t k = 0; k < SC_BLOCK; k++) { int a = out[k] < 0 ? -out[k] : out[k]; if (a > pk) pk = a; }
    }
    CHECK("sfx: heard, and under its -6 dB bus gain (headroom)", pk > 1000 && pk <= 17000 * SC_SHOT_BUS_Q15 / 32768 + 64);
    CHECK("sfx: the one-shot ends on its own", !e.shot.active && sc_shot_quiet(&e.shot));
    tune_run(&e, out, 1200, 1);   // well past the 2-beat hold and its tail
    CHECK("sfx: the hold's release fires nothing more", e.scrub.sfx == 1 && e.shot.played == p0 + 1u && !e.scrub.duck);
    // a second REWIND while the first still plays: one more cue, the voice stolen through its ramp (not stacked)
    sc_evq_push(&r.in, &ev); tune_run(&e, out, 5, 1);
    uint32_t p1 = e.shot.played;
    sc_evq_push(&r.in, &ev); tune_run(&e, out, 4, 1);   // the steal's ramp, then the new start
    CHECK("sfx: a REWIND over a playing SFX: the one voice retriggered",
          e.scrub.sfx == 3 && e.shot.played == p1 + 1u && e.shot.idx == 3 && e.shot.active);
    // BACK plays nothing; the bank swapped for one without REWIND: the slot is gone, cues counted missed, silent
    ev.d1 = SC_CLASH_BACK; tune_run(&e, out, 1200, 1); p1 = e.shot.played;
    sc_evq_push(&r.in, &ev); tune_run(&e, out, 1, 1);
    CHECK("sfx: BACK plays no SFX", e.shot.played == p1 && e.scrub.sfx == 3);
    sc_engine_bank(&e, &b3); tune_run(&e, out, 1200, 1); ev.d1 = SC_CLASH_REWIND;
    sc_evq_push(&r.in, &ev); tune_run(&e, out, 1, 1);
    CHECK("sfx: slot 3 gone with the bank: missed, nothing played", e.scrub.sfx_miss == 1 && e.shot.played == p1);
}
// Guards (after the slice-5 bake): the record-rewind SFX is never the section's phrase stab; a stamp is a one-shot
// (a loop slot refused, the default the first one-shot); the stamp player stops at judging and on an abort, so a
// loop started on it (a ch-10 note-on with no note-off) cannot run on through JUDGE
static void test_guards(void)
{
    static sc_midi_router r; static sc_engine e; int16_t out[SC_BLOCK];
    sc_bank b3, b4;                              // both built in sfx_raw: one at a time
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    // the section stab: the second non-loop entry, unless it is the SFX's slot
    CHECK("guard bank: 4 entries, loops at 0 and 1", sc_bank_load(&b4, sfx_raw, sfx_bank(4)) == SC_BANK_OK && b4.count == 4);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &b4);
    CHECK("guard section: no SFX slot, callout 2 and stab 3", e.section.callout == 2 && e.section.stab == 3);
    CHECK("guard section: the SFX slot 3 is no stab, it falls back to the callout",
          sc_engine_scrub_sfx_slot(&e, 3, SC_SCRUB_SFX_VEL) && e.section.callout == 2 && e.section.stab == 2);
    sc_engine_bank(&e, &b4);
    CHECK("guard section: a bank reload keeps the SFX off the stab", e.scrub.sfx_idx == 3 && e.section.stab == 2);
    CHECK("guard section: the SFX slot off (NONE), the stab is 3 again",
          sc_engine_scrub_sfx_slot(&e, SC_SCRUB_SFX_NONE, SC_SCRUB_SFX_VEL) && e.section.stab == 3);
    sc_section_avoid(&e.section, 2);
    CHECK("guard section: the avoided slot is no callout either: the next one-shot takes both", e.section.callout == 3 && e.section.stab == 3);
    // the stamp slot: one-shots only, the default the first one-shot (index 0 is a loop here)
    CHECK("guard stamp: the default slot is the first one-shot, not loop 0", e.clash.cfg.stamp_idx == 2);
    CHECK("guard stamp: loop slots refused, the slot kept", !sc_engine_clash_stamp_slot(&e, 0, 127)
          && !sc_engine_clash_stamp_slot(&e, 1, 127) && e.clash.cfg.stamp_idx == 2);
    CHECK("guard stamp: a one-shot slot taken", sc_engine_clash_stamp_slot(&e, 3, 127) && e.clash.cfg.stamp_idx == 3);
    #define CC10(cc, v) sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB9, (cc), (v))
    #define SETTLE() do { for (int k = 0; k < 16; k++) sc_engine_render(&e, out, SC_BLOCK); } while (0)   // > SC_RAMP_LEN
    e.clash.cfg.stamp_idx = 0;                                   // a loop slot set behind the engine's back
    CC10(SC_CC_CLASH_START, 127); play_until(&e, SC_CLASH_PLAYING, out);
    uint32_t p0 = e.shot.played;
    CC10(SC_CC_CLASH_STAMP, 127); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("guard stamp: a loop slot at stamp time: NO SLOT, nothing played", e.clash.no_slot == 1 && !e.clash.stamps
          && e.shot.played == p0 && sc_shot_quiet(&e.shot));
    // a loop on the stamp player (ch-10 note 36 = index 0, no note-off) stops at judging
    sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0x99, SC_SHOT_NOTE0, 100); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("guard judge: a ch-10 loop plays on the stamp player", e.shot.active && e.shot.loop && e.shot.idx == 0);
    play_until(&e, SC_CLASH_JUDGE, out); SETTLE();
    CHECK("guard judge: the round end into JUDGE stops it (ramped)", e.clash.state == SC_CLASH_JUDGE && sc_shot_quiet(&e.shot));
    // ...and on an abort
    CC10(SC_CC_CLASH_VERDICT, 0); play_until(&e, SC_CLASH_PLAYING, out);
    sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0x99, SC_SHOT_NOTE0, 100); sc_engine_render(&e, out, SC_BLOCK);
    CHECK("guard abort: a loop plays in round 2", e.clash.round == 1 && e.shot.active && e.shot.loop);
    CC10(SC_CC_CLASH_ABORT, 127); SETTLE();
    CHECK("guard abort: the abort stops it (ramped)", e.clash.state == SC_CLASH_IDLE && sc_shot_quiet(&e.shot));
    // only one non-loop, and it is the SFX's: no stab at all (never the SFX)
    sc_bank_load(&b3, sfx_raw, sfx_bank(3)); sc_engine_bank(&e, &b3); sc_section_avoid(&e.section, 2);
    CHECK("guard section: the only one-shot is the SFX's (the scratch-only bank): no callout, no stab", e.section.callout == SC_SECTION_NONE && e.section.stab == SC_SECTION_NONE);
    #undef SETTLE
    #undef CC10
}
// ---- Stage A preamp (preamp.h): HPF + 4-band isolator on the bus insert, meters, the tail's clip count
static double pre_sine(sc_preamp *p, double f, double amp, int16_t *max_dy)   // RMS gain in dB after 0.5 s of settling
{
    int32_t blk[SC_BLOCK]; double si = 0, so = 0; int32_t prev = 0, dy = 0;
    for (uint32_t t = 0; t < 44100u * 3u / 2u; t += SC_BLOCK) {
        for (uint32_t i = 0; i < SC_BLOCK; i++) blk[i] = (int32_t)lrint(amp * sin(2.0 * 3.14159265358979323846 * f * (double)(t + i) / 44100.0));
        int32_t in[SC_BLOCK]; memcpy(in, blk, sizeof blk);
        sc_preamp_insert(p, blk, SC_BLOCK);
        for (uint32_t i = 0; i < SC_BLOCK; i++) {
            int32_t d = blk[i] - prev; d = d < 0 ? -d : d; if (t + i && d > dy) dy = d; prev = blk[i];
            if (t >= 22050u) { si += (double)in[i] * in[i]; so += (double)blk[i] * blk[i]; }
        }
    }
    if (max_dy) *max_dy = (int16_t)(dy > 32767 ? 32767 : dy);
    return 10.0 * log10((so + 1e-9) / si);
}
static uint32_t pre_settle(sc_preamp *p)          // samples of silence until the insert rests (bounded)
{
    int32_t blk[SC_BLOCK] = {0}; uint32_t n = 0;
    while (!sc_preamp_idle(p) && n < 44100u) { sc_preamp_insert(p, blk, SC_BLOCK); n += SC_BLOCK; }
    return n;
}

static void test_preamp(void)
{
    static sc_preamp p; int16_t dy;
    _Static_assert(sizeof(sc_preamp) <= 512u, "sc_preamp past its 512 B share of SC_STATE_RAM_BYTES");
    sc_preamp_init(&p);
    { int32_t a[SC_BLOCK], b[SC_BLOCK]; int same = 1;
      for (uint32_t i = 0; i < SC_BLOCK; i++) a[i] = b[i] = (int32_t)(i * 2741u % 60001u) - 30000;
      sc_preamp_insert(&p, b, SC_BLOCK); for (uint32_t i = 0; i < SC_BLOCK; i++) same &= a[i] == b[i];
      CHECK("preamp: at rest (HPF Flat, bands open) the insert is bit-exact", same && sc_preamp_idle(&p)); }
    // the open bands sum flat: engaged with no band killed (a bit past the bands keeps it engaged; test only)
    p.iso_on = 1; p.kill = 0x10; sc_ramp_set(&p.iso_mix, SC_Q15_ONE);
    { static const double f[] = { 30, 60, 90, 200, 300, 1000, 3000, 8000, 15000 }; double worst = 0;
      for (uint32_t i = 0; i < sizeof f / sizeof f[0]; i++) { double g = fabs(pre_sine(&p, f[i], 16384, 0)); if (g > worst) worst = g; }
      printf("     isolator open-band sum: worst %.3f dB\n", worst);
      CHECK("isolator: open bands sum flat (LR4 + all-pass compensation, within 0.1 dB, 30 Hz-15 kHz)", worst < 0.1); }
    sc_preamp_init(&p);
    // kill depth, by band (LATCH), each band's own centre; the other bands pass
    { static const double fc[SC_ISO_BANDS] = { 40, 165, 950, 10000 }, need[SC_ISO_BANDS] = { 24, 12, 30, 30 };
      static const double other[SC_ISO_BANDS] = { 1000, 3000, 60, 300 };
      int ok = 1;
      sc_preamp_mode(&p, SC_ISO_LATCH);
      for (uint8_t b = 0; b < SC_ISO_BANDS; b++) {
          sc_preamp_band(&p, b, 1); sc_preamp_band(&p, b, 0);
          double k = pre_sine(&p, fc[b], 16384, 0), o = pre_sine(&p, other[b], 16384, 0);
          printf("     kill %u: %.1f dB at %.0f Hz, %.2f dB at %.0f Hz\n", b, k, fc[b], o, other[b]);
          ok &= k < -need[b] && fabs(o) < 0.25;
          sc_preamp_band(&p, b, 1); pre_settle(&p);
      }
      CHECK("isolator: each kill takes its band down (SUB 24, BASS 12, MIDS/TOPS 30 dB) and leaves the others", ok); }
    // ramps: a kill lands in 441 samples (one block of slack) with no click; release returns to rest, bit-exact
    { sc_preamp_init(&p); sc_preamp_band(&p, SC_ISO_MIDS, 1);
      int32_t blk[SC_BLOCK] = {0}; uint32_t n = 0;
      while (!sc_ramp_done(&p.band[SC_ISO_MIDS]) && n < 4096u) { sc_preamp_insert(&p, blk, SC_BLOCK); n += SC_BLOCK; }
      CHECK("isolator: a kill ramps over ~10 ms (441 samples, block slack)", n >= SC_PRE_RAMP && n <= SC_PRE_RAMP + SC_BLOCK);
      sc_preamp_band(&p, SC_ISO_MIDS, 0);
      uint32_t s = pre_settle(&p);
      CHECK("isolator: MOMENTARY release opens and rests (bypassed again)", p.kill == 0 && !p.iso_on && s <= SC_PRE_RAMP + SC_BLOCK);
      int16_t ref; pre_sine(&p, 1000, 16384, &ref);
      sc_preamp_band(&p, SC_ISO_MIDS, 1); pre_sine(&p, 1000, 16384, &dy);
      CHECK("isolator: engaging a kill on a 1 kHz tone adds no click (max step within the tone's own)", dy <= ref + ref / 8); }
    // key modes
    { sc_preamp_init(&p); int ok = 1;
      sc_preamp_band(&p, SC_ISO_SUB, 1); ok &= p.kill == 1; sc_preamp_band(&p, SC_ISO_SUB, 0); ok &= p.kill == 0;
      sc_preamp_mode(&p, SC_ISO_LATCH);
      sc_preamp_band(&p, SC_ISO_BASS, 1); sc_preamp_band(&p, SC_ISO_BASS, 0); ok &= p.kill == 2;
      sc_preamp_band(&p, SC_ISO_TOPS, 1); ok &= p.kill == 10; sc_preamp_band(&p, SC_ISO_BASS, 1); ok &= p.kill == 8;
      sc_preamp_mode(&p, SC_ISO_SOLO); ok &= p.kill == 0;
      sc_preamp_band(&p, SC_ISO_BASS, 1); ok &= p.kill == 0xD; sc_preamp_band(&p, SC_ISO_MIDS, 1); ok &= p.kill == 0xB;
      sc_preamp_band(&p, SC_ISO_MIDS, 0); ok &= p.kill == 0xB; sc_preamp_band(&p, SC_ISO_MIDS, 1); ok &= p.kill == 0;
      sc_preamp_band(&p, SC_ISO_SUB, 1); sc_preamp_reset(&p, 0); ok &= p.kill == 0 && p.mode == SC_ISO_SOLO;
      CHECK("isolator: MOMENTARY holds, LATCH toggles, SOLO moves/clears, a mode change and a reset open all", ok);
      sc_preamp_init(&p); ok = !sc_preamp_cc(&p, 19, 127) && !sc_preamp_cc(&p, 26, 127);
      ok &= sc_preamp_cc(&p, SC_CC_ISO_MODE, 64) && p.mode == SC_ISO_LATCH;
      ok &= sc_preamp_cc(&p, SC_CC_ISO_MODE, 127) && p.mode == SC_ISO_SOLO && sc_preamp_cc(&p, SC_CC_ISO_MODE, 0) && p.mode == SC_ISO_MOMENTARY;
      ok &= sc_preamp_cc(&p, SC_CC_ISO_TOPS, 127) && p.kill == 8 && sc_preamp_cc(&p, SC_CC_ISO_TOPS, 0) && p.kill == 0;
      ok &= sc_preamp_cc(&p, SC_CC_HPF, 127) && p.hpf.step == 10 && sc_preamp_cc(&p, SC_CC_HPF, 12) && p.hpf.step == 1;
      ok &= sc_preamp_cc(&p, SC_CC_HPF, 0) && p.hpf.step == 0;
      CHECK("preamp CCs: 20-23 keys, 24 mode thirds, 25 HPF v*11/128; 19 and 26 not the preamp's", ok); }
    // HPF: 18 dB/oct Butterworth: -3 dB at each corner, ~-18 dB an octave below, ~0 an octave above
    { static const double hz[SC_HPF_STEPS] = { 0, 70, 100, 150, 250, 500, 1000, 2000, 3000, 5000, 7500 };
      int ok = 1;
      for (uint8_t s = 1; s < SC_HPF_STEPS; s++) {
          sc_preamp_init(&p); sc_preamp_hpf(&p, s);
          double c = pre_sine(&p, hz[s], 16384, 0), lo = pre_sine(&p, hz[s] / 2, 16384, 0);
          double hi = hz[s] * 2 < 20000 ? pre_sine(&p, hz[s] * 2, 16384, 0) : 0;
          if (c > -2.4 || c < -3.6 || lo > -15 || hi < -0.5) { ok = 0; printf("     HPF %u: %.2f / %.2f / %.2f dB\n", s, c, lo, hi); }
      }
      CHECK("HPF: 10 corners at -3 dB (+-0.6), -15 dB or more an octave below, flat an octave above", ok); }
    { sc_preamp_init(&p); sc_preamp_hpf(&p, 3); pre_sine(&p, 1000, 16384, 0);
      int16_t ref; pre_sine(&p, 1000, 16384, &ref);
      sc_preamp_hpf(&p, 7);
      int32_t blk[SC_BLOCK] = {0}; uint32_t b = 0;
      while (p.hpf.g != p.hpf.g_to && b < 100u) { sc_preamp_insert(&p, blk, SC_BLOCK); b++; }
      CHECK("HPF: a corner change glides g once a block, 14 blocks (~10 ms)", b == SC_HPF_GLIDE && p.hpf.g == 4700);
      sc_preamp_hpf(&p, 3); pre_sine(&p, 1000, 16384, &dy);
      CHECK("HPF: a gliding corner on a 1 kHz tone adds no click", dy <= ref + ref / 8);
      sc_preamp_hpf(&p, 0); uint32_t s = pre_settle(&p);
      CHECK("HPF: Flat fades the wet mix out and rests (bit-exact again)", !p.hpf.on && s <= SC_PRE_RAMP + SC_BLOCK); }
    // worst case: 4x full scale through the HPF and a killed band does not wrap; past +12 dBFS clamps and counts
    { sc_preamp_init(&p); sc_preamp_hpf(&p, 1); sc_preamp_band(&p, SC_ISO_SUB, 1);
      double g = pre_sine(&p, 1000, 4.0 * 32767, 0);
      CHECK("preamp: 4x full scale (the bus sum's reach) passes 1 kHz unwrapped (+-0.2 dB)", fabs(g) < 0.2 && !p.clamps);
      int32_t blk[SC_BLOCK]; for (uint32_t i = 0; i < SC_BLOCK; i++) blk[i] = i & 1 ? 400000 : -400000;
      sc_preamp_insert(&p, blk, SC_BLOCK);
      int ok = p.clamps == SC_BLOCK; for (uint32_t i = 0; i < SC_BLOCK; i++) ok &= blk[i] < (1 << 19) && blk[i] > -(1 << 19);
      CHECK("preamp: input past +12 dBFS clamps, counted, bounded", ok); }
    // meters: peak exact, held ~1 s, then -20 dB in ~1.7 s; RMS of a square = its level
    { sc_meter m = {0}; uint32_t b;
      for (b = 0; b < 4000u; b++) { for (uint32_t i = 0; i < SC_BLOCK; i++) sc_meter_add(&m, i & 1 ? 16384 : -16384); sc_meter_end(&m, SC_BLOCK); }
      uint32_t pk = sc_meter_peak(&m), rms = sc_meter_rms(&m);
      CHECK("meter: peak exact and RMS of a square within 1%", pk == 16384 && rms > 16220 && rms < 16548);
      for (b = 0; b < SC_METER_HOLD; b++) { sc_meter_end(&m, SC_BLOCK); }
      int held = sc_meter_peak(&m) == 16384;
      for (b = 0; b < 2358u; b++) sc_meter_end(&m, SC_BLOCK);
      pk = sc_meter_peak(&m);
      CHECK("meter: peak held ~1 s, then about -20 dB after ~1.7 s", held && pk > 1474 && pk < 1802);
      CHECK("meter: RMS falls 30 dB or more in ~2.7 s of silence (0.37 s time constant)", sc_meter_rms(&m) < 518);
      sc_meter_add(&m, 300000); sc_meter_end(&m, 1);
      CHECK("meter: a pre-clip peak past full scale is kept", sc_meter_peak(&m) == 300000); }
    // engine: the one-shot channel's CCs reach the preamp; panic, ABORT and JUDGE open the bands; meters fill
    { static sc_midi_router r; static sc_engine e; int16_t out[SC_BLOCK];
      sc_midi_init(&r, 0x07, 0, 0xFFFF);
      sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024);
      #define CC10(cc, v) sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB9, (cc), (v))
      CHECK("engine: the preamp (then the sweep) is the bus insert, at rest", e.bus.insert && e.bus.ictx == &e && sc_preamp_idle(&e.pre) && sc_sweep_idle(&e.sweep));
      CC10(SC_CC_ISO_MODE, 64); CC10(SC_CC_ISO_BASS, 127); CC10(SC_CC_HPF, 60); sc_engine_render(&e, out, SC_BLOCK);
      CHECK("engine: CC 24/21/25 on ch 10 latch BASS and set the HPF", e.pre.mode == SC_ISO_LATCH && e.pre.kill == 2 && e.pre.hpf.step == 5);
      CC10(SC_CC_CLASH_START, 127); sc_engine_render(&e, out, SC_BLOCK);
      CC10(SC_CC_CLASH_ABORT, 127); sc_engine_render(&e, out, SC_BLOCK);
      CHECK("engine: ABORT opens the bands, the HPF stays", e.pre.kill == 0 && e.pre.hpf.step == 5);
      CC10(SC_CC_ISO_TOPS, 127); CC10(SC_CC_CLASH_START, 127); sc_engine_render(&e, out, SC_BLOCK);
      play_until(&e, SC_CLASH_JUDGE, out); sc_engine_render(&e, out, SC_BLOCK);
      CHECK("engine: JUDGE opens the bands", e.clash.state == SC_CLASH_JUDGE && e.pre.kill == 0);
      CC10(SC_CC_ISO_SUB, 127); sc_engine_render(&e, out, SC_BLOCK);
      sc_engine_panic(&e);
      CHECK("engine: panic opens the bands and sets the HPF Flat", e.pre.kill == 0 && e.pre.hpf.step == 0);
      for (int b = 0; b < 4000 && e.hold; b++) sc_engine_render(&e, out, SC_BLOCK);
      sc_engine_render(&e, out, SC_BLOCK);
      CHECK("engine: the master reopens with the preamp at rest", sc_preamp_idle(&e.pre) && e.bus.post_clips == 0);
      #undef CC10
    }
    { static sc_bus b; int16_t lvl = 20000, out[SC_BLOCK];
      sc_bus_init(&b); sc_bus_add(&b, loud, &lvl, SC_Q15_ONE);
      sc_bus_render(&b, out, SC_BLOCK); sc_bus_meter_out(&b, out, SC_BLOCK);
      CHECK("bus meters: pre sees the sum into the clip, post the block out", out[0] == 19999 && sc_meter_peak(&b.pre) == 19999 && sc_meter_peak(&b.post) == 19999);
      int16_t d = 32000; uint32_t c = 0; sc_add_sat(&d, 2000, &c); sc_add_sat(&d, 100, &c);
      CHECK("tail accounting: saturating adds after the clip are counted", c == 2 && d == 32767); }
}

// ---- Stage B1: the Space Echo (echo.h: Bass Something 2's Space Something 201, ported)
static int16_t ec_in[44100 * 4], ec_out[44100 * 4];
static float fx_buf[SC_FX_FLOATS]; static int16_t rv_pre[SC_RV_PRE_N];   // stand in for the float FX pool
static void ec_run(sc_echo *e, const int16_t *in, int16_t *out, uint32_t n)
{
    for (uint32_t i = 0; i < n; i += SC_BLOCK) sc_echo_process(e, in + i, out + i, n - i < SC_BLOCK ? n - i : SC_BLOCK);
}
static void ec_sine(int16_t *x, uint32_t n, double f, double amp, uint32_t t0)
{
    for (uint32_t i = 0; i < n; i++) x[i] = (int16_t)lrint(amp * sin(2.0 * 3.14159265358979323846 * f * (double)(t0 + i) / 44100.0));
}
static double ec_d2_ratio(const int16_t *y, uint32_t n)   // max |2nd difference| / peak: a pure tone's is (2 pi f / fs)^2
{
    int32_t pk = 1, d2 = 0;
    for (uint32_t i = 2; i < n; i++) {
        int32_t a = y[i] < 0 ? -y[i] : y[i], d = y[i] - 2 * y[i - 1] + y[i - 2]; d = d < 0 ? -d : d;
        if (a > pk) pk = a; if (d > d2) d2 = d;
    }
    return (double)d2 / pk;
}
static uint32_t ec_peak_near(const int16_t *y, uint32_t from, uint32_t to)
{
    uint32_t at = from; int32_t best = -1;
    for (uint32_t i = from; i < to; i++) { int32_t a = y[i] < 0 ? -y[i] : y[i]; if (a > best) { best = a; at = i; } }
    return at;
}
static int32_t ec_absmax(const int16_t *y, uint32_t from, uint32_t to)
{
    int32_t m = 0; for (uint32_t i = from; i < to; i++) { int32_t a = y[i] < 0 ? -y[i] : y[i]; if (a > m) m = a; }
    return m;
}
static double ec_rms(const int16_t *y, uint32_t from, uint32_t to)
{
    double s = 0; for (uint32_t i = from; i < to; i++) s += (double)y[i] * y[i];
    return sqrt(s / (double)(to - from));
}
static void ec_fresh(sc_echo *e, uint32_t len)   // a fresh echo, WOW off (an exact motor), the send up
{
    sc_echo_init(e, dub_buf, len, SC_DUB_SEND_BYTES); sc_echo_cc(e, SC_CC_ECHO_DEPTH, 0); sc_echo_set_send(e, SC_Q15_ONE);
}
static void test_echo(void)
{
    static sc_echo e; const uint32_t len = SC_DUB_SEND_BYTES / 2;
    CHECK("echo: refuses an over-cap or under-64 tape; the pool's holds the full range",
          !sc_echo_init(&e, dub_buf, len * 2u, SC_DUB_SEND_BYTES) && !sc_echo_init(&e, dub_buf, 63, SC_DUB_SEND_BYTES)
          && sc_echo_init(&e, dub_buf, len, SC_DUB_SEND_BYTES) && len >= SC_ECHO_MIN_LEN);
    { memset(ec_in, 0, sizeof ec_in); ec_sine(ec_in, 4410, 440, 20000, 0); ec_run(&e, ec_in, ec_out, 4410);
      CHECK("echo: no send: exact zeros and asleep", !ec_absmax(ec_out, 0, 4410) && sc_echo_idle(&e)); }
    // the heads: an impulse, INTENSITY 0 (one repeat each): head 1 at the motor's time, heads 2 and 3 at 1.91 and 2.88
    { int ok = 1; const double ratio[3] = { 1.0, 1.91, 2.88 };
      for (uint32_t h = 0; h < 3u; h++) {
          ec_fresh(&e, len); sc_echo_set_fb(&e, 0); sc_echo_set_heads(&e, (uint8_t)(1u << h));
          memset(ec_in, 0, sizeof ec_in); ec_in[1000] = 16000; ec_run(&e, ec_in, ec_out, 44100);
          const double want = 1000.0 + sc_echo_target(&e) * ratio[h]; const uint32_t at = ec_peak_near(ec_out, 1100, 44100);
          ok &= fabs((double)at - want) <= 4.0 && ec_absmax(ec_out, 0, 1100) == 0;
          if (!h) ok &= fabs(sc_echo_target(&e) - 117.5 * 44.1) < 0.5;
      }
      CHECK("echo: heads 1 : 1.91 : 2.88 of head 1 (117.5 ms at REPEAT RATE 64), to 4 samples", ok); }
    { ec_fresh(&e, len); sc_echo_set_fb(&e, 0); sc_echo_set_sync(&e, SC_ECHO_D8); e.bpm_x100 = 12000;
      memset(ec_in, 0, sizeof ec_in); ec_in[1000] = 16000; ec_run(&e, ec_in, ec_out, 44100);
      const uint32_t at = ec_peak_near(ec_out, 1100, 44100);
      CHECK("echo: synced 1/8 at 120 BPM: 250 ms folded into the motor's range, head 1 at 125 ms",
            fabs(e.sync_ms - 125.0f) < 0.01 && fabs((double)at - (1000.0 + 125.0 * 44.1)) <= 4.0); }
    // past unity (INTENSITY 127, PUSH, three heads) on a full-scale tone: the tape held under the tanh's knee
    { ec_fresh(&e, len); sc_echo_cc(&e, SC_CC_ECHO_FB, 127); sc_echo_set_heads(&e, 7); sc_echo_push(&e, 1);
      ec_sine(ec_in, 44100 * 2, 220, 32000, 0); ec_run(&e, ec_in, ec_out, 44100 * 2);
      int32_t tape = 0; for (uint32_t i = 0; i < len; i++) { int32_t a = dub_buf[i] < 0 ? -dub_buf[i] : dub_buf[i]; if (a > tape) tape = a; }
      printf("   echo: past unity, tape peak %d\n", tape);
      CHECK("echo: past unity the tape stays bounded (<= the tanh's 20000, saturating)", tape <= 20000 && tape > 15000); }
    // REPEAT RATE: the motor's lag bends the pitch, no click
    { ec_fresh(&e, len); sc_echo_set_fb(&e, 0); sc_echo_set_rate(&e, 0);
      ec_sine(ec_in, 44100 * 3, 1000, 8000, 0); ec_run(&e, ec_in, ec_out, 44100);
      const double tone = pow(2.0 * 3.14159265358979323846 * 1000.0 / 44100.0, 2.0), steady = ec_d2_ratio(ec_out + 22050, 22050);
      const float m0 = e.m, to = 60.0f * 44.1f; sc_echo_set_rate(&e, 127); ec_run(&e, ec_in + 44100, ec_out, 44100);
      const double glide = ec_d2_ratio(ec_out, 44100), left = (e.m - to) / (m0 - to);
      printf("   echo: rate glide d2 %.2fx a pure tone's (steady %.2fx), motor %.4f left after 1 s\n", glide / tone, steady / tone, left);
      CHECK("echo: REPEAT RATE glides (pitch bends, up to ~1.5x), no click", steady < tone * 1.2 && glide < tone * 2.6);
      CHECK("echo: the motor follows a 0.33 s first-order lag (4.8% left after 1 s, +-0.5%)", fabs(left - 0.0483) < 0.005); }
    // PUSH and HOLD
    { ec_fresh(&e, len); sc_echo_set_send(&e, 8192); sc_echo_set_fb(&e, 6000);
      ec_sine(ec_in, 44100 * 2, 300, 8000, 0); ec_run(&e, ec_in, ec_out, 22050);
      sc_echo_push(&e, 1); ec_run(&e, ec_in + 22050, ec_out, 441);
      CHECK("echo: PUSH: send to unity", e.send.target == SC_Q15_ONE && sc_ramp_done(&e.send));
      ec_run(&e, ec_in + 22491, ec_out, 6615);
      CHECK("echo: PUSH glides INTENSITY to 1.05 in 150 ms", sc_ramp_done(&e.fb) && sc_ramp_gain(&e.fb) == SC_ECHO_FB_PUSH);
      sc_echo_push(&e, 0); ec_run(&e, ec_in + 29106, ec_out, 8000);
      CHECK("echo: PUSH released: back to the set send and INTENSITY", e.send.target == 8192 && sc_ramp_gain(&e.fb) == 6000); }
    { ec_fresh(&e, len); sc_echo_set_fb(&e, 8000);
      ec_sine(ec_in, 44100 * 3, 300, 8000, 0); ec_run(&e, ec_in, ec_out, 22050);
      sc_echo_hold(&e, 1); ec_run(&e, ec_in + 22050, ec_out, 44100);
      const uint32_t P = (uint32_t)e.d; int exact = 1;
      for (uint32_t k = 0; k < 4000u; k++) { uint32_t a = (e.w + len - 1u - k) % len, b = (a + len - P) % len; exact &= dub_buf[a] == dub_buf[b]; }
      const double r1 = ec_rms(ec_out, 0, 22050), r2 = ec_rms(ec_out, 22050, 44100);
      CHECK("echo: HOLD: the tape loops exactly (period = head 1), the level holds (+-0.5 dB)",
            exact && r1 > 100 && fabs(20.0 * log10(r2 / r1)) < 0.5);
      sc_echo_release(&e); ec_run(&e, ec_in, ec_out, 44100);
      CHECK("echo: release (JUDGE / ABORT): HOLD and PUSH let go, the tail decays on its own", !e.held && !e.push && sc_ramp_gain(&e.hold) == 0); }
    // the RE-201's own spring (REVERB VOLUME), beside the tape: fed the input only
    { ec_fresh(&e, len); sc_echo_attach_spring(&e, fx_buf); sc_echo_cc(&e, SC_CC_ECHO_MODE, 127); sc_echo_cc(&e, SC_CC_ECHO_SPRING, 127);
      memset(ec_in, 0, sizeof ec_in); ec_in[1000] = 16000; ec_run(&e, ec_in, ec_out, 44100);
      const int32_t early = ec_absmax(ec_out, 0, 1000 + 250), first = ec_absmax(ec_out, 1000 + 250, 1000 + 2000);
      const double tail = ec_rms(ec_out, 1000 + 22050, 1000 + 30000);
      printf("   echo spring: first %d, tail rms %.1f at 0.5 s\n", first, tail);
      CHECK("echo spring: nothing before its first spring (~7 ms), then a chirping tail still sounding at 0.5 s",
            !early && first > 50 && tail > 1.0);
      ec_run(&e, ec_in + 44100, ec_out, 44100 * 3); ec_run(&e, ec_in + 44100, ec_out, 44100 * 2);
      CHECK("echo spring: asleep 4 s after its input stops (exact zeros)", sc_echo_spring_idle(&e) && !ec_absmax(ec_out, 44100, 88200));
      sc_echo_attach_spring(&e, 0); }
    // CCs on the one-shot channel
    { sc_echo_init(&e, dub_buf, len, SC_DUB_SEND_BYTES); int ok = !sc_echo_cc(&e, 25, 1) && !sc_echo_cc(&e, 32, 1) && !sc_echo_cc(&e, 81, 1);
      ok &= sc_echo_cc(&e, SC_CC_ECHO_SEND, 127) && e.send_set == 32766 && sc_echo_cc(&e, SC_CC_ECHO_FB, 127) && e.fb_set == SC_ECHO_FB_MAX;
      ok &= sc_echo_cc(&e, SC_CC_ECHO_HEADS, 0x50) && e.heads == 5 && sc_echo_cc(&e, SC_CC_ECHO_RATE, 127) && e.rate == 1.0f;
      ok &= sc_echo_cc(&e, SC_CC_ECHO_SYNC, 0) && e.sync == SC_ECHO_FREE && sc_echo_cc(&e, SC_CC_ECHO_SYNC, 127) && e.sync == SC_ECHO_D2;
      ok &= sc_echo_cc(&e, SC_CC_ECHO_PUSH, 127) && e.push && sc_echo_cc(&e, SC_CC_ECHO_PUSH, 0) && !e.push;
      ok &= sc_echo_cc(&e, SC_CC_ECHO_HOLD, 64) && e.held && sc_echo_cc(&e, SC_CC_ECHO_HOLD, 63) && !e.held;
      ok &= sc_echo_cc(&e, SC_CC_ECHO_VOL, 127) && e.vol == 1.0f && sc_echo_cc(&e, SC_CC_ECHO_INPUT, 127) && fabsf(e.ig - 4.0f) < 1e-4f;
      ok &= sc_echo_cc(&e, SC_CC_ECHO_BASS, 0) && e.bass == 0.0f && sc_echo_cc(&e, SC_CC_ECHO_TREBLE, 127) && e.tone == 127 && e.treble == 1.0f;
      ok &= sc_echo_cc(&e, SC_CC_ECHO_DEPTH, 127) && e.wow == 1.0f && sc_echo_cc(&e, SC_CC_ECHO_SPRING, 127) && e.spring == 1.0f;
      ok &= e.mode == 0 && !e.sp_on && sc_echo_cc(&e, SC_CC_ECHO_MODE, sc_echo_mode_cc(6)) && e.mode == 6 && e.heads == 4 && e.sp_on;
      ok &= sc_echo_cc(&e, SC_CC_ECHO_MODE, 127) && e.mode == 11 && !e.heads && e.sp_on && sc_echo_cc(&e, SC_CC_ECHO_MODE, 0) && e.heads == 1 && !e.sp_on;
      for (uint8_t m = 0; m < SC_ECHO_MODES; m++) { sc_echo_cc(&e, SC_CC_ECHO_MODE, sc_echo_mode_cc(m)); ok &= e.mode == m; }
      ok &= sc_cc_fx(SC_CC_ECHO_MODE) && sc_cc_fx(SC_CC_ECHO_VOL) && sc_cc_fx(SC_CC_ECHO_SPRING) && sc_cc_fx(SC_CC_REVERB_TYPE) && sc_cc_fx(SC_CC_REVERB_K3) && !sc_cc_fx(74) && !sc_cc_fx(11);
      CHECK("echo CCs: 26 send, 27 rate, 28 intensity, 29 heads, 30 PUSH, 31 HOLD, 85 sync, 75-80 VOLUME INPUT BASS TREBLE WOW REVERB, 83 MODE (1-12); FX-gated", ok); }
    // the engine: panic clears the tape; JUDGE and ABORT let the tails ring
    { static sc_midi_router r; static sc_engine en; int16_t out[SC_BLOCK];
      sc_midi_init(&r, 0x07, 0, 0xFFFF);
      sc_engine_init(&en, 44100, 12000, &r.in, 0, dub_buf, len);
      #define CC10(cc, v) sc_midi_ingress(&r, SC_PORT_USB, en.clock.tick, 0xB9, (cc), (v))
      CC10(SC_CC_ECHO_SEND, 127); CC10(SC_CC_ECHO_FB, 80); CC10(SC_CC_ECHO_PUSH, 127); CC10(SC_CC_ECHO_HOLD, 127);
      sc_event on = { 0, SC_EV_NOTE_ON, 0, 0, 57, 127, SC_TRACK_SYNTH }; sc_evq_push(&r.in, &on);
      for (int b = 0; b < 44100 / 32; b++) sc_engine_render(&en, out, SC_BLOCK);
      CC10(SC_CC_CLASH_START, 127); sc_engine_render(&en, out, SC_BLOCK);
      CC10(SC_CC_CLASH_ABORT, 127); sc_engine_render(&en, out, SC_BLOCK);
      int any = 0; for (uint32_t i = 0; i < len; i++) any |= dub_buf[i];
      CHECK("engine: ABORT lets go of PUSH and HOLD; the tape keeps its tail", !en.echo.push && !en.echo.held && any && !en.echo.clearing);
      CC10(SC_CC_ECHO_PUSH, 127); CC10(SC_CC_ECHO_HOLD, 127); CC10(SC_CC_CLASH_START, 127); sc_engine_render(&en, out, SC_BLOCK);
      play_until(&en, SC_CLASH_JUDGE, out); sc_engine_render(&en, out, SC_BLOCK);
      any = 0; for (uint32_t i = 0; i < len; i++) any |= dub_buf[i];
      CHECK("engine: JUDGE lets go of PUSH and HOLD; the tails ring", en.clash.state == SC_CLASH_JUDGE && !en.echo.push && !en.echo.held && any);
      sc_engine_panic(&en);
      CHECK("engine: the panic's hold covers the tape's clear", en.hold >= sc_echo_clear_samples(&en.echo));
      for (int b = 0; b < 4000 && en.hold; b++) sc_engine_render(&en, out, SC_BLOCK);
      for (int b = 0; b < 4; b++) sc_engine_render(&en, out, SC_BLOCK);   // the master's ramp up
      any = 0; for (uint32_t i = 0; i < len; i++) any |= dub_buf[i];
      CHECK("engine: PANIC clears the tape (send and intensity 0, asleep) by the time the master reopens",
            !any && sc_echo_idle(&en.echo) && !en.echo.send_set && sc_ramp_gain(&en.master) == SC_Q15_ONE);
      #undef CC10
    }
}

// ---- Stage B2: the reverb (reverb.h: Bass Something 2's MIX REVERB, ported) and the SPACE macro
static sc_reverb rv;
static void rv_fresh(uint8_t type, uint8_t p0, uint8_t p1, uint8_t p2)
{
    sc_reverb_init(&rv); sc_reverb_attach(&rv, fx_buf + SC_ECHO_SP_FLOATS, rv_pre);
    sc_reverb_set_type(&rv, type); sc_reverb_set(&rv, 0, p0); sc_reverb_set(&rv, 1, p1); sc_reverb_set(&rv, 2, p2);
    sc_reverb_set_send(&rv, SC_Q15_ONE);
}
static void rv_run(const int16_t *in, int16_t *out, uint32_t n)   // the reverb alone (added into zeros)
{
    memset(out, 0, n * sizeof *out);
    for (uint32_t i = 0; i < n; i += SC_BLOCK) sc_reverb_process(&rv, in + i, out + i, n - i < SC_BLOCK ? n - i : SC_BLOCK);
}
static void test_reverb(void)
{
    int16_t io[SC_BLOCK], ref[SC_BLOCK];
    for (uint32_t i = 0; i < SC_BLOCK; i++) io[i] = ref[i] = (int16_t)(i * 97 - 1500);
    sc_reverb_init(&rv); sc_reverb_set_send(&rv, SC_Q15_ONE);
    for (int b = 0; b < 30; b++) sc_reverb_process(&rv, ref, io, SC_BLOCK);
    CHECK("reverb: detached it adds nothing (the echo's return passes bit-exact)", !memcmp(io, ref, sizeof io));
    CHECK("reverb: attached once on its pool lines", sc_reverb_attach(&rv, fx_buf + SC_ECHO_SP_FLOATS, rv_pre)
          && !sc_reverb_attach(&rv, fx_buf + SC_ECHO_SP_FLOATS, rv_pre) && SC_FX_FLOATS * 4u + SC_RV_PRE_N * 2u <= SC_REVERB_BYTES);
    { rv_fresh(SC_RV_ROOM, 64, 64, 64); sc_reverb_set_send(&rv, 0);
      for (uint32_t i = 0; i < SC_BLOCK; i++) io[i] = ref[i];
      for (int b = 0; b < 100; b++) sc_reverb_process(&rv, ref, io, SC_BLOCK);
      CHECK("reverb: no send: asleep, the bus sum bit-exact", !memcmp(io, ref, sizeof io) && sc_reverb_idle(&rv)); }
    // every type: an impulse's tail; HALL longer than ROOM; PLATE's pre-delay; GATED cut
    { const uint32_t N = 44100 * 2; double tail[SC_RV_NTYPE]; int ok = 1;
      memset(ec_in, 0, sizeof ec_in); ec_in[1000] = 16000;
      for (uint8_t t = 0; t < SC_RV_NTYPE; t++) {
          rv_fresh(t, t == SC_RV_GATED ? 0 : 64, 64, 64); rv_run(ec_in, ec_out, N);   // (GATED: LENGTH 60 ms)
          tail[t] = ec_rms(ec_out, 1000 + 13230, 1000 + 26460);   // 0.3 .. 0.6 s after the hit
          ok &= ec_absmax(ec_out, 1000, 1000 + 4410) > 20 && !ec_absmax(ec_out, 0, 1000);
      }
      printf("   reverb: tail rms 0.3-0.6 s: ROOM %.2f PLATE %.2f HALL %.2f CHAMBER %.2f GATED %.3f\n",
             tail[0], tail[1], tail[2], tail[3], tail[4]);
      CHECK("reverb: every type answers a hit (nothing before it)", ok);
      CHECK("reverb: HALL rings longer than ROOM; GATED's tail is cut (>40 dB under the hall)",
            tail[SC_RV_HALL] > 3.0 * tail[SC_RV_ROOM] && tail[SC_RV_GATED] * 100.0 < tail[SC_RV_HALL]);
      rv_fresh(SC_RV_PLATE, 64, 64, 127); rv_run(ec_in, ec_out, N);
      CHECK("reverb: PLATE's PRE-DELAY 127 (100 ms): exact zeros for 95 ms, then its tail",
            !ec_absmax(ec_out, 0, 1000 + 4190) && ec_absmax(ec_out, 1000 + 4410, 1000 + 8820) > 20); }
    // bounded: HALL at DECAY 127 (~12 s) on a full-scale tone; then asleep twice its time after
    { rv_fresh(SC_RV_HALL, 127, 127, 64); ec_sine(ec_in, 44100 * 2, 150, 32000, 0); rv_run(ec_in, ec_out, 44100 * 2);
      float bmax = 0; int fin = 1; for (uint32_t i = 0; i < SC_RV_BUF; i++) { fin &= isfinite(rv.buf[i]); bmax = fmaxf(bmax, fabsf(rv.buf[i])); }
      printf("   reverb: HALL 127 on a full-scale tone: line peak %.0f (int16 x 64), out peak %d\n", bmax, ec_absmax(ec_out, 0, 44100 * 2));
      CHECK("reverb: a long HALL on a full-scale tone stays bounded (finite, lines under 16x full scale)", fin && bmax < 16.0f * 32768.0f * 64.0f);
      rv_fresh(SC_RV_ROOM, 64, 64, 64); memset(ec_in, 0, sizeof ec_in); ec_in[0] = 30000; rv_run(ec_in, ec_out, 64);
      const uint32_t need = rv.idle_n; uint32_t at = 0; int16_t blk[SC_BLOCK];
      for (; at < 44100u * 10 && !sc_reverb_idle(&rv); at += SC_BLOCK) rv_run(ec_in + 100, blk, SC_BLOCK);
      rv_run(ec_in + 100, blk, SC_BLOCK); int z = !ec_absmax(blk, 0, SC_BLOCK);
      CHECK("reverb: asleep (exact zeros) twice its time after its input stops", z && at + 64 >= need && at <= need + SC_BLOCK);
      rv_fresh(SC_RV_HALL, 64, 64, 64); ec_sine(ec_in, 8820, 440, 12000, 0); rv_run(ec_in, ec_out, 8820);
      sc_reverb_set_type(&rv, SC_RV_GATED); memset(ec_in, 0, 64 * sizeof *ec_in); rv_run(ec_in, blk, SC_BLOCK);
      int clr = 1; for (uint32_t i = 0; i < SC_RV_BUF; i++) clr &= rv.buf[i] == 0.0f;
      CHECK("reverb: a new TYPE lays its lines out cleared (in the FX job)", clr && rv.type == SC_RV_GATED); }
    // SPRING: a second RE-201 tank on the reverb's own lines, apart from the Space Echo's
    { static sc_echo ee; memset(ec_in, 0, sizeof ec_in); ec_in[1000] = 16000;
      sc_echo_init(&ee, dub_buf, SC_DUB_SEND_BYTES / 2, SC_DUB_SEND_BYTES); sc_echo_attach_spring(&ee, fx_buf);
      sc_echo_cc(&ee, SC_CC_ECHO_MODE, 127); sc_echo_cc(&ee, SC_CC_ECHO_SPRING, 64); sc_echo_set_send(&ee, SC_Q15_ONE);
      ec_run(&ee, ec_in, ec_out, 22050); static int16_t eref[22050]; memcpy(eref, ec_out, sizeof eref);
      rv_fresh(SC_RV_SPRING, 64, 64, 64); rv_run(ec_in, ec_out, 22050);
      const double re = ec_rms(eref, 1000, 22050), rr = ec_rms(ec_out, 1000, 22050);
      const int early = ec_absmax(ec_out, 0, 1000 + 250), first = ec_absmax(ec_out, 1000 + 250, 1000 + 2000);
      const int at_e = (int)ec_peak_near(eref, 1000, 22050), at_r = (int)ec_peak_near(ec_out, 1000, 22050);
      int same;
      CHECK("reverb SPRING: at 64 it is the Space Echo's spring at REVERB VOLUME 64 (one engine, two tanks: level +-0.5 dB, same arrivals)",
            fabs(20.0 * log10(rr / re)) < 0.5 && (at_e > at_r ? at_e - at_r : at_r - at_e) <= 2 && !early && first > 50 && rv.tank.l == rv.buf);
      sc_echo_init(&ee, dub_buf, SC_DUB_SEND_BYTES / 2, SC_DUB_SEND_BYTES); sc_echo_attach_spring(&ee, fx_buf);
      sc_echo_cc(&ee, SC_CC_ECHO_MODE, 127); sc_echo_cc(&ee, SC_CC_ECHO_SPRING, 64); sc_echo_set_send(&ee, SC_Q15_ONE);
      rv_fresh(SC_RV_SPRING, 127, 20, 127);
      ec_run(&ee, ec_in, ec_out, 22050); same = !memcmp(eref, ec_out, sizeof eref);
      CHECK("reverb SPRING: its K1-K3 leave the Space Echo's spring as it was", same && ee.sp.a == SC_TANK_A && ee.sp.g == SC_TANK_G);
      double t[2]; for (int k = 0; k < 2; k++) {
          rv_fresh(SC_RV_SPRING, k ? 127 : 0, 64, 64); rv_run(ec_in, ec_out, 44100 * 2); t[k] = ec_rms(ec_out, 44100, 44100 * 2); }
      printf("   reverb SPRING: tail rms 1-2 s: DECAY 0 %.3f, DECAY 127 %.2f\n", t[0], t[1]);
      CHECK("reverb SPRING: DECAY 127 rings far longer than DECAY 0", t[1] > 20.0 * t[0] + 0.5);
      rv_fresh(SC_RV_SPRING, 127, 127, 0); ec_sine(ec_in, 44100 * 2, 900, 32000, 0); rv_run(ec_in, ec_out, 44100 * 2);
      const double loud = ec_rms(ec_out, 44100, 88200); memset(ec_in, 0, sizeof ec_in); rv_run(ec_in, ec_out, 44100 * 3);
      const double left = ec_rms(ec_out, 44100 * 2, 44100 * 3);
      printf("   reverb SPRING: DECAY 127 on full scale: %.0f rms, %.1f rms 2 s after\n", loud, left);
      CHECK("reverb SPRING: DECAY 127 on a full-scale tone stays stable (the tail dies away)", left < loud * 0.3); }
    // LEVEL, THROW, KILL TAIL
    { memset(ec_in, 0, sizeof ec_in); ec_in[1000] = 16000;
      rv_fresh(SC_RV_HALL, 64, 64, 64); rv_run(ec_in, ec_out, 44100); const double a = ec_rms(ec_out, 1000, 44100);
      rv_fresh(SC_RV_HALL, 64, 64, 64); sc_reverb_cc(&rv, SC_CC_REVERB_LEVEL, 127); rv_run(ec_in, ec_out, 44100);
      const double b = ec_rms(ec_out, 1000, 44100);
      CHECK("reverb LEVEL (CC 84): 127 is +6 dB on 64 (+-0.2 dB)", fabs(20.0 * log10(b / a) - 20.0 * log10(127.0 / 64.0)) < 0.2);
      rv_fresh(SC_RV_ROOM, 64, 64, 64); sc_reverb_set_send(&rv, 8192); sc_reverb_cc(&rv, SC_CC_REVERB_THROW, 127);
      int ok = rv.send.target == SC_Q15_ONE; sc_reverb_set_send(&rv, 4096); ok &= rv.send.target == SC_Q15_ONE;
      sc_reverb_cc(&rv, SC_CC_REVERB_THROW, 0); ok &= rv.send.target == 4096 && !rv.thrown;
      sc_reverb_cc(&rv, SC_CC_REVERB_THROW, 127); sc_reverb_release(&rv); ok &= !rv.thrown && rv.send.target == 4096;
      CHECK("reverb THROW (CC 12): the send to unity while held (the set send kept), back on release and on JUDGE / ABORT", ok);
      rv_fresh(SC_RV_HALL, 100, 64, 64); ec_sine(ec_in, 22050, 440, 12000, 0); rv_run(ec_in, ec_out, 22050);
      int16_t blk[SC_BLOCK * 16]; memset(ec_in, 0, 4096 * sizeof *ec_in);
      sc_reverb_cc(&rv, SC_CC_REVERB_KILL, 127); rv_run(ec_in, blk, SC_BLOCK * 16);
      int32_t jump = 0; for (uint32_t i = 1; i < SC_BLOCK * 16; i++) { int32_t d = blk[i] - blk[i - 1]; d = d < 0 ? -d : d; if (d > jump) jump = d; }
      int clr = !rv.killing; for (uint32_t i = 0; i < SC_RV_BUF; i++) clr &= rv.buf[i] == 0.0f;
      const int32_t before = ec_absmax(ec_out, 22050 - 2000, 22050), after = ec_absmax(blk, SC_RV_RAMP + SC_BLOCK, SC_BLOCK * 16);
      printf("   reverb KILL TAIL: tail peak %d before, %d after the fade, largest step %d\n", before, after, jump);
      CHECK("reverb KILL TAIL (CC 13): faded out in 10 ms (no click), the lines cleared, the output open again",
            clr && !after && before > 50 && jump < before && rv.out.target == SC_Q15_ONE);
      ok = sc_cc_fx(SC_CC_REVERB_LEVEL) && sc_cc_fx(SC_CC_REVERB_THROW) && sc_cc_fx(SC_CC_REVERB_KILL) && !sc_cc_fx(11);
      CHECK("reverb CCs 84 LEVEL, 12 THROW, 13 KILL TAIL: FX-gated", ok); }
    // CCs and the SPACE macro
    { static sc_midi_router r; static sc_engine en;
      sc_midi_init(&r, 0x07, 0, 0xFFFF);
      sc_engine_init(&en, 44100, 12000, &r.in, 0, dub_buf, SC_DUB_SEND_BYTES / 2);
      int ok = sc_engine_attach_reverb(&en, fx_buf, rv_pre) && !sc_engine_attach_reverb(&en, fx_buf, rv_pre) && en.echo.sp.l == fx_buf;
      ok &= !sc_reverb_cc(&en.reverb, 86, 1) && !sc_reverb_cc(&en.reverb, 88, 1) && !sc_reverb_cc(&en.reverb, 85, 1);
      ok &= sc_reverb_cc(&en.reverb, SC_CC_REVERB_SEND, 127) && en.reverb.send_set == 32766;
      ok &= sc_reverb_cc(&en.reverb, SC_CC_REVERB_DECAY, 100) && en.reverb.par[0] == 100 && sc_reverb_cc(&en.reverb, SC_CC_REVERB_TONE, 10) && en.reverb.par[1] == 10;
      ok &= sc_reverb_cc(&en.reverb, SC_CC_REVERB_K3, 99) && en.reverb.par[2] == 99;
      ok &= sc_reverb_cc(&en.reverb, SC_CC_REVERB_TYPE, 127) && en.reverb.sel == SC_RV_SPRING && sc_reverb_cc(&en.reverb, SC_CC_REVERB_TYPE, 100) && en.reverb.sel == SC_RV_GATED && sc_reverb_cc(&en.reverb, SC_CC_REVERB_TYPE, 26) && en.reverb.sel == SC_RV_PLATE;
      ok &= sc_reverb_cc(&en.reverb, SC_CC_REVERB_TYPE, 0) && en.reverb.sel == SC_RV_ROOM;
      CHECK("reverb CCs: 87 send, 89 DECAY, 90 TONE, 82 the third, 81 TYPE (ROOM .. GATED, SPRING); 85, 86, 88 not its; attached once", ok);
      int16_t out[SC_BLOCK];
      #define CC10(cc, v) sc_midi_ingress(&r, SC_PORT_USB, en.clock.tick, 0xB9, (cc), (v))
      CC10(SC_CC_SPACE, 127); sc_engine_render(&en, out, SC_BLOCK);   // over the knobs as set: send 127, DECAY 100
      ok = en.reverb.send_set == SC_Q15_ONE && en.reverb.par[0] == 127 && en.echo.tone == 33 && en.echo.treble < 0.5f
           && en.reverb.level == 48 && en.echo.fb_set == SC_ECHO_FB_SPACE;
      CC10(SC_CC_SPACE, 0); sc_engine_render(&en, out, SC_BLOCK);
      ok &= en.reverb.send_set == 32766 && en.reverb.par[0] == 100 && en.echo.tone == 64 && en.reverb.level == 64 && en.echo.fb_set == SC_ECHO_FB_MAX / 2;
      CC10(SC_CC_SPACE, 64); CC10(SC_CC_REVERB_SEND, 0); CC10(SC_CC_REVERB_DECAY, 0); sc_engine_render(&en, out, SC_BLOCK);
      ok &= en.reverb.send_set == SC_Q15_ONE * 64 / 127 && en.reverb.par[0] == 64;   // a knob turned after: SPACE stays on top
      CC10(SC_CC_ECHO_FB, 127); CC10(SC_CC_SPACE, 127); sc_engine_render(&en, out, SC_BLOCK);
      ok &= en.echo.fb_set == SC_ECHO_FB_MAX;                                       // a knob past SPACE's top: kept
      CC10(SC_CC_ECHO_FB, 64); CC10(SC_CC_SPACE, 0); sc_engine_render(&en, out, SC_BLOCK);
      CC10(SC_CC_EXT_LEVEL, 64); sc_engine_render(&en, out, SC_BLOCK); int xl = en.ext.target == 64 * 258;
      CC10(SC_CC_EXT_LEVEL, 127); sc_engine_render(&en, out, SC_BLOCK); xl &= en.ext.target == SC_Q15_ONE && sc_cc_fx(SC_CC_EXT_LEVEL);
      { static sc_echo ew; double r[3]; const uint8_t fv[3] = {0, 64, 127};
        memset(ec_in, 0, sizeof ec_in); ec_in[100] = 16000;
        for (int k = 0; k < 3; k++) {
            sc_echo_init(&ew, dub_buf, SC_DUB_SEND_BYTES / 2, SC_DUB_SEND_BYTES); sc_echo_set_send(&ew, SC_Q15_ONE);
            sc_echo_cc(&ew, SC_CC_ECHO_FB, 90); sc_echo_cc(&ew, SC_CC_ECHO_FEEDBACK, fv[k]);
            ec_run(&ew, ec_in, ec_out, 44100 * 2); r[k] = ec_rms(ec_out, 44100, 88200); }
        sc_echo_cc(&ew, SC_CC_ECHO_WOW_AMT, 0); int wb = ew.ww == 0.0f && ew.wf == 1.0f;     // apart: WOW leaves FLUTTER alone
        sc_echo_cc(&ew, SC_CC_ECHO_FLUT_AMT, 128); wb &= ew.ww == 0.0f && ew.wf == 0.0f;    // (128 & 127: 0)
        sc_echo_cc(&ew, SC_CC_ECHO_WOW_AMT, 64); sc_echo_cc(&ew, SC_CC_ECHO_FLUT_AMT, 127); wb &= ew.ww == 1.0f && ew.wf > 1.98f;
        { double bpr[3]; for (int k = 0; k < 3; k++) {   // the send band-pass: off bit for bit; at Q 8 round 2 kHz a 150 Hz tone cut
              rv_fresh(SC_RV_ROOM, 64, 64, 64); ec_sine(ec_in, 22050, 150, 12000, 0);
              if (k) { sc_reverb_cc(&rv, SC_CC_REVERB_BPF, 108); sc_reverb_cc(&rv, SC_CC_REVERB_BPQ, k == 1 ? 127 : 0); }
              rv_run(ec_in, ec_out, 22050); bpr[k] = ec_rms(ec_out, 11025, 22050); }
          printf("   reverb send band-pass: 150 Hz tone into ROOM, wet rms off %.1f, Q 8 at 4 kHz %.2f, back off %.1f\n", bpr[0], bpr[1], bpr[2]);
          CHECK("send band-pass (CC 59-62): Q 0 off (as before, bit for bit), Q 8 far from its centre cuts the send > 20 dB, FX-gated",
                bpr[2] == bpr[0] && bpr[1] < bpr[0] * 0.1 && sc_cc_fx(SC_CC_ECHO_BPQ) && sc_cc_fx(SC_CC_REVERB_BPF)); }
        printf("   echo FEEDBACK 0 / 64 / 127 at INTENSITY 90: tail rms 1-2 s %.1f / %.1f / %.1f\n", r[0], r[1], r[2]);
        CHECK("echo FEEDBACK (CC 8) scales the loop (0 dies sooner, 127 longer), WOW (CC 58) and FLUTTER (CC 57) apart, 64 x 1, all FX-gated",
              r[0] < r[1] && r[1] < r[2] && wb && sc_cc_fx(SC_CC_ECHO_FEEDBACK) && sc_cc_fx(SC_CC_ECHO_WOW_AMT) && sc_cc_fx(SC_CC_ECHO_FLUT_AMT)); }
      { static sc_preamp pq; static int16_t qb[8192], qr[8192]; double eq[3]; const uint8_t lv[3] = {127, 0, 64}; uint32_t cl = 0;
        sc_preamp_init(&pq); ec_sine(qr, 8192, 1000, 8000, 0);
        for (int k = 0; k < 3; k++) {          // a 1 kHz tone (MIDS) through the isolator, its MIDS level at +6 dB, off, 0 dB
            sc_preamp_cc(&pq, SC_CC_ISO_LVL + SC_ISO_MIDS, lv[k]);
            for (int j = 0; j < 8192; j += SC_BLOCK) { memcpy(qb + j, qr + j, SC_BLOCK * 2); sc_preamp_iso_dry(&pq, qb + j, SC_BLOCK, &cl); }
            eq[k] = ec_rms(qb, 4096, 8192) / ec_rms(qr, 4096, 8192); }
        memcpy(qb, qr, sizeof qb); sc_preamp_iso_dry(&pq, qb, SC_BLOCK, &cl);
        printf("   EQ LEVELS: MIDS +6 dB %.2f dB, off %.1f dB, back to 0 dB %.2f dB\n", 20 * log10(eq[0]), 20 * log10(eq[1] + 1e-9), 20 * log10(eq[2]));
        CHECK("EQ LEVELS (CC 54-57): a band +6 dB, off (> 30 dB down), back at 0 dB the block untouched (bit for bit), FX-gated",
              fabs(20 * log10(eq[0]) - 6.0) < 0.6 && eq[1] < 0.03 && !memcmp(qb, qr, SC_BLOCK * 2) && !pq.iso_on && sc_cc_fx(SC_CC_ISO_LVL)); }
      { static sc_phaser ph; static int32_t pa[2][4096]; int32_t pb[4096];   // phaser FEEDBACK: 0 bit for bit, more sharpens the notches
        for (int k = 0; k < 2; k++) {
            sc_phaser_init(&ph, 44100); sc_phaser_set_depth(&ph, 127); sc_phaser_set_fb(&ph, k ? 127 : 0);
            for (int j = 0; j < 4096; j++) pa[k][j] = (int32_t)(8000.0 * sin(j * 0.37) + 5000.0 * sin(j * 0.011));
            for (int j = 0; j < 4096; j += 32) sc_phaser_process(&ph, pa[k] + j, 32); }
        sc_phaser_init(&ph, 44100); sc_phaser_set_depth(&ph, 127);
        for (int j = 0; j < 4096; j++) pb[j] = (int32_t)(8000.0 * sin(j * 0.37) + 5000.0 * sin(j * 0.011));
        for (int j = 0; j < 4096; j += 32) sc_phaser_process(&ph, pb + j, 32);
        int same0 = !memcmp(pb, pa[0], sizeof pb), diff = memcmp(pa[0], pa[1], sizeof pb) != 0, big = 0;
        for (int j = 0; j < 4096; j++) big |= pa[1][j] > 200000 || pa[1][j] < -200000;
        CHECK("phaser FEEDBACK (CC 52): 0 as before (bit for bit), 127 changes the sound and stays bounded", same0 && diff && !big && sc_cc_fx(SC_CC_PHASER_FB)); }
      { rv_fresh(SC_RV_ROOM, 64, 64, 64); memset(ec_in, 0, sizeof ec_in); ec_in[1000] = 16000; rv_run(ec_in, ec_out, 8000);
        const int32_t now = ec_absmax(ec_out, 1000, 1000 + 1500);
        rv_fresh(SC_RV_ROOM, 64, 64, 64); sc_reverb_cc(&rv, SC_CC_REVERB_K4, 127); rv_run(ec_in, ec_out, 8000);
        const int32_t pre = ec_absmax(ec_out, 1000, 1000 + 1500);
        CHECK("reverb K4 (CC 63): ROOM's PRE-DELAY at 127 holds the room back (~100 ms)", now > 20 && pre < now / 10); }
      { static sc_echo es; double sr[2]; memset(ec_in, 0, sizeof ec_in); ec_sine(ec_in, 22050, 300, 30000, 0);
        for (int k = 0; k < 2; k++) {
            sc_echo_init(&es, dub_buf, SC_DUB_SEND_BYTES / 2, SC_DUB_SEND_BYTES); sc_echo_set_send(&es, SC_Q15_ONE);
            sc_echo_cc(&es, SC_CC_ECHO_INPUT, 127); sc_echo_cc(&es, SC_CC_ECHO_SAT, k ? 0 : 64);
            ec_run(&es, ec_in, ec_out, 22050); sr[k] = ec_rms(ec_out, 11025, 22050); }
        printf("   echo SATURATION 64 / 0 on a hot input: wet rms %.0f / %.0f\n", sr[0], sr[1]);
        CHECK("echo SATURATION (CC 49): a lower knee squashes a hot tape harder; MULTI-HEAD / SPRING CCs FX-gated",
              sr[1] < sr[0] * 0.8 && sc_cc_fx(SC_CC_ECHO_MULTI) && sc_cc_fx(SC_CC_ECHO_SP_DECAY)); }
      CHECK("EXT LEVEL (CC 9): the external sources' level, 127 unity (bit for bit), FX-gated", xl);
      CC10(SC_CC_INT_LEVEL, 64); sc_engine_render(&en, out, SC_BLOCK); int il = en.intl.target == 64 * 258;
      CC10(SC_CC_INT_LEVEL, 127); sc_engine_render(&en, out, SC_BLOCK); il &= en.intl.target == SC_Q15_ONE && sc_cc_fx(SC_CC_INT_LEVEL);
      CHECK("SYNTH LEVEL (CC 53): the internal stream's level, 127 unity (bit for bit), FX-gated", il);
      CHECK("SPACE (CC 86): more on top of the knobs (send, DECAY, INTENSITY to its top), TREBLE darker, LEVEL eased; 0: the knobs", ok);
      // the engine: parallel sends; nothing is quiet while either rings; JUDGE / ABORT ring, PANIC clears
      sc_engine_init(&en, 44100, 12000, &r.in, 0, dub_buf, SC_DUB_SEND_BYTES / 2); sc_engine_attach_reverb(&en, fx_buf, rv_pre);
      CC10(SC_CC_ECHO_SEND, 127); CC10(SC_CC_ECHO_FB, 60); CC10(SC_CC_SPACE, 96);
      sc_event on = { 0, SC_EV_NOTE_ON, 0, 0, 57, 127, SC_TRACK_SYNTH }; sc_evq_push(&r.in, &on);
      for (int b = 0; b < 44100 / 2 / 32; b++) sc_engine_render(&en, out, SC_BLOCK);
      sc_event off = { en.clock.tick, SC_EV_NOTE_OFF, 0, 0, 57, 0, SC_TRACK_SYNTH }; sc_evq_push(&r.in, &off);
      int early = 0, rang = 0; uint32_t b = 0;
      for (; b < 44100 * 20 / 32 && !sc_engine_quiet(&en); b++) {
          sc_engine_render(&en, out, SC_BLOCK);
          rang += !sc_reverb_silent(&en.reverb);
          early |= sc_engine_quiet(&en) && (!sc_echo_silent(&en.echo) || !sc_reverb_silent(&en.reverb));
      }
      printf("   engine: reverb rang %.2f s after the note, quiet at %.2f s\n", rang * 32 / 44100.0, b * 32 / 44100.0);
      CHECK("engine: quiet only once the echo and the reverb are both silent", rang > 0 && !early && sc_engine_quiet(&en));
      sc_evq_push(&r.in, &on);
      for (int k = 0; k < 44100 / 32; k++) sc_engine_render(&en, out, SC_BLOCK);
      CC10(SC_CC_CLASH_START, 127); sc_engine_render(&en, out, SC_BLOCK);
      CC10(SC_CC_CLASH_ABORT, 127); for (int k = 0; k < 8; k++) sc_engine_render(&en, out, SC_BLOCK);
      int any = 0; for (uint32_t i = 0; i < SC_RV_BUF; i++) any |= en.reverb.buf[i] != 0.0f;
      CHECK("engine: ABORT: the reverb's tail rings (awake, not cleared)", any && !sc_reverb_silent(&en.reverb));
      CC10(SC_CC_CLASH_START, 127); sc_engine_render(&en, out, SC_BLOCK);
      play_until(&en, SC_CLASH_JUDGE, out); for (int k = 0; k < 8; k++) sc_engine_render(&en, out, SC_BLOCK);
      any = 0; for (uint32_t i = 0; i < SC_RV_BUF; i++) any |= en.reverb.buf[i] != 0.0f;
      CHECK("engine: JUDGE: the reverb's tail rings", en.clash.state == SC_CLASH_JUDGE && any && !sc_reverb_silent(&en.reverb));
      sc_engine_panic(&en);
      any = 0; for (uint32_t i = 0; i < SC_FX_FLOATS; i++) any |= fx_buf[i] != 0.0f;
      for (uint32_t i = 0; i < SC_RV_PRE_N; i++) any |= rv_pre[i];
      CHECK("engine: PANIC clears the reverb at once (send 0, asleep)", !any && sc_reverb_idle(&en.reverb) && !en.reverb.send_set);
      for (int k = 0; k < 4000 && en.hold; k++) sc_engine_render(&en, out, SC_BLOCK);
      for (int k = 0; k < 4; k++) sc_engine_render(&en, out, SC_BLOCK);
      int o = 0; for (uint32_t i = 0; i < SC_BLOCK; i++) o |= out[i];
      CHECK("engine: after PANIC the master reopens on silence, the reverb still asleep", !o && sc_reverb_idle(&en.reverb) && sc_ramp_gain(&en.master) == SC_Q15_ONE);
      #undef CC10
    }
}

// ---- Stage B3: meter conventions and the CLIP readout (ui/meter.h)
static void test_ride(void)   // the NPC's ride: 3 s red (flicker counted at half drain) -> fire, caps 40, 28, 16, 16
{
    sc_ride r; uint32_t t = 1000, k; int fired = 0;
    sc_ride_reset(&r, t);
    for (k = 0; k < 29; k++) fired |= sc_ride_poll(&r, 1, t += 100);
    CHECK("ride: 2.9 s red: not yet", !fired && r.red_ms == 2900u);
    CHECK("ride: at 3 s red it fires, aims 80 %, the count restarts", sc_ride_poll(&r, 1, t += 100) && sc_ride_pct(&r) == 80u && !r.red_ms);
    for (k = 0; k < 40; k++) fired |= sc_ride_poll(&r, (int)(k & 1u), t += 100);   // red half the time: +100, -50
    CHECK("ride: a red/amber flicker builds slowly (2 s in 4 s: 1.05 s)", !fired && r.red_ms == 1050u);
    for (k = 0; k < 40; k++) sc_ride_poll(&r, 0, t += 100);
    CHECK("ride: green drains it to 0", r.red_ms == 0u);
    CHECK("ride: a stall counts half a second at most", !sc_ride_poll(&r, 1, t += 60000u) && r.red_ms == 500u);
    for (k = 0; k < 25; k++) fired |= sc_ride_poll(&r, 1, t += 100);
    CHECK("ride: the second ride aims lower (60 %)", fired && r.n == 2u && sc_ride_pct(&r) == 60u);
    r.n = 3; CHECK("ride: the third 45 %", sc_ride_pct(&r) == 45u);
    r.n = 9; CHECK("ride: never below 45 %", sc_ride_pct(&r) == 45u);
    // the loop's peak: unity near INTENS 90 on one head (FEEDBACK 64); heads sum; the presets' old and new
    CHECK("echo loop: one head at INTENS 90, FEEDBACK 64: ~99 %", sc_echo_loop_pct(90, 1, 64, 0) == 99u);
    CHECK("echo loop: ARK-201's old 58 / 56 / 72 on three heads ~180 %; its new 43 (SPACE 8's lift) / 48 / 24 ~85 %",
          sc_echo_loop_pct(58, 3, 56, 72) >= 175u && sc_echo_loop_pct(43, 3, 48, 24) <= 86u);
    CHECK("echo loop: PROF-VOX's old (SPACE 32: 58) / 52 / 64 on two heads over unity; its new 52 / 48 / 40 under 85 %",
          sc_echo_loop_pct(58, 2, 52, 64) > 100u && sc_echo_loop_pct(52, 2, 48, 40) <= 85u);
    CHECK("echo loop: the INTENS for 80 % of ARK-201's three heads (48 / 24) is 40, and gives <= 80 %",
          sc_echo_intens_for(80, 3, 48, 24) == 40u && sc_echo_loop_pct(40, 3, 48, 24) <= 80u);
    CHECK("echo loop: one head ignores MULTI-HEAD; no heads counts as one", sc_echo_intens_for(80, 1, 64, 0) == sc_echo_intens_for(80, 1, 64, 127)
          && sc_echo_intens_for(80, 0, 64, 0) == sc_echo_intens_for(80, 1, 64, 0));
    sc_ride_reset(&r, t); CHECK("ride: a new turn starts clean", !r.n && !r.red_ms);
}
static void test_meter(void)
{
    CHECK("meter dB: full scale 0, -1 dB step at 29204, -12 at 8231, floor -48",
          sc_mtr_db(32767) == 0 && sc_mtr_db(40000) == 0 && sc_mtr_db(29204) == -1 && sc_mtr_db(29203) == -2
          && sc_mtr_db(8231) == -12 && sc_mtr_db(8230) == -13 && sc_mtr_db(130) == -48 && sc_mtr_db(0) == SC_MTR_DB_MIN);
    CHECK("meter px: linear in dB over the bar (-12 dBFS at 3/4, the floor at 0)",
          sc_mtr_px(32767, 204) == 204 && sc_mtr_px(8231, 204) == 153 && sc_mtr_px(100, 204) == 0);
    CHECK("meter bands: green < -12 dBFS <= amber < the knee (-1.6 dBFS) <= red",
          sc_mtr_level(SC_MTR_AMBER - 1) == SC_MTR_GREEN && sc_mtr_level(SC_MTR_AMBER) == SC_MTR_AMBER_C
          && sc_mtr_level(SC_MTR_KNEE - 1) == SC_MTR_AMBER_C && sc_mtr_level(SC_MTR_KNEE) == SC_MTR_RED);
    sc_clipmon m; sc_clip_counts c = { 5, 6, 7, 8 }; uint32_t soft = 3;
    sc_clipmon_init(&m, &c, soft);
    int ok = !sc_clipmon_poll(&m, &c, soft, 4000, 2000, 4000, 0, 100, 204) && m.colour == SC_MTR_GREEN && !m.latched;
    ok &= !sc_clipmon_poll(&m, &c, soft, 10000, 5000, 10000, 0, 110, 204) && m.colour == SC_MTR_AMBER_C && m.pre_colour == SC_MTR_AMBER_C;
    ok &= !sc_clipmon_poll(&m, &c, soft, 10000, 5000, 10000, 1, 120, 204) && m.colour == SC_MTR_HOLD;
    CHECK("meter colour: green, amber, HOLD while the echo is frozen (nothing red)", ok);
    soft++; ok = !sc_clipmon_poll(&m, &c, soft, 30000, 20000, 33000, 1, 130, 204) && m.colour == SC_MTR_RED && m.pre_colour == SC_MTR_RED && !m.latched;
    ok &= !sc_clipmon_poll(&m, &c, soft, 10000, 5000, 10000, 0, 140, 204) && m.colour == SC_MTR_AMBER_C;
    CHECK("meter: red while the knee counter moves, not latched (amber again once it stops)", ok && !m.says);
    c.bus++; ok = sc_clipmon_poll(&m, &c, soft, 10000, 5000, 10000, 1, 1000, 204) && m.latched && m.colour == SC_MTR_RED && m.says == 1;
    ok &= !sc_clipmon_poll(&m, &c, soft, 4000, 2000, 4000, 1, 2999, 204) && m.colour == SC_MTR_RED;
    ok &= !sc_clipmon_poll(&m, &c, soft, 4000, 2000, 4000, 0, 3000, 204) && !m.latched && m.colour == SC_MTR_GREEN;
    CHECK("meter: a hard clip latches red 2 s (over HOLD), says CLIP once", ok);
    c.tail++; ok = !sc_clipmon_poll(&m, &c, soft, 4000, 2000, 4000, 0, 3500, 204) && m.latched && m.says == 1;
    c.dry++; ok &= !sc_clipmon_poll(&m, &c, soft, 4000, 2000, 4000, 0, 5999, 204) && m.says == 1;
    c.clamp++; ok &= sc_clipmon_poll(&m, &c, soft, 4000, 2000, 4000, 0, 6000, 204) && m.says == 2 && m.latched;
    ok &= !sc_clipmon_poll(&m, &c, soft, 4000, 2000, 4000, 0, 7999, 204) && m.latched;
    ok &= !sc_clipmon_poll(&m, &c, soft, 4000, 2000, 4000, 0, 8000, 204) && !m.latched;
    CHECK("meter: tail, dry and input clamp latch too; CLIP said at most once per 5 s; the latch runs from the last clip", ok);
    c.bus = 0xFFFFFFFFu; sc_clipmon_poll(&m, &c, soft, 0, 0, 0, 0, 20000, 204); c.bus = 0;
    ok = sc_clipmon_poll(&m, &c, soft, 0, 0, 0, 0, 30000, 204) && m.latched;
    CHECK("meter: a counter wrapping still reads as a clip", ok);
    // the strip's redraw: on a change, at most every 50 ms; turning red at once
    sc_clipmon_init(&m, &c, soft); sc_clipmon_poll(&m, &c, soft, 4000, 2000, 4000, 0, 50000, 204);
    uint32_t sig = sc_clipmon_sig(&m); m.drawn_at = 50000;
    ok = !sc_clipmon_due(&m, sig, 50100);
    sc_clipmon_poll(&m, &c, soft, 5000, 2500, 4000, 0, 50010, 204); ok &= !sc_clipmon_due(&m, sig, 50010) && sc_clipmon_due(&m, sig, 50050);
    c.bus++; sc_clipmon_poll(&m, &c, soft, 5000, 2500, 4000, 0, 50020, 204); ok &= sc_clipmon_due(&m, sig, 50020);
    CHECK("meter strip: redrawn on a change at most every 50 ms; a turn to red at once; unchanged: never", ok);
    // the echo's own saturation (tanh in its loop at INTENSITY 1.1, PUSH) never turns the meter red
    { static sc_midi_router r; static sc_engine en; int16_t out[SC_BLOCK];
      sc_midi_init(&r, 0x07, 0, 0xFFFF);
      sc_engine_init(&en, 44100, 12000, &r.in, 0, dub_buf, SC_DUB_SEND_BYTES / 2);
      #define CC10(cc, v) sc_midi_ingress(&r, SC_PORT_USB, en.clock.tick, 0xB9, (cc), (v))
      CC10(SC_CC_ECHO_SEND, 127); CC10(SC_CC_ECHO_FB, 127); CC10(SC_CC_ECHO_HEADS, 0x70); CC10(SC_CC_ECHO_RATE, 127); CC10(SC_CC_ECHO_PUSH, 127);
      sc_event on = { 0, SC_EV_NOTE_ON, 0, 0, 57, 127, SC_TRACK_SYNTH }; sc_evq_push(&r.in, &on);
      sc_clip_counts k = { en.bus.clips, en.bus.post_clips, en.dry_clips, en.pre.clamps };
      sc_clipmon_init(&m, &k, en.bus.soft); int red = 0;
      for (uint32_t b = 0; b < 44100u * 6 / SC_BLOCK; b++) {
          sc_engine_render(&en, out, SC_BLOCK);
          k = (sc_clip_counts){ en.bus.clips, en.bus.post_clips, en.dry_clips, en.pre.clamps };
          sc_clipmon_poll(&m, &k, en.bus.soft, sc_meter_peak(&en.bus.post), sc_meter_rms(&en.bus.post), sc_meter_peak(&en.bus.pre), en.echo.held, b, 204);
          red |= m.colour == SC_MTR_RED;
      }
      int32_t tape = 0; for (uint32_t i = 0; i < en.echo.len; i++) { int32_t v = dub_buf[i] < 0 ? -dub_buf[i] : dub_buf[i]; if (v > tape) tape = v; }
      printf("   meter: echo tape peak %d, output peak %u, colour %u\n", tape, sc_meter_peak(&en.bus.post), m.colour);
      // INTENSITY 1.1 + PUSH on a held note: the loop's gain past unity held by the tanh (the tape ~0.65 FS and up,
      // ~1.8 dB of compression there), the bus under the knee: amber at most, never red, nothing said
      CHECK("meter: the echo saturating in its loop (tape > 15000, held by its tanh) does not turn the meter red",
            tape > 15000 && !red && !m.says && !en.bus.soft && !en.bus.clips);
      CC10(SC_CC_ECHO_HOLD, 127); for (int b = 0; b < 64; b++) sc_engine_render(&en, out, SC_BLOCK);
      k = (sc_clip_counts){ en.bus.clips, en.bus.post_clips, en.dry_clips, en.pre.clamps };
      sc_clipmon_poll(&m, &k, en.bus.soft, sc_meter_peak(&en.bus.post), sc_meter_rms(&en.bus.post), sc_meter_peak(&en.bus.pre), en.echo.held, 5000, 204);
      CHECK("meter: the echo frozen (HOLD) shows the HOLD colour", en.echo.held && m.colour == SC_MTR_HOLD);
      #undef CC10
    }
}

// ---- Stage B4: the sweep filter (sweep.h)
static int32_t sw_acc[44100];
static double sw_gain_db(sc_sweep *w, double f, uint32_t settle)   // steady gain of a -18 dBFS tone through w
{
    const double a = 4096.0; double ei = 0, eo = 0;
    for (uint32_t i = 0; i < settle + 4410u; i += SC_BLOCK) {
        int32_t in[SC_BLOCK];
        for (uint32_t j = 0; j < SC_BLOCK; j++) in[j] = sw_acc[j] = (int32_t)lrint(a * sin(2.0 * 3.14159265358979323846 * f * (double)(i + j) / 44100.0));
        sc_sweep_process(w, sw_acc, SC_BLOCK);
        if (i >= settle) for (uint32_t j = 0; j < SC_BLOCK; j++) { ei += (double)in[j] * in[j]; eo += (double)sw_acc[j] * sw_acc[j]; }
    }
    return 10.0 * log10(eo / ei);
}
static void test_sweep(void)
{
    static sc_sweep w;
    sc_sweep_init(&w);
    { int ok = 1; for (uint32_t i = 0; i < SC_BLOCK; i++) sw_acc[i] = (int32_t)(i * 997u) - 16000; sc_sweep_process(&w, sw_acc, SC_BLOCK);
      for (uint32_t i = 0; i < SC_BLOCK; i++) ok &= sw_acc[i] == (int32_t)(i * 997u) - 16000;
      CHECK("sweep: off by default, bit-exact (no work)", ok && sc_sweep_idle(&w) && sc_sweep_target(&w) == SC_SWEEP_OFF); }
    // BAND-PASS at the middle setting (1 kHz, Q 1.67): unity at the centre, -16 dB two octaves off; the ends of the range
    sc_sweep_init(&w); sc_sweep_set_mode(&w, SC_SWEEP_BP);
    double c = sw_gain_db(&w, 1000, 4410), up = sw_gain_db(&w, 4000, 2205), dn = sw_gain_db(&w, 250, 2205);
    printf("   sweep BP 1 kHz Q 1.67: %.2f dB at 1 kHz, %.1f at 4 kHz, %.1f at 250 Hz\n", c, up, dn);
    CHECK("sweep BP: unity at the centre (+-0.3 dB), -16 dB two octaves either side (+-1.5)", fabs(c) < 0.3 && fabs(up + 16.0) < 1.5 && fabs(dn + 16.0) < 1.5);
    sc_sweep_set_freq(&w, 0); double f0 = sw_gain_db(&w, 200, 8820);
    sc_sweep_set_freq(&w, 127); double f1 = sw_gain_db(&w, 5000, 8820);
    CHECK("sweep: the centre's range is 200 Hz .. 5 kHz (unity there, +-0.3 dB, after the glide)", fabs(f0) < 0.3 && fabs(f1) < 0.3 && w.g == w.g_to);
    for (int qi = 0; qi < 2; qi++) {           // the -3 dB points: Q 0.7 and Q 4 at 1 kHz
        const double Q = qi ? 4.0 : 0.7;
        sc_sweep_set_freq(&w, 64); sc_sweep_set_q(&w, qi ? 127 : 0);
        (void)sw_gain_db(&w, 1000, 8820);   // the glide lands
        const double fc = atan(w.g / 32768.0) * 44100.0 / 3.14159265358979323846;   // CC 64: ~1015 Hz
        const double fe = fc * (sqrt(1.0 + 1.0 / (4 * Q * Q)) + 1.0 / (2 * Q));
        double e = sw_gain_db(&w, fe, 4410);
        printf("   sweep Q %.1f: %.2f dB at its upper -3 dB point (%.0f Hz)\n", Q, e, fe);
        CHECK(qi ? "sweep: Q 4 at the top of its range (-3 dB at the band edge, +-0.4)" : "sweep: Q 0.7 at the bottom of its range (-3 dB at the band edge, +-0.4)", fabs(e + 3.01) < 0.4);
    }
    sc_sweep_set_q(&w, 64); sc_sweep_set_mode(&w, SC_SWEEP_NOTCH);
    { uint32_t k = 0; while (w.mode != SC_SWEEP_NOTCH || !sc_ramp_done(&w.mix)) { for (uint32_t j = 0; j < SC_BLOCK; j++) sw_acc[j] = 0; sc_sweep_process(&w, sw_acc, SC_BLOCK); k += SC_BLOCK; if (k > 4410u) break; }
      CHECK("sweep: BP -> NOTCH fades out then in (10 ms each), no jump", w.mode == SC_SWEEP_NOTCH && k >= 2u * SC_SWEEP_FADE && k <= 2u * SC_SWEEP_FADE + 2u * SC_BLOCK); }
    const double fcn = atan(w.g / 32768.0) * 44100.0 / 3.14159265358979323846;
    double nc = sw_gain_db(&w, fcn, 4410), no = sw_gain_db(&w, 4000, 2205);
    printf("   sweep NOTCH 1 kHz: %.1f dB at 1 kHz, %.2f at 4 kHz\n", nc, no);
    CHECK("sweep NOTCH: >= 30 dB down at the centre, within 0.5 dB two octaves off", nc < -30.0 && fabs(no) < 0.5);
    // the fades and the glide on a held tone: no click
    { sc_sweep_init(&w); sc_sweep_set_freq(&w, 40);
      int16_t y[44100]; uint32_t n = 0;
      for (uint32_t i = 0; i < 44100u; i += SC_BLOCK) {
          if (i == 4410u) sc_sweep_set_mode(&w, SC_SWEEP_BP);
          if (i == 13230u) sc_sweep_set_freq(&w, 127);   // a jump across the range: glided
          if (i == 26460u) sc_sweep_set_mode(&w, SC_SWEEP_OFF);
          for (uint32_t j = 0; j < SC_BLOCK; j++) sw_acc[j] = (int32_t)lrint(8000.0 * sin(2.0 * 3.14159265358979323846 * 700.0 * (double)(i + j) / 44100.0));
          sc_sweep_process(&w, sw_acc, SC_BLOCK);
          for (uint32_t j = 0; j < SC_BLOCK && n < 44100u; j++) y[n++] = (int16_t)sw_acc[j];
      }
      const double steady = ec_d2_ratio(y, 4000), eng = ec_d2_ratio(y + 4300, 1200), gl = ec_d2_ratio(y + 13100, 4000), rel = ec_d2_ratio(y + 26300, 1200);
      printf("   sweep d2 ratio: steady %.4f, engage %.4f, glide %.4f, release %.4f\n", steady, eng, gl, rel);
      CHECK("sweep: engage, a full-range glide and release on a held tone: no click (d2 within 1.5x of the tone's)",
            eng < steady * 1.5 && gl < steady * 1.5 && rel < steady * 1.5);
      CHECK("sweep: released, it is off again (bypassed, bit-exact)", sc_sweep_idle(&w)); }
    // the engine: CCs, JUDGE / ABORT fade it off, a panic snaps it off
    { static sc_midi_router r; static sc_engine en; int16_t out[SC_BLOCK];
      sc_midi_init(&r, 0x07, 0, 0xFFFF);
      sc_engine_init(&en, 44100, 12000, &r.in, 0, dub_buf, SC_DUB_SEND_BYTES / 2);
      #define CC10(cc, v) sc_midi_ingress(&r, SC_PORT_USB, en.clock.tick, 0xB9, (cc), (v))
      CC10(SC_CC_SWEEP_FREQ, 127); CC10(SC_CC_SWEEP_Q, 0); CC10(SC_CC_SWEEP_MODE, 64); sc_engine_render(&en, out, SC_BLOCK);
      int ok = sc_sweep_target(&en.sweep) == SC_SWEEP_BP && en.sweep.freq == 127 && en.sweep.q == 0;
      CC10(SC_CC_SWEEP_MODE, 127); sc_engine_render(&en, out, SC_BLOCK); ok &= sc_sweep_target(&en.sweep) == SC_SWEEP_NOTCH;
      CC10(SC_CC_SWEEP_MODE, 0); sc_engine_render(&en, out, SC_BLOCK); ok &= sc_sweep_target(&en.sweep) == SC_SWEEP_OFF;
      CHECK("sweep CCs: 14 mode (off / BP / notch), 15 centre, 16 Q", ok);
      for (int b = 0; b < 64; b++) sc_engine_render(&en, out, SC_BLOCK);
      CC10(SC_CC_SWEEP_MODE, 64); CC10(SC_CC_CLASH_START, 127); sc_engine_render(&en, out, SC_BLOCK);
      CC10(SC_CC_CLASH_ABORT, 127); for (int b = 0; b < 64; b++) sc_engine_render(&en, out, SC_BLOCK);
      ok = !en.sweep.on;
      CC10(SC_CC_SWEEP_MODE, 64); CC10(SC_CC_CLASH_START, 127); sc_engine_render(&en, out, SC_BLOCK);
      play_until(&en, SC_CLASH_JUDGE, out); for (int b = 0; b < 64; b++) sc_engine_render(&en, out, SC_BLOCK);
      ok &= en.clash.state == SC_CLASH_JUDGE && !en.sweep.on;
      CC10(SC_CC_SWEEP_MODE, 127); sc_engine_render(&en, out, SC_BLOCK); sc_engine_panic(&en);
      CHECK("sweep: ABORT and JUDGE fade it off; a panic snaps it off", ok && !en.sweep.on && sc_sweep_target(&en.sweep) == SC_SWEEP_OFF);
      #undef CC10
    }
}

// ---- Stage B5: the USB route (usbroute.h)
static void test_usbroute(void)
{
    static sc_usbroute r; int16_t src[256], dry[256]; uint32_t clips = 0;
    sc_usbroute_init(&r); sc_usbroute_block(&r, 256);
    CHECK("usb route: off by default (the platform plays it at 4096, no route)", r.state == SC_USBR_OFF && !r.route && r.play_q12 == 4096u);
    for (int i = 0; i < 256; i++) src[i] = 20000;
    sc_usbroute_want(&r, 1); sc_usbroute_block(&r, 256);
    int ok = r.state == SC_USBR_PLAY_DOWN && !r.route && r.play_q12 == 4096u * 185u / 441u;
    sc_usbroute_block(&r, 256); ok &= r.state == SC_USBR_IN_UP && r.route && r.play_q12 == 0;
    CHECK("usb route on: the platform's playback falls over 441 samples, then the route opens", ok && r.ons == 1);
    for (int i = 0; i < 256; i++) dry[i] = 0;
    sc_usbroute_mix(&r, 0, dry, 256, &clips);          // the render the route opened in: no frames yet
    ok = sc_ramp_gain(&r.in) == 0;
    int16_t g[512]; int jump = 0;
    for (int b = 0; b < 2; b++) {
        for (int i = 0; i < 256; i++) dry[i] = 0;
        sc_usbroute_block(&r, 256); sc_usbroute_mix(&r, src, dry, 256, &clips);
        for (int i = 0; i < 256; i++) g[b * 256 + i] = dry[i];
    }
    for (int i = 1; i < 512; i++) { int d = g[i] - g[i - 1]; if (d < 0) d = -d; if (d > jump) jump = d; }
    ok &= g[0] < 40 && g[440] == 10000 && g[511] == 10000 && jump <= 20000 / 441 + 2 && !clips;
    sc_usbroute_block(&r, 256); ok &= r.state == SC_USBR_ON;
    CHECK("usb route: the engine's input waits for the first frames, rises over 441 samples to -6 dB, no step", ok);
    sc_usbroute_want(&r, 0); sc_usbroute_block(&r, 256); ok = r.state == SC_USBR_IN_DOWN && r.route;
    sc_usbroute_mix(&r, src, dry, 256, &clips); sc_usbroute_mix(&r, src, dry, 256, &clips);
    sc_usbroute_block(&r, 256); ok &= r.state == SC_USBR_PLAY_UP && !r.route && r.play_q12 == 4096u * 256u / 441u;
    sc_usbroute_block(&r, 256); ok &= r.state == SC_USBR_OFF && r.play_q12 == 4096u && sc_ramp_gain(&r.in) == 0;
    CHECK("usb route off: the engine's input falls over 441, the route closes, the platform's playback rises over 441", ok);
    sc_usbroute_want(&r, 1); for (int b = 0; b < 3; b++) { sc_usbroute_block(&r, 256); sc_usbroute_mix(&r, src, dry, 256, &clips); }
    sc_usbroute_panic(&r); sc_usbroute_block(&r, 256);
    CHECK("usb route: a panic closes it (the input to 0 at once, the platform's playback faded back)", !r.route && !r.want && sc_ramp_gain(&r.in) == 0 && r.state == SC_USBR_PLAY_UP);
    { static sc_midi_router mr; static sc_engine en; int16_t out[SC_BLOCK];
      sc_midi_init(&mr, 0x07, 0, 0xFFFF);
      sc_engine_init(&en, 44100, 12000, &mr.in, 0, dub_buf, SC_DUB_SEND_BYTES / 2);
      sc_midi_ingress(&mr, SC_PORT_USB, en.clock.tick, 0xB9, SC_CC_USB_ROUTE, 127); sc_engine_render(&en, out, SC_BLOCK);
      ok = en.usbr.want;
      for (int b = 0; b < 3; b++) sc_usbroute_block(&en.usbr, 256);
      ok &= en.usbr.route && !sc_engine_quiet(&en);
      sc_midi_ingress(&mr, SC_PORT_USB, en.clock.tick, 0xB9, SC_CC_USB_ROUTE, 0); sc_engine_render(&en, out, SC_BLOCK);
      CHECK("usb route CC 3 (>= 64 on) on the one-shot channel; not quiet while routed", ok && !en.usbr.want); }
}

// ---- the synth's silent-voice skip (synth.c render_chunk) against the voice loop as it was (every voice, every sample)
static void ref_trigger(sc_synth *s, sc_voice *v, uint8_t note, uint8_t chan, uint8_t vel)
{
    v->note = note; v->chan = chan; v->active = 1; v->pending = 0; v->age = ++s->age;
    v->phase = 0; v->inc = sc_pitch_inc(s->inc_tab, note);
    sc_ramp_to(&v->amp, (int16_t)(vel << 8), SC_RAMP_LEN);
}
static int32_t ref_osc(uint8_t w, uint32_t p)
{
    int32_t x = w == SC_WAVE_TRI ? sc_osc_tri(p) : w == SC_WAVE_SINE ? sc_osc_sine(p) : sc_osc_saw(p);
    return sc_clamp32(x, -32768, 32767) >> SC_VOICE_HEADROOM_SHIFT;
}
static void ref_xf_begin(sc_synth *s)
{
    if (s->want == s->wave) return;
    s->from = s->wave; s->wave = s->want; s->xfading = 1;
    sc_ramp_set(&s->xf, 0); sc_ramp_to(&s->xf, SC_Q15_ONE, SC_RAMP_LEN);
}
#define REF_CHUNK 32u   // synth.c SC_SYNTH_CHUNK (private there): the crossfade gain row, chunk by chunk
static void ref_render(sc_synth *s, int16_t *out, uint32_t n)
{
    while (n) {
        const uint32_t c = n < REF_CHUNK ? n : REF_CHUNK;
        int16_t g[REF_CHUNK];
        const int xf = s->xfading;
        for (uint32_t i = 0; i < c; i++) { out[i] = 0; if (xf) g[i] = sc_ramp_next(&s->xf); }
        for (uint32_t k = 0; k < SC_VOICES; k++) {
            sc_voice *v = &s->v[k];
            for (uint32_t i = 0; i < c; i++) {
                if (v->pending && sc_ramp_done(&v->amp)) ref_trigger(s, v, v->p_note, v->p_chan, v->p_vel);
                int32_t x = ref_osc(s->wave, v->phase);
                if (xf) { int32_t b = ref_osc(s->from, v->phase); x = b + (((x - b) * g[i]) >> 15); }
                out[i] = sc_sat16(out[i] + sc_mul_q15((int16_t)x, sc_ramp_next(&v->amp)));
                v->phase += v->inc;
            }
        }
        if (xf && sc_ramp_done(&s->xf)) { s->xfading = 0; ref_xf_begin(s); }
        out += c; n -= c;
    }
}
static void test_synth_skip(void)
{
    static sc_synth a, b; int16_t oa[256], ob[256]; int same = 1, skipped = 0;
    sc_synth_init(&a, 44100); sc_synth_init(&b, 44100);
    for (int blk = 0; blk < 400; blk++) {
        sc_event e = { 0, SC_EV_NOTE_ON, 0, 0, 0, 0, SC_TRACK_SYNTH };
        const int r = blk % 40;
        if (r == 1 || r == 3 || r == 5) { e.d1 = (uint8_t)(48 + blk % 24 + r); e.d2 = (uint8_t)(40 + r * 15); }     // a chord
        else if (r == 9 || r == 11) { e.type = SC_EV_NOTE_OFF; e.d1 = (uint8_t)(48 + blk % 24 + r - 8); }        // releases
        else if (r == 13) { for (int q = 0; q < 6; q++) { sc_event o = e; o.d1 = (uint8_t)(60 + q); o.d2 = 100;    // steals:
              sc_synth_event(&a, &o); sc_synth_event(&b, &o); } e.type = 0xFF; }                                  // pending
        else if (r == 20) { sc_synth_set_wave(&a, (uint8_t)(blk / 40 % SC_WAVE_COUNT)); sc_synth_set_wave(&b, (uint8_t)(blk / 40 % SC_WAVE_COUNT)); e.type = 0xFF; }
        else if (r == 30) { sc_synth_release_all(&a); sc_synth_release_all(&b); e.type = 0xFF; }
        else e.type = 0xFF;
        if (e.type != 0xFF) { sc_synth_event(&a, &e); sc_synth_event(&b, &e); }
        const uint32_t n = 1u + (uint32_t)(blk * 37 % 256);                                                         // odd sizes too
        sc_synth_render(&a, oa, n); ref_render(&b, ob, n);
        for (uint32_t i = 0; i < n; i++) same &= oa[i] == ob[i];
        for (uint32_t k = 0; k < SC_VOICES; k++) { same &= a.v[k].phase == b.v[k].phase && a.v[k].amp.cur == b.v[k].amp.cur;
            skipped += !a.v[k].amp.cur && !a.v[k].amp.target && !a.v[k].amp.left && !a.v[k].pending; }
    }
    CHECK("synth: skipping silent voices is bit-exact (output, phases, ramps) through chords, releases, steals, wave changes", same && skipped > 100);
}

// ---- Stage B6: the L-R vocal cancel (vcancel.h) in the Bluetooth and USB folds
static double vc_gain_db(int centre, double f, int on)   // steady level through a fresh cancel: centre (L = R) or side (L = -R)
{
    static sc_vcancel v; sc_vcancel_init(&v); if (on) sc_vcancel_set(&v, 1);
    double ei = 0, eo = 0;
    for (uint32_t i = 0; i < 44100u; i++) {
        const int32_t x = (int32_t)lrint(1048576.0 * sin(2.0 * 3.14159265358979323846 * f * i / 44100.0));   // -18 dBFS, 24-bit scale
        const int32_t y = sc_vcancel_fold(&v, x, centre ? x : -x);
        if (i >= 8820u) { ei += (double)x * x; eo += (double)y * y; }
    }
    return 10.0 * log10(eo / ei);
}
static void test_vcancel(void)
{
    static sc_vcancel v; sc_vcancel_init(&v);
    { int ok = 1; for (int32_t i = 0; i < 20000; i++) { const int32_t l = i * 419 - 4000000, r = 3000000 - i * 263;
          ok &= sc_vcancel_fold(&v, l, r) == (l + r) >> 1; }
      CHECK("vcancel: off by default, the plain fold (L + R) >> 1 bit-exact, filter resting", ok && !v.on && !v.want); }
    const double c1k = vc_gain_db(1, 1000, 1), c3k = vc_gain_db(1, 3000, 1), c50 = vc_gain_db(1, 50, 1), s1k = vc_gain_db(0, 1000, 1), off = vc_gain_db(1, 1000, 0);
    printf("   vcancel: centre 1 kHz %.1f dB, 3 kHz %.1f, 50 Hz %.2f; side 1 kHz %.2f; off centre %.2f\n", c1k, c3k, c50, s1k, off);
    CHECK("vcancel on: the centre cancels (>= 35 dB at 1 kHz and 3 kHz), its low end stays (50 Hz within 1 dB)", c1k < -35.0 && c3k < -35.0 && fabs(c50) < 1.0);
    CHECK("vcancel on: the side passes at its level (L = -R: within 0.1 dB); off: the centre is the fold, unity", fabs(s1k) < 0.1 && fabs(off) < 0.01);
    { sc_vcancel_init(&v); int16_t y[22050]; uint32_t k = 0;   // a centre tone with a quiet side under it: engage, release
      for (uint32_t i = 0; i < 22050u; i++) {
          if (i == 4410u) sc_vcancel_set(&v, 1);
          if (i == 13230u) sc_vcancel_set(&v, 0);
          const double ph = 2.0 * 3.14159265358979323846 * i / 44100.0;
          const int32_t c = (int32_t)lrint(1500000.0 * sin(700.0 * ph)), s = (int32_t)lrint(400000.0 * sin(230.0 * ph));
          y[i] = (int16_t)(sc_vcancel_fold(&v, c + s, c - s) >> 8);
          if (i > 13230u && !v.on && !k) k = i;
      }
      const double steady = ec_d2_ratio(y, 4000), eng = ec_d2_ratio(y + 4300, 1200), rel = ec_d2_ratio(y + 13100, 1200);
      printf("   vcancel d2 ratio: steady %.4f, engage %.4f, release %.4f; at rest %u frames after the release\n", steady, eng, rel, k - 13230u);
      CHECK("vcancel: engage and release crossfade over 441 frames, no click (d2 within 1.5x of the steady signal's)",
            eng < steady * 1.5 && rel < steady * 1.5 && k - 13230u == SC_VC_FADE - 1u); }   // the release frame is fade step 1
    // the Bluetooth fold: a centre tone through the ring, cancelled; off it is the fold as before
    { static int16_t ring[2 * 1024]; static sc_btin b; int16_t d0[256], d1[256]; uint32_t clips = 0, ph = 0;
      sc_btin_init(&b, ring, 1024);
      double e_off = 0, e_on = 0;
      for (int pass = 0; pass < 2; pass++) {
          if (pass) sc_vcancel_set(&b.vc, 1);
          for (int blk = 0; blk < 60; blk++) {
              for (uint32_t i = 0; i < 256; i++, ph++) { int16_t v2 = (int16_t)lrint(6000.0 * sin(2.0 * 3.14159265358979323846 * 1000.0 * ph / 44100.0)); int16_t f[2] = { v2, v2 }; sc_btin_write(&b, f, 1); }
              for (uint32_t i = 0; i < 256; i++) d0[i] = 0;
              sc_btin_mix(&b, d0, 256, &clips);
              if (blk >= 20) for (uint32_t i = 0; i < 256; i++) { if (pass) e_on += (double)d0[i] * d0[i]; else e_off += (double)d0[i] * d0[i]; }
          }
      }
      (void)d1;
      printf("   vcancel Bluetooth: centre 1 kHz %.1f dB on vs off\n", 10.0 * log10(e_on / e_off + 1e-12));
      CHECK("vcancel: the Bluetooth fold cancels a centre tone (>= 30 dB), no clips", e_off > 0 && 10.0 * log10(e_on / e_off + 1e-12) < -30.0 && !clips); }
    // the USB fold: off it is sat16((L + R) >> 9), exactly as app.c had it
    { static sc_usbroute r; sc_usbroute_init(&r); int32_t lr[512]; int16_t m[256]; int ok = 1;
      for (int i = 0; i < 256; i++) { lr[2 * i] = i * 32749 - 8388000; lr[2 * i + 1] = 8388607 - i * 65521; }
      sc_usbroute_fold(&r, lr, m, 256);
      for (int i = 0; i < 256; i++) ok &= m[i] == sc_sat16((lr[2 * i] + lr[2 * i + 1]) >> 9);
      CHECK("vcancel: the USB fold off is sat16((L + R) >> 9), bit-exact", ok); }
    // the engine: CC 17 on both inputs; JUDGE / ABORT fade it off; a panic snaps it off
    { static sc_midi_router mr; static sc_engine en; static int16_t ring[2 * 1024]; static sc_btin b; int16_t out[SC_BLOCK];
      sc_midi_init(&mr, 0x07, 0, 0xFFFF);
      sc_engine_init(&en, 44100, 12000, &mr.in, 0, dub_buf, SC_DUB_SEND_BYTES / 2);
      sc_btin_init(&b, ring, 1024); sc_engine_attach_btin(&en, &b);
      #define CC10(cc, x) sc_midi_ingress(&mr, SC_PORT_USB, en.clock.tick, 0xB9, (cc), (x))
      CC10(SC_CC_VCANCEL, 127); sc_engine_render(&en, out, SC_BLOCK);
      int ok = en.usbr.vc.want && b.vc.want;
      CC10(SC_CC_VCANCEL, 0); sc_engine_render(&en, out, SC_BLOCK); ok &= !en.usbr.vc.want && !b.vc.want;
      CHECK("vcancel CC 17 (>= 64 on) sets both stereo inputs", ok);
      CC10(SC_CC_VCANCEL, 127); CC10(SC_CC_CLASH_START, 127); sc_engine_render(&en, out, SC_BLOCK);
      CC10(SC_CC_CLASH_ABORT, 127); sc_engine_render(&en, out, SC_BLOCK); ok = !en.usbr.vc.want && !b.vc.want;
      CC10(SC_CC_VCANCEL, 127); CC10(SC_CC_CLASH_START, 127); sc_engine_render(&en, out, SC_BLOCK);
      play_until(&en, SC_CLASH_JUDGE, out); ok &= en.clash.state == SC_CLASH_JUDGE && !en.usbr.vc.want && !b.vc.want;
      CC10(SC_CC_VCANCEL, 127); sc_engine_render(&en, out, SC_BLOCK); sc_engine_panic(&en);
      CHECK("vcancel: ABORT and JUDGE fade it off; a panic snaps it off", ok && !en.usbr.vc.on && !b.vc.on && !b.vc.want);
      #undef CC10
    }
}

// CPU2's FX job (engine.h fx_in): the echo + reverb one block late, on a mock second core. Modes: 0 runs the job at
// once (the host simulator's way), 1 runs it in the wait (after CPU0's dry block: a race would show), 2 drops the
// job at fx_drop_at (wait -1, not run: the engine redoes it). Every mode, and no CPU2, must give the same sound.
static int fx_mode, fx_runs, fx_drop_at = -1; static void (*fx_job)(void *); static void *fx_arg;
static int fx_run(void (*job)(void *), void *arg, void *ctx) { (void)ctx; fx_runs++; if (fx_mode == 0) job(arg); else { fx_job = job; fx_arg = arg; } return 1; }
static int fx_wait(void *ctx) { (void)ctx; if (fx_mode == 0) return 0; if (fx_mode == 2 && fx_runs == fx_drop_at) return -1; fx_job(fx_arg); return 0; }
static uint32_t fx_play(sc_cpu2 *c, int16_t *rec, uint32_t len, int panic_at)
{   // a chord into the echo (feedback 60) and the reverb (SPACE 96), renders of 256 / 100 / 7 frames as the device's
    static sc_midi_router r; static sc_engine en; int16_t out[256]; static const uint32_t sz[] = { 256, 100, 7 };
    sc_midi_init(&r, 0x07u, 0u, 0xFFFFu);
    sc_engine_init(&en, 44100, 12000, &r.in, c, dub_buf, SC_DUB_SEND_BYTES / 2);
    sc_engine_attach_reverb(&en, fx_buf, rv_pre);
    #define CC10(cc, v) sc_midi_ingress(&r, SC_PORT_USB, en.clock.tick, 0xB9, (cc), (v))
    CC10(SC_CC_ECHO_SEND, 127); CC10(SC_CC_ECHO_FB, 60); CC10(SC_CC_SPACE, 96);
    for (uint8_t nt = 57; nt < 64; nt += 3) { sc_event on = { 0, SC_EV_NOTE_ON, 0, 0, nt, 127, SC_TRACK_SYNTH }; sc_evq_push(&r.in, &on); }
    uint32_t at = 0;
    for (int b = 0; at < len; b++) {
        uint32_t n = sz[b % 3]; if (n > len - at) n = len - at;
        if (b == panic_at) sc_engine_panic(&en);
        sc_engine_render(&en, out, n);
        for (uint32_t i = 0; i < n; i++) rec[at + i] = out[i];
        at += n;
    }
    #undef CC10
    return en.fx_jobs | en.fx_drops << 16;
}
static void test_fx_c2(void)
{
    enum { LEN = 44100 };
    static int16_t ref[LEN], got[LEN]; static sc_evq q; static sc_engine e;
    sc_cpu2_ops ops = { m_start, m_alive, 0, fx_run, fx_wait }, half = { m_start, m_alive, 0, fx_run, 0 }; sc_cpu2 c;
    sc_cpu2_init(&c, &half);
    CHECK("cpu2 run without wait -> barred", c.state == SC_CPU2_BARRED);
    fx_play(0, ref, LEN, -1);
    int loud = 0; for (uint32_t i = 0; i < LEN; i++) loud |= ref[i] > 2000 || ref[i] < -2000;
    sc_cpu2_init(&c, &ops); up = beat = 1; sc_cpu2_poll(&c); sc_cpu2_poll(&c);
    fx_mode = 0; fx_runs = 0; uint32_t r0 = fx_play(&c, got, LEN, -1);
    CHECK("fx c2: running (job at once) sounds as one core", loud && !memcmp(ref, got, sizeof ref) && (r0 & 0xFFFFu) == (uint32_t)fx_runs && fx_runs > 0);
    fx_mode = 1; fx_runs = 0; fx_play(&c, got, LEN, -1);
    CHECK("fx c2: running (job after CPU0's dry block) sounds the same: the buffers are partitioned", !memcmp(ref, got, sizeof ref));
    fx_mode = 2; fx_runs = 0; fx_drop_at = 40; uint32_t r2 = fx_play(&c, got, LEN, -1);
    CHECK("fx c2: a dropped job (wait -1) is redone on CPU0, counted, and sounds the same", !memcmp(ref, got, sizeof ref) && r2 >> 16 == 1u);
    fx_drop_at = -1; fx_mode = 1;
    // panic mid-run: the block-late dry and the return go with it, the same on one core or two
    static int16_t pref[LEN]; fx_play(0, pref, LEN, 300); fx_play(&c, got, LEN, 300);
    int sil = 1; uint32_t p0 = 0; for (int b = 0; b < 300; b++) p0 += (uint32_t[]){ 256, 100, 7 }[b % 3];
    for (uint32_t i = p0 + SC_RAMP_LEN; i < p0 + 2048u && i < LEN; i++) sil &= got[i] == 0;
    CHECK("fx c2: PANIC silences the FX bus at once (the hold), as on one core", sil && !memcmp(pref, got, sizeof pref));
    // the boundary: fx_in is the dry signal exactly SC_BLOCK samples ago, whatever the render's size
    int16_t out[SC_BLOCK], d0[SC_BLOCK]; sc_evq_init(&q); fx_mode = 0;
    sc_engine_init(&e, 44100, 12000, &q, &c, dub_buf, 4096);
    sc_event on = { 0, SC_EV_NOTE_ON, 0, 0, 60, 100, SC_TRACK_SYNTH }; sc_evq_push(&q, &on);
    for (int k = 0; k < 4; k++) sc_engine_render(&e, out, SC_BLOCK);
    int ok = !memcmp(e.fx_in, e.dry, sizeof d0); memcpy(d0, e.dry, sizeof d0);
    sc_engine_render(&e, out, 20);
    ok &= e.fx_n == 20 && !memcmp(e.fx_in, d0 + 20, 12 * 2) && !memcmp(e.fx_in + 12, e.dry, 20 * 2);
    CHECK("fx c2: 1 block late: the job hears the last SC_BLOCK dry samples (32, then 20)", ok);
    sc_engine_panic(&e);
    int z = 1; for (uint32_t i = 0; i < SC_BLOCK; i++) z &= !e.fx_in[i] && !e.fx_ret[i];
    sc_event off = { e.clock.tick, SC_EV_NOTE_OFF, 0, 0, 60, 0, SC_TRACK_SYNTH }; sc_evq_push(&q, &off);
    for (int k = 0; k < 20000 && !sc_engine_quiet(&e); k++) sc_engine_render(&e, out, SC_BLOCK);
    int q1 = sc_engine_quiet(&e); e.fx_in[5] = 1; int q2 = sc_engine_quiet(&e); e.fx_in[5] = 0;
    CHECK("fx c2: PANIC clears fx_in / fx_ret; not quiet while fx_in holds a sample", z && q1 && !q2);
    // running -> fallback -> recovery -> barred: jobs stop and start with the adapter's state, CPU0 counts its blocks
    sc_evq_push(&q, &on); fx_runs = 0; uint32_t fb = e.fallback_blocks;
    sc_engine_render(&e, out, SC_BLOCK);
    ok = fx_runs == 1 && e.fallback_blocks == fb;
    beat = 0; for (unsigned i = 0; i < SC_CPU2_MISS_LIMIT; i++) sc_cpu2_poll(&c);
    sc_engine_render(&e, out, SC_BLOCK); ok &= c.state == SC_CPU2_FALLBACK && fx_runs == 1 && e.fallback_blocks == fb + 1;
    beat = 1; sc_cpu2_poll(&c); sc_cpu2_poll(&c);
    sc_engine_render(&e, out, SC_BLOCK); ok &= c.state == SC_CPU2_RUNNING && fx_runs == 2 && e.fallback_blocks == fb + 1;
    beat = 0; for (unsigned i = 0; i < SC_CPU2_MISS_LIMIT; i++) sc_cpu2_poll(&c);
    beat = 1; sc_cpu2_poll(&c); sc_cpu2_poll(&c);
    sc_engine_render(&e, out, SC_BLOCK); ok &= c.state == SC_CPU2_BARRED && fx_runs == 2 && e.fallback_blocks == fb + 2;
    CHECK("fx c2: running / fallback / recovery / barred: CPU2 takes jobs only while running", ok);
}

// the Clash stage's art: the cast stepped one character at a time (as app.c staggers them), each step drawn in bands
// of at most SC_ART_REDRAW_PX, and the screen is what a full repaint gives. Player1 plays Attack1 and the MC its
// attack (layered over their neighbours), the others their idles. Clips not baked are manifest entries only.
static void art_steps(uint16_t *scr, uint16_t *ref, uint16_t *cv, const uint8_t clip[SC_ART_CHARS], uint32_t steps,
                      uint32_t *most, uint32_t *step_most, int *same, int *inside)
{
    const sc_art_rect all = { 0, 0, 240, 240 };
    uint8_t pos[SC_ART_CHARS] = { 0 }, f[SC_ART_CHARS];
    uint32_t i, step;
    for (i = 0; i < SC_ART_CHARS; i++) f[i] = (uint8_t)sc_art_frame_of(i, clip[i], 0);
    memset(scr, 0xA5, 240u * 240u * 2u);
    sc_art_bg(scr, all, SC_ART_PAL);
    sc_art_cast(scr, all, f);
    for (step = 0; step < steps; step++) {
        sc_art_rect d, r;
        uint32_t n, from;
        int32_t y;
        i = (step + SC_ART_PLAYER1) % SC_ART_CHARS;
        from = f[i];
        f[i] = (uint8_t)sc_art_frame_of(i, clip[i], ++pos[i]);
        d = sc_art_dirty(from, f[i]);
        n = (uint32_t)((d.x1 - d.x0) * (d.y1 - d.y0));
        if (n > *step_most) *step_most = n;
        *inside &= d.x0 >= 0 && d.x1 <= 240 && d.y0 >= SC_ART_MTR1 && d.y1 <= (int32_t)SC_ART_HUD_Y;
        while (d.y0 < d.y1) {
            int32_t w;
            r = sc_art_band(d, d.y0);
            d.y0 = r.y1;
            w = r.x1 - r.x0;
            n = (uint32_t)(w * (r.y1 - r.y0));
            if (n > *most) *most = n;
            *inside &= n <= SC_ART_REDRAW_PX && r.y1 > r.y0;
            sc_art_bg(cv, r, SC_ART_PAL);
            sc_art_cast(cv, r, f);
            for (y = r.y0; y < r.y1; y++) memcpy(scr + y * 240 + r.x0, cv + (y - r.y0) * w, (size_t)w * 2u);
        }
        memset(ref, 0xA5, 240u * 240u * 2u);
        sc_art_bg(ref, all, SC_ART_PAL);
        sc_art_cast(ref, all, f);
        *same &= !memcmp(scr, ref, 240u * 240u * 2u);
    }
}
static void test_art(void)
{
    static uint16_t scr[240 * 240], ref[240 * 240], cv[240 * 144];
    const sc_art_rect all = { 0, 0, 240, 240 };
    int same = 1, inside = 1, meter = 1, blobs = 1, clips = 1, apart = 1, clipx = 1;
    uint32_t most = 0, step_most = 0, i, j, k, off = 0, baked = 0;
    uint8_t idle[SC_ART_CHARS], fight[SC_ART_CHARS];
    sc_art_rect u[SC_ART_CHARS];
    for (k = 0; k < SC_ART_FRAMES; k++) {      // frames end to end: row offsets, then runs that fill each row exactly
        const sc_art_frame *a = &SC_ART_FRAME[k];
        const uint8_t *b = SC_ART_SPR + a->off;
        uint32_t end = 2u * a->h, y;
        blobs &= a->off == off;
        for (y = 0; y < a->h; y++) {
            uint32_t p = b[2u * y] | (uint32_t)b[2u * y + 1u] << 8, x = 0;
            blobs &= p == end;
            while (x < a->w) x += (b[p++] >> 4) + 1u;
            blobs &= x == a->w;
            end = p;
        }
        off += end;
        inside &= a->x + a->w <= 240u && a->y >= SC_ART_MTR1 && a->y + a->h <= SC_ART_HUD_Y;
    }
    for (k = 0; k < SC_ART_FRAMES; k++) {      // a frame clipped to its box's left and right halves = the frame whole
        sc_art_rect b = sc_art_box(k), h0 = b, h1 = b;
        int32_t y, w;
        h0.x1 = h1.x0 = (b.x0 + b.x1 + 1) / 2;
        memset(ref, 0, sizeof ref);
        sc_art_sprite(ref, all, k);
        for (i = 0; i < 2; i++) {
            sc_art_rect h = i ? h1 : h0;
            w = h.x1 - h.x0;
            memset(cv, 0, sizeof cv);
            sc_art_sprite(cv, h, k);
            for (y = h.y0; y < h.y1; y++) clipx &= !memcmp(cv + (y - h.y0) * w, ref + y * 240 + h.x0, (size_t)w * 2u);
        }
    }
    for (k = 0; k < SC_ART_CLIPS; k++) {       // every clip has a frame count; baked ones own their frames
        const sc_art_clip *c = &SC_ART_CLIP[k];
        clips &= c->frame_count > 0 && c->frame_count <= c->src_frames && c->frame_ms > 0 && c->chr < SC_ART_CHARS;
        clips &= c->baked ? c->seq + c->frame_count <= SC_ART_SEQ_LEN : c->seq == SC_ART_NOSEQ && sc_art_clip_of(c->chr, k)
                 == &SC_ART_CLIP[SC_ART_IDLE[c->chr]];
        baked += c->baked;
    }
    clips &= SC_ART_CLIP[SC_ART_PLAYER1_ATTACK1].baked && SC_ART_CLIP[SC_ART_MC_ATTACK].baked;
    for (i = 0; i < SC_ART_CHARS; i++) {       // each character's idle box; no idle touches the player's
        const sc_art_clip *c = &SC_ART_CLIP[SC_ART_IDLE[i]];
        clips &= c->baked && c->chr == i;
        u[i] = sc_art_box(SC_ART_SEQ[c->seq]);
        for (k = 1; k < c->frame_count; k++) u[i] = sc_art_join(u[i], sc_art_box(SC_ART_SEQ[c->seq + k]));
        idle[i] = fight[i] = SC_ART_IDLE[i];
    }
    for (i = 0; i < SC_ART_PLAYER1; i++)
        apart &= u[i].x1 <= u[SC_ART_PLAYER1].x0 || u[i].y1 <= u[SC_ART_PLAYER1].y0;
    fight[SC_ART_PLAYER1] = SC_ART_PLAYER1_ATTACK1;
    fight[SC_ART_MC] = SC_ART_MC_ATTACK;
    memset(scr, 0xA5, sizeof scr);
    sc_art_bg(scr, all, SC_ART_PAL);
    for (k = 26u * 240u; k < 32u * 240u; k++) meter &= scr[k] == 0xA5A5u;
    art_steps(scr, ref, cv, idle, 4u * 2u * 5u, &most, &step_most, &same, &inside);
    art_steps(scr, ref, cv, fight, 4u * 2u * 9u, &most, &step_most, &same, &inside);
    for (j = 0, k = 0; k < 240u * 240u; k++) j += scr[k] == 0xA5A5u;
    meter &= j == 6u * 240u;
    printf("   art: %u B (sprites %u B run-length, %u frames, %u of %u clips baked), largest step %u px, band %u px\n",
           (unsigned)(sizeof SC_ART_BG + sizeof SC_ART_SPR + sizeof SC_ART_FRAME + sizeof SC_ART_CLIP + sizeof SC_ART_SEQ),
           (unsigned)sizeof SC_ART_SPR, (unsigned)SC_ART_FRAMES, (unsigned)baked, (unsigned)SC_ART_CLIPS,
           (unsigned)step_most, (unsigned)most);
    CHECK("art: the meter's rows are never drawn", meter);
    CHECK("art: frames, steps and bands clear of the meter and the HUD band; no band over SC_ART_REDRAW_PX", inside);
    CHECK("art: run-length frames: row offsets and runs fill each row, frames end to end", blobs && off == sizeof SC_ART_SPR);
    CHECK("art: a frame clipped to either half of its box = the frame whole", clipx);
    CHECK("art: clips: frame counts, idles + P1 Attack1 + MC Attack baked, the rest manifest-only (idle stands in)", clips);
    CHECK("art: the NPCs' idle boxes stay clear of the player's (attacks may layer)", apart);
    CHECK("art: idle and attack steps in bands = full repaints", same && most <= SC_ART_REDRAW_PX);
}

// the Clash stage's camera: the 2x path = the sampler; moves stay in the world and in the canvas's spare rows; the
// shots and knock-outs by the clash's side and wins; the KO dither keyed to screen pixels (fine at 2x)
static void test_art_cam(void)
{
    static uint16_t a[240 * 240], b[240 * 240], tmp[241 * 29];
    const sc_art_rect stage = { 0, SC_ART_TOP, 240, (int32_t)SC_ART_HUD_Y };
    sc_art_scene sc;
    sc_art_cam c;
    int same = 1, inworld = 1, fits = 1, seq = 1, grain = 0, off = 1;
    uint32_t i, j, k, e, t, n8 = 0, n16 = 0, frames = 0;
    for (i = 0; i < SC_ART_CHARS; i++) sc.frame[i] = (uint8_t)sc_art_frame_of(i, SC_ART_IDLE[i], 0), sc.keep[i] = 16;
    sc.dim = 0, sc.p1_dx = 0;
    for (k = 0; k < 2u + SC_ART_PLAYER1; k++) {   // each shot: its integer path = the sampler, band by band
        sc_art_view v = sc_art_shot(k, 0);
        sc_art_rect d = stage;
        while (d.y0 < d.y1) {
            sc_art_rect r = sc_art_band(d, d.y0);
            int32_t y;
            d.y0 = r.y1;
            memset(a, 0, sizeof a), memset(b, 1, sizeof b);
            sc_art_draw(a, r, &sc, v, tmp, sizeof tmp / 2u);
            sc_art_scene_sampled(b, r, &sc, v, tmp, sizeof tmp / 2u);
            for (y = 0; y < r.y1 - r.y0; y++) same &= !memcmp(a + y * 240, b + y * 240, 480);
        }
        same &= sc_art_view_shift(v) == (k == SC_ART_SHOT_WIDE ? 0 : 1);
    }
    for (i = 0; i < 2u + SC_ART_PLAYER1; i++)     // every move between two shots: in the world, its bands in tmp
        for (j = 0; j < 2u + SC_ART_PLAYER1; j++)
            for (e = 0; e <= 256u; e += 4u) {
                sc_art_view v = sc_art_tween(sc_art_shot(i, 0), sc_art_shot(j, 0), (int32_t)e);
                int32_t y;
                inworld &= v.x16 >= 0 && v.x16 + 240 * v.step <= 240 << 16 && v.y16 >= SC_ART_TOP << 16
                           && v.y16 + SC_ART_STAGE_H * v.step <= (int32_t)SC_ART_HUD_Y << 16 && v.step >= 32768 && v.step <= 65536;
                for (y = SC_ART_TOP; y < (int32_t)SC_ART_HUD_Y; y += (int32_t)SC_ART_REDRAW_PX / 240) {
                    int32_t y1 = y + (int32_t)SC_ART_REDRAW_PX / 240 < (int32_t)SC_ART_HUD_Y ? y + (int32_t)SC_ART_REDRAW_PX / 240 : (int32_t)SC_ART_HUD_Y;
                    int32_t h = ((v.y16 + (y1 - 1 - SC_ART_TOP) * v.step) >> 16) - ((v.y16 + (y - SC_ART_TOP) * v.step) >> 16) + 1;
                    int32_t w = ((v.x16 + 239 * v.step) >> 16) - (v.x16 >> 16) + 1;
                    fits &= (uint32_t)(w * h) <= sizeof tmp / 2u;
                }
                if (e == 0) inworld &= !memcmp(&v, &(sc_art_view){ sc_art_shot(i, 0).x16, sc_art_shot(i, 0).y16, sc_art_shot(i, 0).step }, sizeof v);
            }
    for (k = 0; k < 8u; k++) {                    // each set of knock-outs: Player1 out of the crew's shot, those standing in it
        sc_art_view v = sc_art_shot(SC_ART_SHOT_CREW, k);
        sc_art_rect p = sc_art_on_screen(sc_art_idle_box(SC_ART_PLAYER1), v);
        off &= p.x0 >= p.x1;
        for (i = 0; i < SC_ART_PLAYER1; i++) {
            sc_art_rect b = sc_art_idle_box(i), q = sc_art_on_screen(b, v);
            if (!(k >> i & 1u) && (k & 1u))      /* (Speaker down: the others whole) */
                off &= q.x1 - q.x0 == 2 * (b.x1 - b.x0);
        }
    }
    off &= sc_art_shot(SC_ART_SHOT_CREW, 0).x16 == 0;   // the crew whole: the window agreed, the MC's edge cut
    memset(&c, 0, sizeof c);                      // the shots and knock-outs, by the clash
    seq &= sc_art_cam_tick(&c, 0, 0, 0, 1000) == SC_ART_CAM_IDLE && c.to == SC_ART_SHOT_WIDE;
    seq &= sc_art_cam_tick(&c, 1, 0, 0, 1000) == SC_ART_CAM_FRAME && c.to == SC_ART_SHOT_CREW && c.from == SC_ART_SHOT_WIDE;
    for (t = 1000; c.from != c.to && t < 3000; t += 20) frames += sc_art_cam_tick(&c, 1, 0, 0, t) == SC_ART_CAM_FRAME;
    seq &= c.from == SC_ART_SHOT_CREW && t - 1000 >= SC_ART_CAM_MS && t - 1000 <= SC_ART_CAM_MS + 40u;
    for (k = 0; k < 3u; k++) {                    // side B loses three rounds: Speaker, Selector, MC, in order
        uint32_t fades = 0;
        seq &= sc_art_cam_tick(&c, 1, k + 1u, 0, t) == SC_ART_CAM_FRAME && c.to == SC_ART_SHOT_KO + k && c.fade == k + 1u;
        for (; c.fade && t < 60000u; t += 20) {
            uint32_t r = sc_art_cam_tick(&c, 1, k + 1u, 0, t);
            fades += r == SC_ART_CAM_FADE;
            if (r == SC_ART_CAM_FADE && c.lvl == 1u) {   // the dim step: the fading NPC on SC_ART_PAL_DIM, whole
                sc_art_cam_scene(&c, &sc);
                seq &= sc.dim == 1u << k && sc.keep[k] == 16u;
            }
        }
        seq &= fades == SC_ART_FADE_GONE && (c.ko >> k & 1u);
        sc_art_cam_scene(&c, &sc);
        seq &= sc.keep[k] == 0u && sc.keep[SC_ART_PLAYER1] == 16u;
        for (; c.to != SC_ART_SHOT_CREW || c.from != c.to; t += 20) sc_art_cam_tick(&c, 1, k + 1u, 0, t);   // back on the crew
    }
    seq &= c.ko == 7u && sc_art_cam_tick(&c, 1, 4, 0, t) == SC_ART_CAM_IDLE && c.fade == 0u;   // none left to knock out
    seq &= sc_art_cam_tick(&c, 0, 0, 0, t) == SC_ART_CAM_FRAME && c.ko == 0u && c.to == SC_ART_SHOT_WIDE && c.from == c.to;
    // Player1's attack holds the camera wide and the knock-out back: side B's turn, a win, wide until it ends
    seq &= sc_art_cam_tick(&c, 1, 0, 1, t) == SC_ART_CAM_IDLE && c.to == SC_ART_SHOT_WIDE;
    seq &= sc_art_cam_tick(&c, 1, 1, 1, t + 20) == SC_ART_CAM_IDLE && c.fade == 0u && c.wins == 0u;
    seq &= sc_art_cam_tick(&c, 1, 1, 0, t + 40) == SC_ART_CAM_FRAME && c.fade == 1u && c.to == SC_ART_SHOT_KO;
    {                                             // the one who lost the round goes, not the next in order (hw 2026-12-23)
        sc_art_cam k2; uint32_t t2 = t;
        memset(&k2, 0, sizeof k2);
        sc_art_cam_tick(&k2, 0, 0, 0, t2);
        k2.want_ko = 1u << SC_ART_MC;             // the MC (PROF-VOX) lost the first round
        int kb = sc_art_cam_tick(&k2, 1, 1, 0, t2 += 20) == SC_ART_CAM_FRAME && k2.fade == SC_ART_MC + 1u;
        for (; k2.fade && t2 < 200000u; t2 += 20) sc_art_cam_tick(&k2, 1, 1, 0, t2);
        k2.want_ko |= 1u << SC_ART_SPEAKER;       // then the Speaker (TUBBY-BOT)
        kb &= sc_art_cam_tick(&k2, 1, 2, 0, t2 += 20) == SC_ART_CAM_FRAME && k2.fade == SC_ART_SPEAKER + 1u && k2.ko == 1u << SC_ART_MC;
        for (; k2.fade && t2 < 400000u; t2 += 20) sc_art_cam_tick(&k2, 1, 2, 0, t2);
        CHECK("art cam: the NPC who lost the round fades (MC, then Speaker), the Selector still standing",
              kb && k2.ko == (1u << SC_ART_MC | 1u << SC_ART_SPEAKER));
    }
    {                                             // the dither at 2x: about half the pixels at 8, mixed inside 2x2 blocks
        sc_art_view v = sc_art_shot(SC_ART_SHOT_CREW, 0);
        uint32_t f = sc_art_frame_of(SC_ART_SPEAKER, SC_ART_IDLE[SC_ART_SPEAKER], 0);
        int32_t x, y;
        memset(a, 0, sizeof a), memset(b, 0, sizeof b);
        sc_art_sprite_v(a, (sc_art_rect){0, 0, 240, 240}, f, v.x16 >> 16, v.y16 >> 16, 1, SC_ART_PAL, 16);
        sc_art_sprite_v(b, (sc_art_rect){0, 0, 240, 240}, f, v.x16 >> 16, v.y16 >> 16, 1, SC_ART_PAL, 8);
        for (k = 0; k < 240u * 240u; k++) n16 += a[k] != 0, n8 += b[k] != 0;
        for (y = 0; y < 240; y += 2)
            for (x = 0; x < 240; x += 2) {
                uint32_t o = (uint32_t)(y * 240 + x), m = (b[o] != 0) + (b[o + 1] != 0) + (b[o + 240] != 0) + (b[o + 241] != 0);
                grain += a[o] && a[o + 1] && a[o + 240] && a[o + 241] && m > 0u && m < 4u;
            }
    }
    printf("   art cam: a move %u frames at 20 ms a frame; KO dither at 8: %u of %u px; 2x2 blocks mixed %d\n",
           (unsigned)frames, (unsigned)n8, (unsigned)n16, grain);
    CHECK("art cam: each shot's integer path = the 16.16 sampler, band by band", same);
    CHECK("art cam: every move between shots stays in the world (rows 32..197), 1x..2x", inworld);
    CHECK("art cam: a moving band's world rect fits the canvas's spare rows", fits);
    CHECK("art cam: Player1 is out of the crew's shot", off);
    CHECK("art cam: side A wide, side B crew; side B's losses knock out Speaker, Selector, MC (dim, dither, hidden)", seq);
    {                                             // the crew's groove: always on side B and with no clash; side A's hype unlocks it
        int g = sc_art_crew_groove(0, 0, 0, 0, 0) && sc_art_crew_groove(1, 1, 0, 0, 0) && !sc_art_crew_groove(1, 0, 0, 0, 0)
                && !sc_art_crew_groove(1, 0, 1, 0, 0) && sc_art_crew_groove(1, 0, 1, 1, 0) && sc_art_crew_groove(1, 0, 2, 0, 0)
                && !sc_art_crew_groove(1, 0, 2, 0, 1) && sc_art_crew_groove(1, 0, 2, 1, 1) && !sc_art_crew_groove(1, 0, 0, 1, 0);
        CHECK("art cam: crew groove on side B; side A holds frame 0 until stamps + pull-ups - penalty >= 2", g);
    }
    {                                             // Player1's walk-in: from off the screen to its place, each step in <= 7 bands
        sc_art_rect p0 = sc_art_idle_box(SC_ART_PLAYER1);
        uint32_t most = 0, bands = 0, dx = SC_ART_WALK_PX, walk = p0.x0 + (int32_t)SC_ART_WALK_PX >= 240;
        sc_art_view w = sc_art_shot(SC_ART_SHOT_WIDE, 0);
        while (dx) {
            uint32_t nd = dx > SC_ART_WALK_STEP ? dx - SC_ART_WALK_STEP : 0, nb = 0;
            sc_art_rect d = sc_art_on_screen(sc_art_join(sc_art_shift(p0, (int32_t)dx), sc_art_shift(p0, (int32_t)nd)), w);
            uint32_t px = (uint32_t)((d.x1 - d.x0) * (d.y1 - d.y0));
            while (d.y0 < d.y1) { sc_art_rect b = sc_art_band(d, d.y0); d.y0 = b.y1; nb++;
                walk &= (uint32_t)((b.x1 - b.x0) * (b.y1 - b.y0)) <= SC_ART_REDRAW_PX; }
            if (px > most) most = px;
            if (nb > bands) bands = nb;
            dx = nd;
        }
        sc.p1_dx = SC_ART_WALK_PX;                // off the screen: nothing of Player1 drawn
        memset(a, 0, sizeof a), memset(b, 0, sizeof b);
        sc_art_sprite_v(a, (sc_art_rect){0, 0, 240, 240}, sc.frame[SC_ART_PLAYER1], -(int32_t)sc.p1_dx, SC_ART_TOP, 0, SC_ART_PAL, 16);
        for (k = 0; k < 240u * 240u; k++) walk &= a[k] == 0;
        sc.p1_dx = 0;
        printf("   art walk-in: %u steps, largest %u px in %u bands\n", (unsigned)((SC_ART_WALK_PX + SC_ART_WALK_STEP - 1u) / SC_ART_WALK_STEP), (unsigned)most, (unsigned)bands);
        {                                         // footwork: 0 -L 0 +R/2 +R +R/2 0, on the screen; a step's dirty in <= 7 bands
            uint32_t ph, rng = 1, lo = ~0u, hi = 0, sway = 1, nb;
            for (ph = 0; ph < SC_ART_SWAY_PHASES; ph++) {
                sc_art_rect d = sc_art_on_screen(sc_art_join(sc_art_shift(p0, sc_art_sway_dx(ph)),
                                                             sc_art_shift(p0, sc_art_sway_dx((ph + 1u) % SC_ART_SWAY_PHASES))), w);
                uint32_t px = (uint32_t)((d.x1 - d.x0) * (d.y1 - d.y0));
                if (px > most) most = px;
                for (nb = 0; d.y0 < d.y1; nb++) { sc_art_rect b = sc_art_band(d, d.y0); d.y0 = b.y1;
                    sway &= (uint32_t)((b.x1 - b.x0) * (b.y1 - b.y0)) <= SC_ART_REDRAW_PX; }
                sway &= nb <= 7u;
            }
            sway &= sc_art_sway_dx(0) == 0 && sc_art_sway_dx(1) < 0 && sc_art_sway_dx(2) == 0 && sc_art_sway_dx(4) == SC_ART_SWAY_R
                    && sc_art_sway_dx(SC_ART_SWAY_PHASES - 1u) == 0 && p0.x1 + SC_ART_SWAY_R <= 240;   // still on the screen
            printf("   art footwork: Player1 x %d..%d, -%d / +%d px; largest step (or walk) %u px\n", (int)p0.x0, (int)p0.x1,
                   SC_ART_SWAY_L, SC_ART_SWAY_R, (unsigned)most);
            for (ph = 0; ph < 64u; ph++) { uint32_t d = sc_art_sway_dwell(&rng); if (d < lo) lo = d; if (d > hi) hi = d; }
            sway &= lo >= SC_ART_SWAY_MS && hi < SC_ART_SWAY_MS + SC_ART_SWAY_RND && hi > lo;
            for (lo = ~0u, hi = 0, ph = 0; ph < 64u; ph++) { uint32_t d = sc_art_sway_hold(&rng); if (d < lo) lo = d; if (d > hi) hi = d; }
            sway &= lo >= SC_ART_HOLD_MS && hi < SC_ART_HOLD_MS + SC_ART_HOLD_RND && hi > lo && lo > 200u;   // longer than a step
            sway &= sc_art_sway_end(1) && sc_art_sway_end(4) && !sc_art_sway_end(0) && !sc_art_sway_end(2) && !sc_art_sway_end(3);
            CHECK("art footwork: 0 -L 0 +R/2 +R +R/2 0 on the screen, a randomized dwell; each step's bands <= SC_ART_REDRAW_PX, <= 7", sway);
        }
        CHECK("art walk-in: from wholly off the right edge; each step's bands <= SC_ART_REDRAW_PX, <= 7 of them", walk && bands <= 7u);
    }
    {                                             // Player1's combo zoom: tiers, its 2x shot, an attack step's bands there
        sc_art_view v = sc_art_shot(SC_ART_SHOT_P1, 0);
        sc_art_rect cb = sc_art_combo_box(), win;
        sc_art_cam c = {0};
        uint32_t clip, pos, bands = 0, ok = sc_art_view_shift(v) == 1;   // an integer 2x: runs doubled, no sampling
        win.x0 = (int32_t)(v.x16 >> 16), win.y0 = (int32_t)(v.y16 >> 16);
        win.x1 = win.x0 + SC_ART_WIN_W, win.y1 = win.y0 + SC_ART_WIN_H;
        ok &= win.x0 <= cb.x0 && win.x1 >= cb.x1 && win.y0 >= SC_ART_TOP && win.y1 <= (int32_t)SC_ART_HUD_Y;   // all its swing across
        ok &= sc_art_combo_tier(0, 1) == 0 && sc_art_combo_tier(1, 1) == 1 && sc_art_combo_tier(2, 1) == 2
              && sc_art_combo_tier(3, 1) == 3 && sc_art_combo_tier(9, 1) == 3;                      // no bank: 1 / 2 / 3
        ok &= sc_art_combo_tier(2, 3) == 0 && sc_art_combo_tier(3, 3) == 1 && sc_art_combo_tier(4, 3) == 2
              && sc_art_combo_tier(5, 3) == 3;                                                       // a bank: 3 / 4 / 5
        ok &= sc_art_cam_want(&c, 0, SC_ART_HOLD_P1) == SC_ART_SHOT_P1 && sc_art_cam_want(&c, 1, SC_ART_HOLD_P1) == SC_ART_SHOT_P1;
        ok &= sc_art_cam_want(&c, 2u + SC_ART_SELECTOR, 0) == SC_ART_SHOT_KO + SC_ART_SELECTOR;   // side B: on the NPC dubbing
        c.fade = 1;
        ok &= sc_art_cam_want(&c, 0, SC_ART_HOLD_P1) == SC_ART_SHOT_KO;                              // a knock-out first
        for (clip = SC_ART_PLAYER1_IDLE; clip <= SC_ART_PLAYER1_ATTACK3; clip++) {
            const sc_art_clip *cl = &SC_ART_CLIP[clip];
            if (cl->seq == 65535u) continue;      // not baked
            for (pos = 0; pos < cl->frame_count; pos++) {
                const uint32_t a0 = sc_art_frame_of(SC_ART_PLAYER1, clip, pos);
                const uint32_t a1 = sc_art_frame_of(SC_ART_PLAYER1, clip, (pos + 1u) % cl->frame_count);
                sc_art_rect d = sc_art_on_screen(sc_art_dirty(a0, a1), v);
                uint32_t nb;
                ok &= d.y0 >= SC_ART_TOP && d.y1 <= (int32_t)SC_ART_HUD_Y;              // rows 26..31 and >= 198 left alone
                for (nb = 0; d.y0 < d.y1; nb++) { sc_art_rect b = sc_art_band(d, d.y0); d.y0 = b.y1;
                    ok &= (uint32_t)((b.x1 - b.x0) * (b.y1 - b.y0)) <= SC_ART_REDRAW_PX; }
                if (nb > bands) bands = nb;
            }
        }
        printf("   art combo zoom: window x %d..%d y %d..%d on Player1's swing x %d..%d y %d..%d; most bands a step %u\n",
               (int)win.x0, (int)win.x1, (int)win.y0, (int)win.y1, (int)cb.x0, (int)cb.x1, (int)cb.y0, (int)cb.y1, (unsigned)bands);
        CHECK("art combo: tiers 1/2/3 (no bank), 3/4/5 (bank); 2x integer shot on Player1; steps <= 7 bands of <= SC_ART_REDRAW_PX",
              ok && bands <= 7u);
    }
    CHECK("art cam: the KO dither keeps about half at 8, its grain finer than a 2x pixel", n8 * 10u > n16 * 4u && n8 * 10u < n16 * 6u && grain > 50);
}

static void test_patrec_crate(void)   // the record crate (patrec.h): fill, the oldest overwritten, slot, clear
{
    static sc_patrec_crate c; static sc_patrec a, b; static uint8_t r[SC_PATREC_MAX]; uint32_t n = 0;
    memset(&a, 0, sizeof a); a.bars = 1, a.bpm = 80;
    for (uint32_t s = 0; s < SC_GROOVE_STEPS; s++) a.bar[0].bass[s] = SC_GB_REST;
    sc_patrec_crate_init(&c);
    CHECK("patrec crate: empty at start; RAM fixed", !sc_patrec_crate_used(&c) && !sc_patrec_crate_get(&c, 0, &n)
          && sizeof c <= 2304u && SC_PATREC_CRATE == 4u);
    int ok = 1;
    for (uint8_t i = 0; i < SC_PATREC_CRATE; i++) {
        a.bpm = (uint8_t)(80 + i); n = sc_patrec_encode(&a, r, sizeof r);
        ok &= sc_patrec_crate_put(&c, SC_PATREC_ANY, r, n) == i;
    }
    CHECK("patrec crate: ANY fills the empty slots in turn", ok && sc_patrec_crate_used(&c) == 0x0Fu);
    a.bpm = 99; n = sc_patrec_encode(&a, r, sizeof r);
    CHECK("patrec crate: full: ANY overwrites the oldest", sc_patrec_crate_put(&c, SC_PATREC_ANY, r, n) == 0);
    CHECK("patrec crate: then the next oldest", sc_patrec_crate_put(&c, SC_PATREC_ANY, r, n) == 1);
    a.bpm = 120; n = sc_patrec_encode(&a, r, sizeof r);
    CHECK("patrec crate: a slot named is overwritten", sc_patrec_crate_put(&c, 2, r, n) == 2);
    const uint8_t *g = sc_patrec_crate_get(&c, 2, &n);
    CHECK("patrec crate: recall decodes what was kept", g && sc_patrec_decode(g, n, &b) == SC_PATREC_OK && b.bpm == 120u && b.bars == 1u);
    CHECK("patrec crate: bad slot or size refused", sc_patrec_crate_put(&c, 4, r, n) < 0 && sc_patrec_crate_put(&c, 0, r, 0) < 0
          && sc_patrec_crate_put(&c, 0, r, SC_PATREC_MAX + 1u) < 0 && !sc_patrec_crate_get(&c, 9, &n));
    sc_patrec_crate_clear(&c, 1);
    CHECK("patrec crate: clear one", sc_patrec_crate_used(&c) == 0x0Du && !sc_patrec_crate_get(&c, 1, &n));
    CHECK("patrec crate: ANY after a clear fills the hole", sc_patrec_crate_put(&c, SC_PATREC_ANY, r, n ? n : 1u) == 1);
    sc_patrec_crate_clear(&c, SC_PATREC_ANY);
    CHECK("patrec crate: clear all", !sc_patrec_crate_used(&c));
}

static void test_plate(void)   // dub plates (patrec.h): the record, its checks, SysEx packing, the groove's handoff
{
    static sc_synth sy; static sc_groove g; static sc_patrec a, b; static uint8_t rec[SC_PATREC_MAX + 8], pk[700], un[SC_PATREC_MAX];
    memset(&a, 0, sizeof a);
    a.bars = 4, a.bpm = 76;
    for (uint32_t i = 0; i < a.bars; i++) {           // an original test plate: a minor i - VII - VI - VII, one drop
        static const uint8_t root[4] = { 33, 31, 29, 31 };
        sc_groove_pat *p = &a.bar[i];
        p->lane[SC_DRUM_KICK] = 0x0100, p->lane[SC_DRUM_SNARE] = 0x0100, p->lane[SC_DRUM_HAT] = 0x5555;
        p->wave = SC_WAVE_SINE, p->skank = 0x1010, p->keys = 0x4444, p->keys_vel = 92, p->gtr = 0x2020;
        for (uint32_t s = 0; s < SC_GROOVE_STEPS; s++) p->bass[s] = SC_GB_REST;
        p->bass[2] = root[i], p->bass[3] = SC_GB_TIE, p->bass[6] = (uint8_t)(root[i] + 7), p->bass[10] = (uint8_t)(SC_GB_SLIDE | (root[i] + 12));
        for (uint32_t h = 0; h < 2u; h++)
            for (uint32_t k = 0; k < 3u; k++)
                p->chord[h][k] = (uint8_t)(root[i] + 24 + 3 * k + (k > 0)), p->keys_chord[h][k] = (uint8_t)(p->chord[h][k] + 12),
                p->gtr_chord[h][k] = (uint8_t)(p->chord[h][k] + 7);
        p->bubble[3] = (uint8_t)(root[i] + 12), p->line[9] = (uint8_t)(root[i] + 24);
    }
    uint32_t n = sc_patrec_encode(&a, rec, sizeof rec);
    CHECK("plate: a 4-bar record is 26 + 4 x 66 + 4 bytes", n == sc_patrec_size(4) && n == 294u && sc_patrec_size(8) == SC_PATREC_MAX && SC_PATREC_MAX == 558u);
    memset(&b, 0, sizeof b);   // (padding alike, for the compare)
    CHECK("plate: decodes back to what was encoded", sc_patrec_decode(rec, n, &b) == SC_PATREC_OK && b.bars == 4u && b.bpm == 76u
          && !memcmp(b.bar, a.bar, 4 * sizeof a.bar[0]));
    CHECK("plate: CRC-32 as zlib's", sc_patrec_crc((const uint8_t *)"123456789", 9) == 0xCBF43926u);
    rec[40] ^= 1u;
    CHECK("plate: a byte changed: refused by the CRC, nothing written", sc_patrec_decode(rec, n, &b) == SC_PATREC_E_CRC && b.bpm == 76u);
    rec[40] ^= 1u;
    CHECK("plate: a short or long record refused", sc_patrec_decode(rec, n - 1, &b) == SC_PATREC_E_SIZE && sc_patrec_decode(rec, 10, &b) == SC_PATREC_E_SIZE);
    a.bar[2].bass[5] = 12;                            // a bass note under 24: refused whole
    n = sc_patrec_encode(&a, rec, sizeof rec);
    CHECK("plate: a field out of range refused, nothing written", sc_patrec_decode(rec, n, &b) == SC_PATREC_E_FIELD && b.bar[2].bass[5] == SC_GB_REST);
    a.bar[2].bass[5] = SC_GB_REST, a.bar[1].chord[1][2] = 0;   // a chord missing a note while the organ plays
    n = sc_patrec_encode(&a, rec, sizeof rec);
    CHECK("plate: a chord short of notes refused", sc_patrec_decode(rec, n, &b) == SC_PATREC_E_FIELD);
    a.bar[1].chord[1][2] = b.bar[1].chord[1][2];
    n = sc_patrec_encode(&a, rec, sizeof rec);
    uint32_t m = sc_patrec_pack7(rec, n, pk), ok7 = 1;
    for (uint32_t i = 0; i < m; i++) ok7 &= pk[i] < 128u;
    CHECK("plate: 7-in-8 packing round trips, every byte under 128", ok7 && m == n + (n + 6u) / 7u
          && sc_patrec_unpack7(pk, m, un, sizeof un) == n && !memcmp(un, rec, n) && !sc_patrec_unpack7(pk, m, un, n - 1));
    sc_synth_init(&sy, 44100); sc_groove_init(&g, sy.inc_tab, 44100);
    CHECK("plate: none in: the plate pattern not taken", (sc_groove_set_pat(&g, SC_GROOVE_REC), g.pat == SC_GROOVE_PATS - 1u));
    sc_groove_set_pat(&g, SC_GROOVE_ONE_DROP);
    CHECK("plate: the groove still: taken at once, selected", sc_groove_rec(&g, b.bar, b.bars) && (sc_groove_tick(&g, 0), g.rec == b.bar)
          && g.rec_bars == 4u && g.pat == SC_GROOVE_REC && !g.rec_req);
    sc_groove_start(&g, 1000);
    uint32_t t, bass_at_bar[4] = {0}, ok = 1;
    for (t = 1000; t < 1000 + 4u * SC_GROOVE_STEPS * SC_GROOVE_STEP_TICKS; t++) {
        sc_groove_tick(&g, t);
        const uint32_t st = (t - 1000) / SC_GROOVE_STEP_TICKS;
        if (st % SC_GROOVE_STEPS == 2u && (t - 1000) % SC_GROOVE_STEP_TICKS == 0u) bass_at_bar[st / SC_GROOVE_STEPS] = g.bass.note;
    }
    for (uint32_t i = 0; i < 4u; i++) ok &= bass_at_bar[i] == b.bar[i].bass[2];
    CHECK("plate: its bars in turn (each bar's own bass)", ok);
    CHECK("plate: a second request while one waits is refused", sc_groove_rec(&g, a.bar, 2) && !sc_groove_rec(&g, b.bar, 4));
    for (; (t - 1000) % (SC_GROOVE_STEPS * SC_GROOVE_STEP_TICKS) != SC_GROOVE_STEP_TICKS; t++) sc_groove_tick(&g, t);
    CHECK("plate: playing, taken at the bar line", g.rec == a.bar && g.rec_bars == 2u && !g.rec_req);
    sc_groove_set_pat(&g, SC_GROOVE_STEPPERS);
    CHECK("plate: the pattern CC chooses a built-in; the plate is kept", g.pat == SC_GROOVE_STEPPERS && g.rec == a.bar
          && (sc_groove_set_pat(&g, SC_GROOVE_REC), g.pat == SC_GROOVE_REC));
}

static void space_wash(uint8_t space, int32_t pk[3], uint32_t *clips)   // a chord through every send at full, then its tail
{   // pk: the output's peak 1..2 s, 3..4 s and 9..10 s after the release
    static sc_midi_router r; static sc_engine en; int16_t out[SC_BLOCK];
    sc_midi_init(&r, 0x07u, 0u, 0xFFFFu);
    sc_engine_init(&en, 44100, 12000, &r.in, 0, dub_buf, SC_DUB_SEND_BYTES / 2);
    sc_engine_attach_reverb(&en, fx_buf, rv_pre);
    #define CCW(cc, v) sc_midi_ingress(&r, SC_PORT_USB, en.clock.tick, 0xB9, (cc), (v))
    CCW(SC_CC_ECHO_SEND, 127); CCW(SC_CC_ECHO_FB, 60); CCW(SC_CC_REVERB_SEND, 127); CCW(SC_CC_REVERB_DECAY, 127); CCW(SC_CC_SPACE, space);
    #undef CCW
    for (uint8_t nt = 57; nt < 64; nt += 3) { sc_event on = { 0, SC_EV_NOTE_ON, 0, 0, nt, 127, SC_TRACK_SYNTH }; sc_evq_push(&r.in, &on); }
    for (uint32_t b = 0; b < 44100u / 2u / SC_BLOCK; b++) sc_engine_render(&en, out, SC_BLOCK);
    for (uint8_t nt = 57; nt < 64; nt += 3) { sc_event off = { en.clock.tick, SC_EV_NOTE_OFF, 0, 0, nt, 0, SC_TRACK_SYNTH }; sc_evq_push(&r.in, &off); }
    pk[0] = pk[1] = pk[2] = 0;
    for (uint32_t b = 0; b < 10u * 44100u / SC_BLOCK; b++) {
        sc_engine_render(&en, out, SC_BLOCK);
        const uint32_t sec = b * SC_BLOCK / 44100u, w = sec == 1u ? 0u : sec == 3u ? 1u : sec == 9u ? 2u : 3u;
        if (w < 3u) for (uint32_t i = 0; i < SC_BLOCK; i++) { int32_t a = out[i] < 0 ? -out[i] : out[i]; if (a > pk[w]) pk[w] = a; }
    }
    *clips = en.bus.clips;
}
static void test_space_wash(void)   // SPACE 127 over every send at full: a longer wash, no runaway, no clipping
{
    int32_t dry[3], wash[3]; uint32_t c0, c1;
    space_wash(0, dry, &c0); space_wash(127, wash, &c1);
    printf("   SPACE wash: peaks 1-2 / 3-4 / 9-10 s after: SPACE 0 %d / %d / %d, SPACE 127 %d / %d / %d; clips %u / %u\n",
           dry[0], dry[1], dry[2], wash[0], wash[1], wash[2], c0, c1);
    CHECK("SPACE 127: a longer tail than the knobs alone (3-4 s)", wash[1] > dry[1]);
    CHECK("SPACE 127: the wash dies away (9-10 s under a quarter of 1-2 s: no runaway)", wash[2] * 4 < wash[0]);
    CHECK("SPACE 127: no bus clipping with every send at full", c1 == 0u);
}

static void test_home_art(void)   // the Home scene's run-length blobs (home_art.h): rows new in order, or an earlier row's runs
{                                 // (a frame's pixels stored once: a box with an earlier box's blob has its size)
    uint32_t k, j, y, ok = 1, off = 0, shared = 0, reused = 0;
    for (k = 0; k <= SC_HOME_FRAMES; k++) {
        const sc_art_frame *a = k < SC_HOME_FRAMES ? &SC_HOME_FRAME[k] : &SC_HOME_BG_FRAME;
        const uint8_t *b = k < SC_HOME_FRAMES ? SC_HOME_SPR + a->off : SC_HOME_BG;
        uint32_t end = 2u * a->h, again = 0;
        if (k < SC_HOME_FRAMES && a->off != off) {
            for (j = 0; j < k; j++) again |= SC_HOME_FRAME[j].off == a->off && SC_HOME_FRAME[j].w == a->w && SC_HOME_FRAME[j].h == a->h;
            ok &= again && a->off < off;
            reused++;
            continue;
        }
        for (y = 0; y < a->h; y++) {
            uint32_t p = b[2u * y] | (uint32_t)b[2u * y + 1u] << 8, x = 0, earlier = 0;
            for (j = 0; j < y; j++) earlier |= p == (b[2u * j] | (uint32_t)b[2u * j + 1u] << 8);
            if (p != end) { ok &= earlier; shared++; continue; }   // a repeat: the earlier row's runs
            while (x < a->w) x += (b[p++] >> 4) + 1u;
            ok &= x == a->w;
            end = p;
        }
        if (k < SC_HOME_FRAMES) off += end; else ok &= end == sizeof SC_HOME_BG;
    }
    for (k = 0; k < SC_HOME_FRAMES; k++)   // on the screen under the header; only the walk-in's right edge off it
        ok &= SC_HOME_FRAME[k].y >= SC_ART_TOP && SC_HOME_FRAME[k].y + SC_HOME_FRAME[k].h <= 240u && SC_HOME_FRAME[k].x < SC_ART_W;
    for (k = SC_HOME_TURNAROUND; k < SC_HOME_SEQ_LEN; k++) ok &= sc_home_box(k).x1 <= (int32_t)SC_ART_W && SC_HOME_FRAME[SC_HOME_SEQ[k]].x + SC_HOME_FRAME[SC_HOME_SEQ[k]].w <= SC_ART_W;
    ok &= sc_home_box(0).x1 == (int32_t)SC_ART_W && SC_HOME_FRAME[SC_HOME_SEQ[0]].x + SC_HOME_FRAME[SC_HOME_SEQ[0]].w > SC_ART_W;
    printf("   home art: %u rows shared, %u boxes reusing a blob; the art in all %u B of SC_ART_BYTES %u B\n", shared, reused,
           (unsigned)(sizeof SC_ART_BG + sizeof SC_ART_SPR + sizeof SC_ART_FRAME + sizeof SC_ART_CLIP + sizeof SC_ART_SEQ + sizeof SC_ART_IDLE
                      + sizeof SC_ART_PAL + sizeof SC_ART_PAL_DIM + sizeof SC_HOME_BG + sizeof SC_HOME_SPR + sizeof SC_HOME_FRAME
                      + sizeof SC_HOME_SEQ + sizeof SC_GEST_ICON), (unsigned)SC_ART_BYTES);
    CHECK("home art: rows in order or an earlier row's runs, each filling its row; blobs end to end (the walk's shared); boxes on the screen",
          ok && off == sizeof SC_HOME_SPR && shared > 0u && reused > 0u);
}

static void test_home_clips(void)   // Player1's clips at home (art.h sc_home_next)
{
    uint32_t p = 0, i, ok = 1;
    for (i = 0; i < SC_HOME_STANDING; i++) { ok &= sc_home_next(i, 0, 0) == i + 1u && sc_home_next(i, 1, 1) == i + 1u; }
    CHECK("home clips: WALKING_NW, then TURNAROUND, into STANDING, music or not, touched or not", ok && sc_home_clip(0) == 0u
          && sc_home_clip(SC_HOME_TURNAROUND) == 1u && sc_home_clip(SC_HOME_STANDING) == 2u && sc_home_clip(SC_HOME_SITDOWN) == 3u
          && sc_home_clip(SC_HOME_SITTING) == 4u && sc_home_clip(SC_HOME_SIT_PUSHBUTTON) == 5u && sc_home_clip(SC_HOME_SEQ_LEN - 1u) == 5u);
    for (p = SC_HOME_STANDING, i = 0; i < 3u * (SC_HOME_SITDOWN - SC_HOME_STANDING); i++) { p = sc_home_next(p, 0, i & 1u); ok &= sc_home_clip(p) == 2u; }
    CHECK("home clips: STANDING loops in silence (a touch changes nothing)", ok && sc_home_next(SC_HOME_SITDOWN - 1u, 0, 0) == SC_HOME_STANDING);
    ok = sc_home_next(SC_HOME_STANDING, 1, 0) == SC_HOME_STANDING + 1u && sc_home_next(SC_HOME_SITDOWN - 1u, 1, 0) == SC_HOME_SITDOWN;
    for (p = SC_HOME_SITDOWN; p < SC_HOME_SITTING; p++) ok &= sc_home_next(p, 1, 1) == p + 1u;
    CHECK("home clips: music: STANDING to its last step, then SITDOWN into SITTING (a touch waits for SITTING)", ok);
    ok = 1;
    for (p = SC_HOME_SITTING, i = 0; i < 3u * (SC_HOME_SIT_PUSHBUTTON - SC_HOME_SITTING); i++) { p = sc_home_next(p, 1, 0); ok &= sc_home_clip(p) == 4u; }
    CHECK("home clips: SITTING loops while the music plays", ok && sc_home_next(SC_HOME_SIT_PUSHBUTTON - 1u, 1, 0) == SC_HOME_SITTING);
    ok = sc_home_next(SC_HOME_SITTING + 2u, 1, 1) == SC_HOME_SIT_PUSHBUTTON;
    for (p = SC_HOME_SIT_PUSHBUTTON; p + 1u < SC_HOME_SEQ_LEN; p++) ok &= sc_home_next(p, 1, 0) == p + 1u && sc_home_next(p, 0, 0) == p + 1u;
    ok &= sc_home_next(SC_HOME_SEQ_LEN - 1u, 1, 0) == SC_HOME_SITTING && sc_home_next(SC_HOME_SEQ_LEN - 1u, 1, 1) == SC_HOME_SIT_PUSHBUTTON
          && sc_home_next(SC_HOME_SEQ_LEN - 1u, 0, 1) == SC_HOME_SITTING;
    CHECK("home clips: a touch: SIT_PUSHBUTTON once through, then SITTING (again while still touched)", ok);
    ok = sc_home_next(SC_HOME_SITTING + 1u, 0, 0) == SC_HOME_SITTING + 2u && sc_home_next(SC_HOME_SIT_PUSHBUTTON - 1u, 0, 0) == SC_HOME_SITTING - 1u;
    for (p = SC_HOME_SITTING - 1u, i = 0; p > SC_HOME_SITDOWN && i < 40u; i++) { uint32_t q = sc_home_next(p, 0, 0); ok &= q == p - 1u; p = q; }
    CHECK("home clips: silence: SITTING's loop finished, SITDOWN backwards, STANDING", ok && sc_home_next(SC_HOME_SITDOWN, 0, 0) == SC_HOME_STANDING
          && sc_home_next(SC_HOME_SITDOWN + 1u, 0, 1) == SC_HOME_SITDOWN && sc_home_next(SC_HOME_SITDOWN + 1u, 1, 0) == SC_HOME_SITDOWN + 2u);
    ok = sc_home_step_ms(12000) == 250u && sc_home_step_ms(15000) == 200u && sc_home_step_ms(7500) == 320u && sc_home_step_ms(30000) == 100u
         && sc_home_step_ms(60000) == 80u && sc_home_step_ms(0) == SC_HOME_FRAME_MS
         && sc_home_due_ms(0, 12000) == SC_HOME_WALK_MS && sc_home_due_ms(SC_HOME_STANDING - 1u, 7500) == SC_HOME_WALK_MS
         && sc_home_due_ms(SC_HOME_STANDING, 12000) == 250u
         // the stage's idle / groove loops (5 frames) once in two beats: 200 ms at 120 BPM (the old fixed pace), 320 at 75
         && sc_art_beat_step_ms(12000, 5, SC_ART_LOOP_BEATS) == 200u && sc_art_beat_step_ms(7500, 5, SC_ART_LOOP_BEATS) == 320u
         && sc_art_beat_step_ms(6000, 5, SC_ART_LOOP_BEATS) == SC_ART_LOOP_MS_MAX;
    CHECK("home clips: a step 2 beats / 4 at the clock's tempo (80 .. 320 ms); the walk-in and the turn at SC_HOME_WALK_MS", ok);
    ok = sc_home_loop_at(SC_HOME_SITTING + 2u, 0, 1, 0) == SC_HOME_SITTING && sc_home_loop_at(SC_HOME_SITTING, 47, 1, 0) == SC_HOME_SIT_PUSHBUTTON - 1u
         && sc_home_loop_at(SC_HOME_SITTING, 48 * 7 + 24, 1, 0) == SC_HOME_SITTING + 2u;
    ok &= sc_home_loop_at(SC_HOME_SITTING, 5, 1, 1) == SC_HOME_SEQ_LEN && sc_home_loop_at(SC_HOME_SIT_PUSHBUTTON, 5, 1, 0) == SC_HOME_SEQ_LEN
          && sc_home_loop_at(SC_HOME_SITTING, 5, 0, 0) == SC_HOME_SEQ_LEN && sc_home_loop_at(SC_HOME_STANDING, 5, 1, 0) == SC_HOME_SEQ_LEN
          && sc_home_loop_at(SC_HOME_SITDOWN, 5, 1, 0) == SC_HOME_SEQ_LEN;
    CHECK("home clips: SITTING once in two beats, locked to the clock; a touch, silence or another clip left to the steps", ok);
}

static void test_gesture(void)   // HOME's gestures (gesture.h): classification, beat-phase tiers, cooldowns, combos
{
    static sc_gest g; sc_gest_hit h;
    CHECK("gest timing: on the beat / offbeat PERFECT", sc_gest_timing(0) == SC_GT_PERFECT && sc_gest_timing(12) == SC_GT_PERFECT && sc_gest_timing(23) == SC_GT_PERFECT && sc_gest_timing(2) == SC_GT_PERFECT);
    CHECK("gest timing: the grace window GOOD", sc_gest_timing(3) == SC_GT_GOOD && sc_gest_timing(4) == SC_GT_GOOD && sc_gest_timing(20) == SC_GT_GOOD);
    CHECK("gest timing: off the grid LOOSE", sc_gest_timing(6) == SC_GT_LOOSE && sc_gest_timing(17) == SC_GT_LOOSE && sc_gest_timing(18) == SC_GT_LOOSE);
    sc_gest_init(&g);
    CHECK("gest: an unwatched CC is nothing", !sc_gest_cc(&g, 7, 127, 100, 0) && !sc_gest_take(&g, &h));
    CHECK("gest: a kill is a DROP-OUT (x1.5)", sc_gest_cc(&g, SC_CC_ISO_SUB, 127, 1000, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_DROPOUT && h.block == SC_GB_TAKEAWAY && h.timing == SC_GT_PERFECT && h.points == 150 && !h.combo);
    CHECK("gest: its release a SLAM BACK (x1.0)", sc_gest_cc(&g, SC_CC_ISO_SUB, 0, 1500, 3) && sc_gest_take(&g, &h) && h.move == SC_GM_SLAM_BACK && h.block == SC_GB_RESET && h.chain == 2u && h.mult == 5u && h.points == 125);
    CHECK("gest: taken once", !sc_gest_take(&g, &h));
    CHECK("gest: the same move inside its cooldown not scored", !sc_gest_cc(&g, SC_CC_ISO_BASS, 127, 1600, 0) && g.spam == 1u && g.score == 275u);
    CHECK("gest: after the cooldown it scores again", !sc_gest_cc(&g, SC_CC_ISO_BASS, 0, 1700, 0) && sc_gest_cc(&g, SC_CC_ISO_SUB, 127, 2600, 6) && sc_gest_take(&g, &h) && h.move == SC_GM_DROPOUT && h.timing == SC_GT_LOOSE && h.chain == 3u && h.points == 75);
    sc_gest_init(&g);
    CHECK("gest: a knob's first value is where it is", !sc_gest_cc(&g, SC_CC_HPF, 100, 0, 0));
    sc_gest_init(&g);
    sc_gest_cc(&g, SC_CC_HPF, 0, 0, 0); sc_gest_cc(&g, SC_CC_HPF, 30, 100, 0);
    CHECK("gest: an HPF up fast is an HPF SWEEP", sc_gest_cc(&g, SC_CC_HPF, 60, 200, 6) && sc_gest_take(&g, &h) && h.move == SC_GM_HPF_SWEEP && h.points == 100);
    sc_gest_cc(&g, SC_CC_HPF, 0, 3000, 0); sc_gest_cc(&g, SC_CC_HPF, 20, 4000, 0); sc_gest_cc(&g, SC_CC_HPF, 40, 5000, 0); sc_gest_cc(&g, SC_CC_HPF, 60, 6000, 0);
    CHECK("gest: an HPF up slowly is not", !sc_gest_take(&g, &h));
    sc_gest_init(&g);
    sc_gest_cc(&g, SC_CC_ECHO_SEND, 10, 0, 0);
    CHECK("gest: the echo send's spike waits for its release", !sc_gest_cc(&g, SC_CC_ECHO_SEND, 70, 100, 12) && !sc_gest_cc(&g, SC_CC_ECHO_SEND, 100, 200, 5));
    CHECK("gest: ...released: an ECHO THROW timed on its onset", sc_gest_cc(&g, SC_CC_ECHO_SEND, 20, 600, 7) && sc_gest_take(&g, &h) && h.move == SC_GM_ECHO_THROW && h.block == SC_GB_THROW && h.timing == SC_GT_PERFECT && h.points == 300);
    CHECK("gest: a short siren press is a SIREN STAB", !sc_gest_cc(&g, SC_CC_DSIREN, 127, 5000, 1) && sc_gest_cc(&g, SC_CC_DSIREN, 0, 5300, 9) && sc_gest_take(&g, &h) && h.move == SC_GM_SIREN_STAB && h.timing == SC_GT_PERFECT);
    CHECK("gest: a held siren (a wail) is not", !sc_gest_cc(&g, SC_CC_DSIREN, 127, 9000, 1) && !sc_gest_cc(&g, SC_CC_DSIREN, 0, 10000, 0));
    sc_gest_cc(&g, SC_CC_ECHO_RATE, 64, 20000, 0);
    CHECK("gest: a rate glide either way is a TAPE GLIDE", sc_gest_cc(&g, SC_CC_ECHO_RATE, 30, 20400, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_TAPE_GLIDE && h.block == SC_GB_WARP);
    sc_gest_init(&g);
    sc_gest_cc(&g, SC_CC_ISO_SUB, 127, 1000, 0); sc_gest_take(&g, &h);
    sc_gest_cc(&g, SC_CC_ECHO_PUSH, 127, 1500, 0); sc_gest_cc(&g, SC_CC_ECHO_PUSH, 0, 1700, 0);   // a single, untaken
    sc_gest_cc(&g, SC_CC_DSIREN, 127, 2500, 0);
    CHECK("gest: drop, throw, back in: a TUBBY SPECIAL preempts the single", sc_gest_cc(&g, SC_CC_DSIREN, 0, 2600, 0) && g.out.move == SC_GM_TUBBY && g.out.combo && g.out.chain == 3u && g.out.points == 1350 && g.combos == 1u);
    CHECK("gest: an untaken combo is not covered by a single (still scored)", !sc_gest_cc(&g, SC_CC_REWIND, 127, 2800, 0) && g.out.move == SC_GM_TUBBY && g.out.chain == 4u && g.score == 150u + 375u + 1350u + 262u);
    CHECK("gest: the combo taken, then nothing", sc_gest_take(&g, &h) && h.move == SC_GM_TUBBY && !sc_gest_take(&g, &h));
    sc_gest_init(&g);
    sc_gest_cc(&g, SC_CC_DSIREN, 127, 1000, 0); sc_gest_cc(&g, SC_CC_DSIREN, 0, 1100, 0);
    CHECK("gest: siren then pull-up: a SOUND SYSTEM WHEEL", sc_gest_cc(&g, SC_CC_REWIND, 127, 2000, 12) && sc_gest_take(&g, &h) && h.move == SC_GM_WHEEL && h.combo && h.chain == 2u && h.points == 1500);
    sc_gest_cc(&g, SC_CC_REWIND, 0, 2100, 0);
    sc_gest_cc(&g, SC_CC_DSIREN, 127, 3700, 0); sc_gest_cc(&g, SC_CC_DSIREN, 0, 3800, 0);
    CHECK("gest: a combo again inside its cooldown: singles", sc_gest_cc(&g, SC_CC_REWIND, 127, 4100, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_PULL_UP && !h.combo);
    sc_gest_init(&g);
    sc_gest_cc(&g, SC_CC_REVERB_THROW, 127, 1000, 0); sc_gest_cc(&g, SC_CC_REVERB_THROW, 0, 1400, 0); sc_gest_cc(&g, SC_CC_PHASER_DEPTH, 0, 1500, 0);
    CHECK("gest: a splash into the phaser: a BLACK ARK SPIRAL", sc_gest_cc(&g, SC_CC_PHASER_DEPTH, 90, 2200, 3) && sc_gest_take(&g, &h) && h.move == SC_GM_BLACK_ARK && h.combo && h.timing == SC_GT_GOOD && h.points == 875);
    sc_gest_init(&g);
    sc_gest_cc(&g, SC_CC_DSIREN, 127, 1000, 0); sc_gest_cc(&g, SC_CC_DSIREN, 0, 1100, 0);
    CHECK("gest: a combo's steps past its window are singles", sc_gest_cc(&g, SC_CC_REWIND, 127, 4200, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_PULL_UP);
    sc_gest_init(&g);
    { uint32_t t = 1000, i, ok = 1;   // a chain: x0.25 a hit, to x3.0; broken by a gap past SC_GEST_CHAIN_MS
      for (i = 0; i < 12u; i++, t += 2000u) { sc_gest_cc(&g, SC_CC_ISO_SUB, i & 1u ? 0 : 127, t, 0); sc_gest_take(&g, &h); ok &= h.chain == i + 1u && h.mult == (i < 8u ? 4u + i : 12u); }
      ok &= h.points == 100u * 3u * 12u / 8u;
      sc_gest_cc(&g, SC_CC_ISO_SUB, 127, t + SC_GEST_CHAIN_MS, 0); sc_gest_take(&g, &h);
      CHECK("gest: the chain's HITS and multiplier (x1.0 .. x3.0), reset by a gap", ok && h.chain == 1u && h.mult == 4u && h.points == 150u);
      CHECK("gest: a new chain's score starts from 0 (the trick's own)", g.score == 150u); }
    sc_gest_init(&g); sc_gest_round(&g, 1);
    { uint32_t t = 1000, i, pt[4] = {0}, n = 0;   // CLASH's rules: 3 a round, each repeat at half; a new round from 0
      for (i = 0; i < 8u; i++, t += 2000u) if (sc_gest_cc(&g, SC_CC_ISO_SUB, i & 1u ? 0 : 127, t, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_DROPOUT && n < 4u) pt[n++] = h.points;
      CHECK("gest: CLASH: a move 3 times a round, each repeat at half (x1.25 .. on the chain)", n == 3u && pt[0] == 150u && pt[1] == 225u / 2u && pt[2] == 300u / 4u && g.refused == 2u);
      sc_gest_round(&g, 1);
      CHECK("gest: CLASH: a new round, the move scores again", sc_gest_cc(&g, SC_CC_ISO_SUB, 127, t + 3000u, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_DROPOUT && h.points == 150u);
      sc_gest_round(&g, 0);
      for (i = 0, n = 0; i < 10u; i++) { t += 4000u; n += sc_gest_cc(&g, SC_CC_ISO_SUB, i & 1u ? 127 : 0, t, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_DROPOUT && h.points == 150u; }
      CHECK("gest: HOME (rules off): free play, no cap, no halving", n == 5u); }
    CHECK("gest: names and tags", !strcmp(sc_gest_name(SC_GM_TUBBY), "TUBBY SPECIAL") && !strcmp(sc_gest_tag(SC_GM_BLACK_ARK), "LEE PERRY") && !strcmp(sc_gest_tag(SC_GM_DROPOUT), "TAKEAWAY") && sc_gest_name(200)[0] == 0);
}

static void test_gest_catalog(void)   /* gesture.h: the 46-technique catalog, the metric phase, the 8 new combos */
{
    static sc_gest g; sc_gest_hit h;
    uint32_t i, n[3] = {0};
    for (i = 1; i <= SC_GT_N; i++) n[sc_gest_tech_status((uint8_t)i)] += sc_gest_tech_name((uint8_t)i)[0] != 0;
    CHECK("cat: 46 named: 19 live, 25 aliased, 2 stubbed", n[SC_GT_ST_LIVE] == 19u && n[SC_GT_ST_ALIAS] == 25u && n[SC_GT_ST_STUB] == 2u && !sc_gest_tech_name(SC_GT_N + 1u)[0]);
    CHECK("cat: blocks and target phases", sc_gest_tech_block(1) == SC_GB_TAKEAWAY && sc_gest_tech_block(46) == SC_GB_RESET && sc_gest_tech_phase(9) == SC_GP_B1 && sc_gest_tech_phase(20) == SC_GP_AND);
    sc_gest_init(&g);
    sc_gest_bar(&g, 0, 12000); i = g.grace; sc_gest_bar(&g, 0, 7500);
    CHECK("cat: the grace ~100 ms in ticks (120 BPM 5, 75 BPM 3), clamped; no tempo: GOOD's", i == 5u && g.grace == 3u && (sc_gest_bar(&g, 0, 30000), g.grace == SC_GEST_GRACE_MAX) && (sc_gest_bar(&g, 0, 0), g.grace == SC_GEST_GOOD_TICKS));
    CHECK("cat: the phase: on a beat, early for the next, the &, off the grid, unknown", sc_gest_phase(1, 0, 4) == SC_GP_B1 && sc_gest_phase(1, 23, 4) == SC_GP_B2 && sc_gest_phase(4, 22, 4) == SC_GP_B1 && sc_gest_phase(2, 12, 4) == SC_GP_AND && !sc_gest_phase(2, 6, 4) && !sc_gest_phase(0, 0, 4));
    sc_gest_init(&g);
    CHECK("cat: no bar: the canonical technique, no phase bonus (as before)", sc_gest_cc(&g, SC_CC_ISO_SUB, 127, 1000, 0) && sc_gest_take(&g, &h) && h.tech == 1u && !h.phase && h.points == 150u);
    sc_gest_init(&g); sc_gest_bar(&g, 0, 12000);
    CHECK("cat: a kill on 1: DROP-OUT on its beat (x1.25)", sc_gest_cc(&g, SC_CC_ISO_SUB, 127, 1000, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_DROPOUT && h.tech == 1u && h.phase && h.points == 187u);
    sc_gest_bar(&g, 2, 12000);
    CHECK("cat: ...the weight back on 3: ONE-DROP ACCENT", sc_gest_cc(&g, SC_CC_ISO_SUB, 0, 1500, 1) && sc_gest_take(&g, &h) && h.move == SC_GM_SLAM_BACK && h.tech == 43u && h.phase && h.points == 233u);
    sc_gest_bar(&g, 3, 12000);
    CHECK("cat: a kill on 4: DEAD-AIR DROP", sc_gest_cc(&g, SC_CC_ISO_BASS, 127, 4000, 0) && sc_gest_take(&g, &h) && h.tech == 27u && h.phase);
    CHECK("cat: a strip held past a bar: VERSION BREAK", sc_gest_cc(&g, SC_CC_ISO_BASS, 0, 7000, 7) && sc_gest_take(&g, &h) && h.tech == 18u);
    CHECK("cat: a band kill: KILL-MELODY", sc_gest_cc(&g, SC_CC_ISO_MIDS, 127, 9000, 7) && sc_gest_take(&g, &h) && h.tech == 38u && h.move == SC_GM_DROPOUT);
    sc_gest_init(&g); sc_gest_bar(&g, 1, 12000);
    CHECK("cat: a kill on the &: MICRO-STUTTER", sc_gest_cc(&g, SC_CC_ISO_SUB, 127, 1000, 11) && sc_gest_take(&g, &h) && h.tech == 20u && h.phase);
    sc_gest_init(&g);
    sc_gest_cc(&g, SC_CC_REVERB_DECAY, 10, 0, 0); sc_gest_cc(&g, SC_CC_REVERB_DECAY, 70, 100, 0);
    CHECK("cat: the spring's decay bumped and back: SPRING KICK", sc_gest_cc(&g, SC_CC_REVERB_DECAY, 20, 500, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_SPRING_SPLASH && h.tech == 17u);
    sc_gest_init(&g); sc_gest_cc(&g, SC_CC_ECHO_HEADS, 16, 1000, 0);
    CHECK("cat: the heads stepped: MULTI-HEAD GALLOP (a warp)", sc_gest_cc(&g, SC_CC_ECHO_HEADS, 48, 1200, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_TAPE_GLIDE && h.tech == 45u && h.block == SC_GB_WARP);
    sc_gest_init(&g);
    sc_gest_cc(&g, SC_CC_ISO_SUB, 127, 1000, 0); sc_gest_cc(&g, SC_CC_ECHO_HOLD, 127, 1500, 0); sc_gest_cc(&g, SC_CC_ECHO_HOLD, 0, 2000, 0);
    CHECK("cat: mute, the tail choked, slam: DEAD-AIR AMBUSH", sc_gest_cc(&g, SC_CC_ISO_SUB, 0, 2500, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_DEAD_AIR && h.combo && h.tech == 18u - 9u);
    sc_gest_init(&g);
    sc_gest_cc(&g, SC_CC_ISO_SUB, 127, 1000, 0); sc_gest_cc(&g, SC_CC_ECHO_PUSH, 127, 3000, 0); sc_gest_cc(&g, SC_CC_ECHO_PUSH, 0, 3200, 0);
    CHECK("cat: the TUBBY's shape held past its window: VERSION ARCH", sc_gest_cc(&g, SC_CC_ISO_SUB, 0, 5500, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_VERSION && h.combo);
    sc_gest_init(&g);
    sc_gest_cc(&g, SC_CC_ISO_SUB, 127, 1000, 0); sc_gest_cc(&g, SC_CC_ECHO_PUSH, 127, 1500, 0); sc_gest_cc(&g, SC_CC_ECHO_PUSH, 0, 1700, 0);
    sc_gest_cc(&g, SC_CC_DSIREN, 127, 2500, 0); sc_gest_cc(&g, SC_CC_DSIREN, 0, 2600, 0);
    CHECK("cat: TUBBY SPECIAL unchanged", g.out.move == SC_GM_TUBBY && g.out.points == 1350u);
    sc_gest_cc(&g, SC_CC_REVERB_THROW, 127, 3000, 0);
    CHECK("cat: ...answered by the spring: TUBBY QA (upgrades the untaken special)", sc_gest_cc(&g, SC_CC_REVERB_THROW, 0, 3200, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_TUBBY_QA && g.combos == 2u);
    sc_gest_init(&g);
    sc_gest_cc(&g, SC_CC_REVERB_THROW, 127, 1000, 0); sc_gest_cc(&g, SC_CC_REVERB_THROW, 0, 1400, 0); sc_gest_cc(&g, SC_CC_PHASER_DEPTH, 0, 1500, 0);
    CHECK("cat: BLACK ARK SPIRAL unchanged", sc_gest_cc(&g, SC_CC_PHASER_DEPTH, 90, 2200, 3) && sc_gest_take(&g, &h) && h.move == SC_GM_BLACK_ARK && h.points == 875u);
    sc_gest_cc(&g, SC_CC_ISO_SUB, 127, 2600, 0); sc_gest_take(&g, &h);
    CHECK("cat: ...a kill and the slam: BERLIN DUB CLOUD", sc_gest_cc(&g, SC_CC_ISO_SUB, 0, 3200, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_BERLIN && h.combo);
    sc_gest_init(&g);
    sc_gest_cc(&g, SC_CC_ISO_SUB, 127, 1000, 0); sc_gest_cc(&g, SC_CC_ECHO_PUSH, 127, 1500, 0); sc_gest_cc(&g, SC_CC_ECHO_PUSH, 0, 1700, 0);
    sc_gest_cc(&g, SC_CC_REVERB_THROW, 127, 2000, 0); sc_gest_cc(&g, SC_CC_REVERB_THROW, 0, 2200, 0); sc_gest_cc(&g, SC_CC_DSIREN, 127, 2800, 0);
    CHECK("cat: empty 1, throw + spring, siren: ONE-DROP HAMMER", sc_gest_cc(&g, SC_CC_DSIREN, 0, 2900, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_ONE_DROP && h.tech == 7u);
    sc_gest_init(&g);
    sc_gest_cc(&g, SC_CC_ECHO_RATE, 64, 0, 0); sc_gest_cc(&g, SC_CC_ECHO_RATE, 20, 500, 0);
    sc_gest_cc(&g, SC_CC_ECHO_HOLD, 127, 1000, 0); sc_gest_cc(&g, SC_CC_ECHO_HOLD, 0, 1500, 0); sc_gest_cc(&g, SC_CC_ECHO_RATE, 64, 2500, 0);
    CHECK("cat: glide, freeze, glide back: METRIC FLIP", sc_gest_take(&g, &h) && h.move == SC_GM_METRIC_FLIP && h.combo);
    sc_gest_init(&g); sc_gest_round(&g, 1);
    { uint32_t t = 1000, k, c = 0;
      for (k = 0; k < 5u; k++, t += 7000u) {
          sc_gest_cc(&g, SC_CC_ISO_SUB, 127, t, 0); sc_gest_cc(&g, SC_CC_ECHO_HOLD, 127, t + 500u, 0); sc_gest_cc(&g, SC_CC_ECHO_HOLD, 0, t + 1000u, 0);
          c += sc_gest_cc(&g, SC_CC_ISO_SUB, 0, t + 1500u, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_DEAD_AIR; sc_gest_take(&g, &h); }
      CHECK("cat: CLASH: a new combo capped at 3 a round", c == 3u && g.uses[SC_GM_DEAD_AIR] == 3u); }
    CHECK("cat: the new combos' names", !strcmp(sc_gest_name(SC_GM_ONE_DROP), "ONE-DROP HAMMER") && !strcmp(sc_gest_name(SC_GM_WHEEL), "SOUND SYSTEM WHEEL") && SC_GM_TUBBY == 12 && SC_GM_WHEEL == 14);
}

// Speech callouts (speech_cfg.h; the fixture's hand-made clips, run_tests.sh SC_SPEECH_HDR): the queue (one pending,
// on the beat, the cooldown, no repeat unless forced), held through a pull-up, BT ducked as the groove, ABORT / panic
static void test_callouts(void)
{
    static sc_midi_router r; static sc_engine e; static int16_t ring[2 * 4096]; static sc_btin bt; int16_t out[SC_BLOCK];
    sc_bank none; sc_bank_load(&none, 0, 0);
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); sc_engine_bank(&e, &none);
    sc_btin_init(&bt, ring, 4096); sc_engine_attach_btin(&e, &bt); bt_feed(&bt, 2048); tune_run(&e, out, 200, 1);
    sc_speech_test_table(sc_test_calls);
#define CO(id, f) do { sc_event ev_ = { e.clock.tick, SC_EV_CALLOUT, 0, 0, (id), (f), SC_TRACK_GLOBAL }; sc_evq_push(&r.in, &ev_); } while (0)
#define UNTIL(cond, max) do { for (uint32_t n_ = 0; n_ < (max) && !(cond); n_++) tune_run(&e, out, 1, 1); } while (0)
    CHECK("callout: the fixture bakes some ids; 0, unbaked, out of range none",
          sc_speech_baked(SC_CALL_FORWARD) && !sc_speech_baked(SC_CALL_TUBBY) && !sc_speech_baked(0) && !sc_speech_baked(SC_CALL_N) && !sc_speech_baked(255));
    CO(SC_CALL_TUBBY, 1); CO(200, 1); tune_run(&e, out, 4, 1);   /* (TUBBY: no words, no sfx; BOOM has the ricochet) */
    CHECK("callout: unbaked / out-of-range ids are no-ops", !e.co_id && sc_speech_quiet(&e.speech) && !e.co_said);
    // a round's start (the clash's cue) says FORWARD, on a beat
    ho_cmd(&r, &e, SC_CLASH_START); UNTIL(e.clash.state == SC_CLASH_PLAYING, 20000u);
    UNTIL(e.co_said, 4000u);
    CHECK("callout: a round's start says FORWARD on a beat", e.co_last == SC_CALL_FORWARD && e.co_last_at % SC_PPQN == 0u && !sc_speech_quiet(&e.speech));
    ho_cmd(&r, &e, SC_CLASH_ABORT); tune_run(&e, out, 4, 1); UNTIL(sc_speech_quiet(&e.speech), 4000u); tune_run(&e, out, 40, 1);
    const int16_t d0 = bt.duck.target;   /* (the groove stopped: BT undocked) */
    CO(SC_CALL_KNOCKOUT, 1); UNTIL(!sc_speech_quiet(&e.speech), 4000u); tune_run(&e, out, 20, 1);   /* (the duck down: 16 blocks) */
    const int16_t dk = bt.duck.target, dmix = sc_ramp_gain(&e.co_duck);
    UNTIL(sc_speech_quiet(&e.speech), 4000u); tune_run(&e, out, 400, 1);
    CHECK("callout: the whole mix ducked -12 dB while it talks (BT not twice), back to unity after",
          !e.groove.playing && d0 == SC_Q15_ONE && dk == SC_Q15_ONE && bt.duck.target == SC_Q15_ONE
          && dmix == SC_CALL_DUCK_Q15 && e.co_duck.target == SC_Q15_ONE && sc_ramp_done(&e.co_duck));
    // queued mid-beat: said on the next one, not before
    UNTIL(e.clock.tick % SC_PPQN == 3u, 4000u);
    CO(SC_CALL_TIME, 0);
    const uint32_t beat = (e.clock.tick / SC_PPQN + 1u) * SC_PPQN, said = e.co_said; int early = 0;
    while ((int32_t)(e.clock.tick - beat) < 0) { tune_run(&e, out, 1, 1); if ((int32_t)(e.clock.tick - beat) < 0) early |= e.co_said != said; }
    tune_run(&e, out, 2, 1);
    CHECK("callout: queued mid-beat, said on the next beat", !early && e.co_said == said + 1u && e.co_last == SC_CALL_TIME);
    UNTIL(sc_speech_quiet(&e.speech), 4000u);
    const uint32_t rep = e.co_repeats; CO(SC_CALL_TIME, 0); tune_run(&e, out, 4, 1);
    CHECK("callout: the same line back to back (not forced) is dropped", e.co_repeats == rep + 1u && !e.co_id);
    CO(SC_CALL_TIME, 1); UNTIL(e.co_said == said + 2u, 4000u);
    CHECK("callout: forced, the same line is said again", e.co_said == said + 2u);
    // the cooldown: two beats asked, the next one waits for it
    UNTIL(sc_speech_quiet(&e.speech), 4000u);
    e.clash.cfg.stamp_cooldown = 2u * SC_PPQN; const uint32_t last = e.co_last_at;
    CO(SC_CALL_FORWARD, 0); UNTIL(e.co_said == said + 3u, 8000u);
    CHECK("callout: the cooldown holds the next one", e.co_said == said + 3u && e.co_last_at - last >= 2u * SC_PPQN);
    e.clash.cfg.stamp_cooldown = SC_PPQN;
    // a pull-up: a callout talking fades, nothing said through its duck, its own (PULL UP) after the rest
    UNTIL(sc_speech_quiet(&e.speech), 4000u);
    CO(SC_CALL_KNOCKOUT, 1); UNTIL(!sc_speech_quiet(&e.speech), 4000u);
    e.co_pull = 1; e.co_pull_duck = 0; e.co_pull_sfx = 0; e.co_pull_at = e.clock.tick; e.scrub.duck = 1;   /* (the REWIND's arming, as clash_cmd's; no backspin) */
    sc_speech_stop(&e.speech); CO(SC_CALL_FORWARD, 0);
    const uint32_t s0 = e.co_said; tune_run(&e, out, 600, 1);
    CHECK("callout: nothing said through a pull-up's duck", e.co_said == s0 && sc_speech_quiet(&e.speech));
    e.scrub.duck = 0; UNTIL(e.co_said > s0, 8000u);
    CHECK("callout: no backspin: the pull-up's own after its rest (it wins the queue)", e.co_last == SC_CALL_PULL_UP && !e.co_pull);
    UNTIL(sc_speech_quiet(&e.speech), 4000u); UNTIL(e.clock.tick - e.co_last_at >= 2u * SC_PPQN, 40000u);   /* past the cooldown */
    {   /* a backspin playing (the shot busy): PULL UP the moment it ends, inside the duck, off the beat grid */
        e.co_pull = 1; e.co_pull_duck = 0; e.co_pull_sfx = 1; e.co_pull_at = e.clock.tick; e.scrub.duck = 1;
        const uint32_t s1 = e.co_said; tune_run(&e, out, 3, 1);
        CHECK("callout: the backspin's shot quiet (none here): PULL UP now, in the duck", e.co_said == s1 + 1u && e.co_last == SC_CALL_PULL_UP
              && !sc_speech_quiet(&e.speech) && e.scrub.duck);
        e.scrub.duck = 0;
    }
    {   /* a callout's phrases: one at random, never the same twice running, all of them in time */
        const sc_speech_clip *was = 0; int twice = 0; uint32_t seen = 0;
        for (int i = 0; i < 12; i++) {
            sc_speech_fire(&e.speech, SC_CALL_PULL_UP);
            twice |= e.speech.c == was; was = e.speech.c;
            for (uint32_t v = 0; v < 3u; v++) if (was == &sc_test_calls[SC_CALL_PULL_UP][v]) seen |= 1u << v;
        }
        sc_speech_silence(&e.speech);
        CHECK("callout: PULL UP's three phrases, picked at random, none twice running", !twice && seen == 7u
              && sc_speech_fire(&e.speech, SC_CALL_FORWARD) && e.speech.c == &sc_test_calls[SC_CALL_FORWARD][0]);
        sc_speech_silence(&e.speech);
    }
    // ABORT: a callout talking fades out, the queue cleared; panic: silent now
    UNTIL(sc_speech_quiet(&e.speech), 4000u);
    ho_cmd(&r, &e, SC_CLASH_START); tune_run(&e, out, 4, 1);
    CO(SC_CALL_KNOCKOUT, 1); UNTIL(!sc_speech_quiet(&e.speech), 4000u); CO(SC_CALL_TIME, 1); tune_run(&e, out, 1, 1);
    ho_cmd(&r, &e, SC_CLASH_ABORT); tune_run(&e, out, 1, 1);
    UNTIL(sc_speech_quiet(&e.speech), (4u * SC_RAMP_LEN) / SC_BLOCK + 2u);
    CHECK("callout: ABORT fades the talking one out, the queue cleared", sc_speech_quiet(&e.speech) && !e.co_id && !e.co_pull);
    CO(SC_CALL_KNOCKOUT, 1); UNTIL(!sc_speech_quiet(&e.speech), 4000u);
    { sc_event p = { e.clock.tick, SC_EV_CC, 0, 0, SC_CC_ALL_SOUND_OFF, 0, SC_TRACK_GLOBAL }; sc_evq_push(&r.in, &p); }
    tune_run(&e, out, 1, 1);
    CHECK("callout: panic silences it now", sc_speech_quiet(&e.speech) && !e.co_id);
    // the QA audition (CC 43; this build's SC_SPEECH_AUDITION): an id now, 0 stops, above it the next baked one
    CHECK("callout: the audition CC is the FX channel's", SC_SPEECH_AUDITION && sc_cc_fx(SC_CC_CALLOUT));
    CC10X(SC_CC_CALLOUT, SC_CALL_TIME); tune_run(&e, out, 2, 1);
    const int a1 = !sc_speech_quiet(&e.speech) && e.co_aud == SC_CALL_TIME;
    CC10X(SC_CC_CALLOUT, 0); UNTIL(sc_speech_quiet(&e.speech), 40u);
    const int a2 = sc_speech_quiet(&e.speech);
    CC10X(SC_CC_CALLOUT, 127); tune_run(&e, out, 2, 1);
    const int a3 = e.co_aud == SC_CALL_KNOCKOUT;
    CC10X(SC_CC_CALLOUT, SC_CALL_BOOM); tune_run(&e, out, 2, 1);
    CHECK("callout: audition says an id, stops, cycles the baked ones, skips the unbaked", a1 && a2 && a3 && e.co_aud == SC_CALL_KNOCKOUT);
    CHECK("callout: a combo's line is forced, a signature single has one, others none",
          sc_gest_callout(SC_GM_WHEEL) == SC_CALL_WHEEL && sc_gest_callout(SC_GM_SLAM_BACK) == SC_CALL_BOOM
          && !sc_gest_callout(SC_GM_DROPOUT) && !sc_gest_callout(SC_GM_PULL_UP) && !sc_gest_callout(SC_GM_N));
    {   /* cues: a callout's variants are its phrases and its sfx (engine.c CUES), one at random, never twice running */
        UNTIL(sc_speech_quiet(&e.speech), 4000u); tune_run(&e, out, 100, 1);
        uint32_t last = 0, seen = 0; int twice = 0;
        for (int i = 0; i < 8; i++) {
            CO(SC_CALL_WHEEL, 1);
            UNTIL(!sc_speech_quiet(&e.speech) || !sc_sfx_quiet(&e.cue_sfx), 8000u);
            const uint32_t k = sc_sfx_quiet(&e.cue_sfx) ? 1u : 2u;   /* 1 its line, 2 the horn */
            twice |= k == last; last = k; seen |= k;
            UNTIL(sc_speech_quiet(&e.speech) && sc_sfx_quiet(&e.cue_sfx), 40000u); tune_run(&e, out, 60, 1);
        }
        CHECK("cue: WHEEL plays its line or the air horn, at random, never the same twice running", !twice && seen == 3u);
        /* READY: its phrase, then (THEN) the horn; the mix ducked through both, the gap too, back to unity after */
        CO(SC_CALL_READY, 1); UNTIL(!sc_speech_quiet(&e.speech), 8000u);
        const uint32_t f0 = e.co_sfx; int up = 0;
        while (sc_sfx_quiet(&e.cue_sfx) && e.co_then) { tune_run(&e, out, 1, 1); if (e.co_then) up |= e.co_duck.target != SC_CALL_DUCK_Q15; }   /* (the gap) */
        const int horn = !sc_sfx_quiet(&e.cue_sfx) && e.cue_sfx.p == &sc_sfx_presets[SC_SFX_AIRHORN] && e.co_sfx == f0 + 1u;
        tune_run(&e, out, 20, 1); const int16_t dh = sc_ramp_gain(&e.co_dry_duck), mh = (int16_t)e.co_duck.target;
        UNTIL(sc_sfx_quiet(&e.cue_sfx), 40000u); tune_run(&e, out, 400, 1);
        CHECK("cue: READY says its phrase (the whole mix ducked), then the air horn through the FX (the dry music ducked), back after",
              horn && !up && dh == SC_CALL_DUCK_Q15 && mh == SC_Q15_ONE && sc_speech_quiet(&e.speech) && e.co_duck.target == SC_Q15_ONE
              && sc_ramp_done(&e.co_duck) && e.co_dry_duck.target == SC_Q15_ONE && sc_ramp_done(&e.co_dry_duck));
        /* no words baked (the committed app/): READY is the horn alone, ducked; an id with nothing still a no-op */
        sc_speech_test_table(0); tune_run(&e, out, 100, 1);
        const uint32_t f1 = e.co_sfx; CO(SC_CALL_READY, 1); UNTIL(!sc_sfx_quiet(&e.cue_sfx), 8000u); tune_run(&e, out, 20, 1);
        CHECK("cue: no words baked: READY is the air horn alone, the dry music ducked (not the whole mix)", e.co_sfx == f1 + 1u
              && sc_speech_quiet(&e.speech) && sc_ramp_gain(&e.co_dry_duck) == SC_CALL_DUCK_Q15 && sc_ramp_gain(&e.co_duck) == SC_Q15_ONE);
        ho_cmd(&r, &e, SC_CLASH_START); tune_run(&e, out, 4, 1); ho_cmd(&r, &e, SC_CLASH_ABORT); tune_run(&e, out, 1, 1);
        UNTIL(sc_sfx_quiet(&e.cue_sfx), (4u * SC_RAMP_LEN) / SC_BLOCK + 2u);
        CHECK("cue: ABORT fades a cue's sfx out too", sc_sfx_quiet(&e.cue_sfx) && !e.co_then);
        CO(SC_CALL_TUBBY, 1); tune_run(&e, out, 200, 1);
        CHECK("cue: unbaked, no sfx: still a no-op", sc_sfx_quiet(&e.cue_sfx) && sc_speech_quiet(&e.speech));
    }
    sc_speech_test_table(0);   // the other tests: this build's (none baked)
#undef CO
#undef UNTIL
}

int main(int argc, char **argv)
{
    test_clock(); test_evq_midi(); test_cpu2(); test_bus();
    test_midi_guards(); test_cpu2_edges(); test_bus_counters();
    test_ramp_dub(); test_engine_slice(); test_engine_cpu2(); test_engine_lifecycle();
    test_tracks();
    test_pitch_tab();
    test_wave();
    test_status();
    test_clash();
    test_bank(argc > 1 ? argv[1] : "app/build/riddims/riddims.bin");
    test_clash_stamp();
    test_riddim();
    test_guard(); test_bass(); test_drums(); test_skank(); test_siren(); test_sfx(); test_callouts(); test_groove(); test_guitar(); test_section(); test_btin(); test_btin_feed(); test_asrc();
    test_clash_rules();
    test_clash_select();
    test_route_cmds();
    test_hud();
    test_live_routing(); test_clocksrc(); test_bpm(); test_clkauto(); test_clash_mode(); test_crate(); test_tune(); test_next_owed(); test_live_bt(); test_handoff(); test_stage_c(); test_kill_pre_fx(); test_scrub(); test_scrub_duck(); test_bank_pcm8(); test_scrub_sfx(); test_guards();
    test_preamp();
    test_echo();
    test_reverb();
    test_meter(); test_ride();
    test_synth_skip();
    test_sweep();
    test_usbroute();
    test_vcancel();
    test_fx_c2();
    test_art();
    test_plate();
    test_gesture(); test_gest_catalog();
    test_home_art();
    test_home_clips();
    test_space_wash();
    test_patrec_crate();
    test_art_cam();
    return fails ? 1 : 0;
}
