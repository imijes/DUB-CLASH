// SPDX-License-Identifier: MPL-2.0
// Host-simulator checks for app/engine and app/midi (built and run by tests/run_tests.sh).
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "../engine/clock.h"
#include "../engine/evq.h"
#include "../engine/voice_bus.h"
#include "../engine/cpu2.h"
#include "../engine/engine.h"
#include "../engine/backspin_pcm.h"
#include "../engine/bong_pcm.h"
#include "../engine/btin_feed.h"
#include "../engine/asrc_fir.h"
#include "../engine/gesture.h"
#include <math.h>
#include "../midi/midi_route.h"
#include "../midi/chord.h"
#include "../ui/status.h"
#include "../ui/meter.h"
#include "../ui/art.h"
#include "speech_fixture.h"   // hand-made callouts (test_callouts binds them)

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
    // steal: four held notes, a fifth steals the oldest. Per sample, the stolen voice's release gain must
    // fall smoothly (~2 ms) and the new note may only start from (near) silence.
    for (uint8_t nt = 70; nt < 74; nt++) { sc_event o = { e.clock.tick, SC_EV_NOTE_ON, 0, 0, nt, 127, SC_TRACK_SYNTH }; sc_evq_push(&q, &o); }
    sc_voice *v0 = &e.synth.v[0]; float pg = v0->rel; uint8_t pn = v0->note;
    for (unsigned t = 0; t < SC_BLOCK * 40; t++) {
        sc_engine_render(&e, out, 1);
        float g = v0->rel; float dg = g - pg; if (dg < 0) dg = -dg;
        if (v0->note == pn) ok &= dg <= 0.02f;
        else ok &= pg < 2e-3f;   // (its last sample before the -60 dB snap)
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
    for (int b = 0; b < 32; b++) sc_engine_render(&e, out, SC_BLOCK * 4);   // (the melodica's release: gone in ~70 ms)
    int idle = 1; for (unsigned i = 0; i < SC_VOICES; i++) idle &= !e.synth.v[i].active && e.synth.v[i].rel < 1e-5f;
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

static void test_engine_lifecycle(void)
{
    static sc_evq q; static sc_engine e; int16_t out[SC_BLOCK]; sc_evq_init(&q);
    sc_engine_init(&e, 44100, 12000, &q, 0, dub_buf, 1024);
    sc_engine_dub_send(&e, SC_Q15_ONE);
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


// The bus DC blocker (fx.h) leaves a sub-audible tail after a source with DC in it stops: a few LSB, decaying to
// exactly 0 over ~0.25 s. "Silent right after a sound" checks allow it; panic and bank swaps clear it outright.
#define DC_TAIL_OK(x) ((x) >= -16 && (x) <= 16)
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
    CHECK("tracks: defaults, ch10 one-shots, saw omni", route(&r, 0x99, 36) == SC_TRACK_CLASH
          && route(&r, 0x90, 60) == SC_TRACK_SYNTH && route(&r, 0x9F, 60) == SC_TRACK_SYNTH);
    CHECK("tracks: CC follows the track's channel", route(&r, 0xB9, 74) == SC_TRACK_CLASH && route(&r, 0xB2, 74) == SC_TRACK_SYNTH);
    CHECK("tracks: channel-mode CC is global", route(&r, 0xB9, SC_CC_ALL_NOTES_OFF) == SC_TRACK_GLOBAL
          && route(&r, 0xF8, 0) == SC_TRACK_GLOBAL);
    uint32_t f = r.filtered;
    CHECK("tracks: remap posts all-notes-off", sc_midi_set_track_chan(&r, SC_TRACK_CLASH, 3) && sc_evq_pop(&r.in, &e)
          && e.type == SC_EV_CC && e.d1 == SC_CC_ALL_NOTES_OFF && e.track == SC_TRACK_GLOBAL && !sc_evq_count(&r.in));
    CHECK("tracks: remapped, ch10 back to omni", route(&r, 0x93, 36) == SC_TRACK_CLASH && route(&r, 0x99, 36) == SC_TRACK_SYNTH
          && route(&r, 0xB3, 1) == SC_TRACK_CLASH);
    CHECK("tracks: same channel posts nothing", sc_midi_set_track_chan(&r, SC_TRACK_CLASH, 3) && !sc_evq_count(&r.in));
    sc_midi_set_track_chan(&r, SC_TRACK_SYNTH, SC_CHAN_OFF);
    CHECK("tracks: OFF, no omni -> unrouted, filtered", route(&r, 0x90, 60) == SC_TRACK_NONE && r.filtered == f + 1
          && route(&r, 0x93, 36) == SC_TRACK_CLASH && route(&r, 0xB0, SC_CC_ALL_SOUND_OFF) == SC_TRACK_GLOBAL);
    sc_midi_set_track_chan(&r, SC_TRACK_CLASH, SC_CHAN_OMNI);
    CHECK("tracks: omni hears every channel", route(&r, 0x90, 60) == SC_TRACK_CLASH && route(&r, 0x9F, 60) == SC_TRACK_CLASH);
    CHECK("tracks: bad args refused", !sc_midi_set_track_chan(&r, SC_TRACK_COUNT, 0) && !sc_midi_set_track_chan(&r, 0, 16)
          && !sc_midi_set_auto(&r, SC_CHAN_OMNI, 0) && !sc_midi_set_auto(&r, 0, SC_TRACK_COUNT));
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_midi_set_auto(&r, 0, SC_TRACK_CLASH);
    CHECK("tracks: auto channel follows the active track", route(&r, 0x90, 36) == SC_TRACK_CLASH && route(&r, 0xB0, 7) == SC_TRACK_CLASH
          && (sc_midi_set_auto(&r, 0, SC_TRACK_SYNTH), route(&r, 0x90, 36) == SC_TRACK_SYNTH) && route(&r, 0x99, 36) == SC_TRACK_CLASH);
    sc_midi_init(&r, 0x01, 0, 0xFFFF);
    CHECK("tracks: port filter still first", !sc_midi_ingress(&r, SC_PORT_BLE, 0, 0x99, 36, 100) && r.filtered == 1);

    static sc_evq q; static sc_engine en; int16_t out[SC_BLOCK]; sc_evq_init(&q);   // the engine side
    sc_engine_init(&en, 44100, 12000, &q, 0, dub_buf, 1024);
    sc_event on = { 0, SC_EV_NOTE_ON, 0, 0, 60, 100, SC_TRACK_SYNTH }, cc = { 0, SC_EV_CC, 0, 0, 0, 0, SC_TRACK_GLOBAL };
    sc_evq_push(&q, &on); sc_engine_render(&en, out, SC_BLOCK);
    cc.d1 = SC_CC_ALL_NOTES_OFF; sc_evq_push(&q, &cc);
    for (int b = 0; b < 128; b++) sc_engine_render(&en, out, SC_BLOCK);
    CHECK("tracks: global all-notes-off releases (the melodica's ~70 ms), no panic", sc_synth_quiet(&en.synth) && !en.hold);
    sc_evq_push(&q, &on); sc_engine_render(&en, out, SC_BLOCK);
    cc.d1 = SC_CC_ALL_SOUND_OFF; sc_evq_push(&q, &cc); sc_evq_push(&q, &on);
    sc_engine_render(&en, out, SC_BLOCK);
    CHECK("tracks: global all-sound-off panics, flushes the rest", sc_synth_quiet(&en.synth) && en.hold && !sc_evq_count(&q));
    sc_event shot_cc = { 0, SC_EV_CC, 9, 0, 1, 127, SC_TRACK_CLASH }, none = { 0, SC_EV_NOTE_ON, 0, 0, 60, 100, SC_TRACK_NONE };
    sc_evq_push(&q, &shot_cc); sc_evq_push(&q, &none); sc_engine_render(&en, out, SC_BLOCK);
    CHECK("tracks: shot CC and unrouted events reach no voice", sc_synth_quiet(&en.synth));
}

static void test_live_routing(void)   // GLO's channels: bass / FX tracks, grouped channels, live passthrough
{
    static sc_midi_router r; sc_event e;
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    CHECK("live: CC-only traffic never claims live (BT NEXT stays open)", sc_midi_ingress(&r, SC_PORT_USB, 0, 0xB9, 102, 127)
          && sc_midi_ingress(&r, SC_PORT_UART, 0, 0xB0, 26, 64) && !sc_midi_live(&r) && !r.live_refused);
    while (sc_evq_pop(&r.in, &e)) {}
    CHECK("fx: OFF by default, FX CCs follow the one-shots", route(&r, 0xB9, 26) == SC_TRACK_CLASH && route(&r, 0xB0, 20) == SC_TRACK_SYNTH);
    sc_midi_set_track_chan(&r, SC_TRACK_FX, 3); sc_evq_pop(&r.in, &e);
    uint32_t f = r.filtered;
    CHECK("fx: on ch 4, FX CCs from it alone; other CCs and notes as before", route(&r, 0xB3, 26) == SC_TRACK_FX
          && route(&r, 0xB9, 26) == SC_TRACK_NONE && r.filtered == f + 1 && route(&r, 0xB9, 102) == SC_TRACK_CLASH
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

    static sc_evq q; static sc_engine en; int16_t out[SC_BLOCK]; sc_evq_init(&q);   // priority: audio in over live notes
    sc_engine_init(&en, 44100, 12000, &q, 0, dub_buf, 1024);
    sc_engine_usb_in(&en, 1); en.usbr.route = 1; sc_engine_live(&en, 1);
    sc_event sn = { 0, SC_EV_NOTE_ON, 0, SC_PORT_USB, 60, 100, SC_TRACK_SYNTH }, kn = sn; kn.port = SC_PORT_LOCAL; kn.d1 = 64;
    sc_evq_push(&q, &sn); sc_evq_push(&q, &kn); sc_engine_render(&en, out, SC_BLOCK);
    uint32_t act = 0; for (uint32_t k = 0; k < SC_VOICES; k++) act += en.synth.v[k].active | en.synth.v[k].pending;
    CHECK("priority: USB audio the source, live notes cut (counted); the keys still play", en.live_muted == 1 && en.live_cut && act == 1);
    sc_engine_usb_in(&en, 0); sc_evq_push(&q, &sn); sc_engine_render(&en, out, SC_BLOCK);
    act = 0; for (uint32_t k = 0; k < SC_VOICES; k++) act += en.synth.v[k].active | en.synth.v[k].pending;
    CHECK("priority: audio gone, live notes play again", !en.live_cut && en.live_muted == 1 && act == 2);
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

static double rms16(const int16_t *x, uint32_t n) { double s = 0; for (uint32_t i = 0; i < n; i++) s += (double)x[i] * x[i]; return sqrt(s / n); }
static void melo_note(sc_synth *s, uint8_t type, uint8_t note, uint8_t v) { sc_event e = { 0, type, 0, 0, note, v, SC_TRACK_SYNTH }; sc_synth_event(s, &e); }
static int chord_is(uint32_t pcs, uint32_t bass, const char *want)
{
    char b[SC_CHORD_LEN]; b[0] = 0;
    int ok = sc_chord_name(pcs, bass, b);
    return want ? ok && !strcmp(b, want) : !ok;
}
#define PC(a) (1u << (a))
static void test_chord(void)
{
    CHECK("chord: C E G is C, E G C is C/E, G C E is C/G", chord_is(PC(0) | PC(4) | PC(7), 0, "C")
          && chord_is(PC(0) | PC(4) | PC(7), 4, "C/E") && chord_is(PC(0) | PC(4) | PC(7), 7, "C/G"));
    CHECK("chord: minor, dim, aug, sus, 7ths", chord_is(PC(9) | PC(0) | PC(4), 9, "Am") && chord_is(PC(11) | PC(2) | PC(5), 11, "Bdim")
          && chord_is(PC(0) | PC(4) | PC(8), 0, "Caug") && chord_is(PC(2) | PC(7) | PC(9), 2, "Dsus4")
          && chord_is(PC(7) | PC(11) | PC(2) | PC(5), 7, "G7") && chord_is(PC(5) | PC(9) | PC(0) | PC(4), 5, "Fmaj7")
          && chord_is(PC(2) | PC(5) | PC(9) | PC(0), 2, "Dm7") && chord_is(PC(11) | PC(2) | PC(5) | PC(9), 11, "Bm7b5"));
    CHECK("chord: the bass's root wins (A C E G: Am7; C E G A: C6)", chord_is(PC(9) | PC(0) | PC(4) | PC(7), 9, "Am7")
          && chord_is(PC(9) | PC(0) | PC(4) | PC(7), 0, "C6"));
    CHECK("chord: a fifth is a power chord; one note, a second or a cluster, none", chord_is(PC(0) | PC(7), 0, "C5")
          && chord_is(PC(0), 0, 0) && chord_is(PC(0) | PC(2), 0, 0) && chord_is(PC(0) | PC(1) | PC(2), 0, 0));
}
#undef PC

static void test_melodica(void)
{
    static sc_synth s; static int16_t a[8192];
    sc_synth_init(&s, 44100); sc_synth_render_voiced(&s, a, 256);
    int z = 1; for (int i = 0; i < 256; i++) z &= a[i] == 0;
    CHECK("melodica: quiet at rest, voiced as made", sc_synth_quiet(&s) && z && s.p[SC_MELO_FREQ] == SC_MELO_FREQ_DEF
          && s.p[SC_MELO_Q] == SC_MELO_Q_DEF && s.p[SC_MELO_BREATH] == SC_MELO_BR_DEF && s.p[SC_MELO_LEVEL] == SC_MELO_LV_DEF);
    sc_synth_set(&s, SC_MELO_Q, 0); sc_synth_set(&s, SC_MELO_FREQ, 200); sc_synth_set(&s, SC_MELO_LEVEL, 99);
    CHECK("melodica: controls clamped", s.p[SC_MELO_Q] == SC_MELO_Q_LO && s.p[SC_MELO_FREQ] == SC_MELO_FREQ_N - 1u && s.p[SC_MELO_LEVEL] == SC_MELO_LV_HI);
    CHECK("melodica: FREQ's Hz 200 .. 19 k, the default ~14 k", sc_melo_freq_hz(0) == 200u && sc_melo_freq_hz(SC_MELO_FREQ_N - 1u) > 18000u
          && sc_melo_freq_hz(SC_MELO_FREQ_DEF) > 13000u && sc_melo_freq_hz(SC_MELO_FREQ_DEF) < 15000u);

    sc_synth_init(&s, 44100); melo_note(&s, SC_EV_NOTE_ON, 69, 100); sc_synth_render_voiced(&s, a, 8192);
    int pk = 0; for (int i = 0; i < 8192; i++) pk = a[i] > pk ? a[i] : -a[i] > pk ? -a[i] : pk;
    const double cents = 1200.0 * log2(s.v[0].inc / (440.0 / 44100.0 * 4294967296.0));
    CHECK("melodica: A4 at 440 Hz (its reed's scatter a few cents), under one voice's headroom", fabs(cents) < 5 && pk > 800 && pk < 32768 / (int)SC_VOICES);
    const double r100 = rms16(a + 4096, 4096);
    melo_note(&s, SC_EV_NOTE_OFF, 69, 0); sc_synth_render_voiced(&s, a, 4410);
    CHECK("melodica: let go, it stops in ~70 ms (in 100)", sc_synth_quiet(&s) && a[4409] == 0);

    sc_synth_init(&s, 44100); melo_note(&s, SC_EV_NOTE_ON, 69, 20); sc_synth_render_voiced(&s, a, 8192);
    const double r20 = rms16(a + 4096, 4096);
    CHECK("melodica: velocity is breath (20 far under 100)", 20 * log10(r100 / r20) > 8);
    sc_event at = { 0, SC_EV_POLY_AT, 0, 0, 69, 127, SC_TRACK_SYNTH }; sc_synth_event(&s, &at); sc_synth_render_voiced(&s, a, 8192);
    const double rp = rms16(a + 4096, 4096);
    CHECK("melodica: the key's pressure blows harder (BREATH)", 20 * log10(rp / r20) > 6);
    sc_synth_init(&s, 44100); sc_synth_set(&s, SC_MELO_BREATH, 0); melo_note(&s, SC_EV_NOTE_ON, 69, 20); sc_synth_event(&s, &at);
    sc_synth_render_voiced(&s, a, 8192);
    CHECK("melodica: BREATH 0, pressure adds nothing", fabs(20 * log10(rms16(a + 4096, 4096) / r20)) < 0.5);

    sc_synth_init(&s, 44100); sc_synth_set(&s, SC_MELO_FREQ, 0); melo_note(&s, SC_EV_NOTE_ON, 69, 100); sc_synth_render_voiced(&s, a, 8192);
    CHECK("melodica: FILTER FREQ down, the tone dark and quiet", 20 * log10(r100 / rms16(a + 4096, 4096)) > 10);

    int sat = 0; pk = 0;                                       // headroom: a full chord, full breath, the Q up
    sc_synth_init(&s, 44100); sc_synth_set(&s, SC_MELO_Q, 30);
    { sc_event w = { 0, SC_EV_CC, 0, 0, 1, 127, SC_TRACK_SYNTH }; sc_synth_event(&s, &w); }
    for (uint8_t nt = 0; nt < SC_VOICES; nt++) melo_note(&s, SC_EV_NOTE_ON, (uint8_t)(48 + nt * 7), 127);
    sc_synth_render_voiced(&s, a, 8192);
    for (int i = 0; i < 8192; i++) { sat += a[i] == 32767 || a[i] == -32768; pk = a[i] > pk ? a[i] : -a[i] > pk ? -a[i] : pk; }
    CHECK("melodica: 4 voices at full breath, Q 3, under full scale", !sat && pk < 32000);

    sc_synth_init(&s, 44100);                                  // a steal: out fast, then the new note; no click
    for (uint8_t nt = 0; nt < SC_VOICES; nt++) melo_note(&s, SC_EV_NOTE_ON, (uint8_t)(60 + nt), 100);
    sc_synth_render_voiced(&s, a, 4096);
    melo_note(&s, SC_EV_NOTE_ON, 72, 100); sc_synth_render_voiced(&s, a, 4096);
    int pend = 0, has72 = 0; for (uint32_t k = 0; k < SC_VOICES; k++) { pend += s.v[k].pending; has72 |= s.v[k].active && s.v[k].note == 72; }
    CHECK("melodica: a fifth note steals the oldest, then plays", s.steals == 1 && !pend && has72 && max_step(a + 1, 4095, a[0]) < 6000);
    melo_note(&s, SC_EV_NOTE_ON, 74, 100); sc_synth_silence(&s); sc_synth_render_voiced(&s, a, 64);
    z = 1; for (int i = 0; i < 64; i++) z &= a[i] == 0;
    CHECK("melodica: panic silences at once, the steal dropped", sc_synth_quiet(&s) && z);

    { sc_event tr = { 0, SC_EV_CC, 0, 0, SC_MELO_CC_SEL, SC_MELO_T_GAIN, SC_TRACK_SYNTH }; sc_synth_event(&s, &tr);
      tr.d1 = SC_MELO_CC_VAL; tr.d2 = 127; sc_synth_event(&s, &tr); }
    const float g0 = s.gain; sc_synth_render_voiced(&s, a, 32);
    CHECK("melodica: a trimmer (CC 44 picks, CC 45 sets) re-voices at the next block", s.t[SC_MELO_T_GAIN] == 127u && s.gain > g0 * 2 && !s.dirty);

    static sc_evq q; static sc_engine e; int16_t out[SC_BLOCK]; sc_evq_init(&q);     // the event path
    sc_engine_init(&e, 44100, 12000, &q, 0, dub_buf, 1024);
    sc_event mv = { 0, SC_EV_MELO, 0, 0, SC_MELO_Q, 45, SC_TRACK_SYNTH }; sc_evq_push(&q, &mv);
    sc_engine_render(&e, out, SC_BLOCK);
    CHECK("melodica: SC_EV_MELO via the engine", e.synth.p[SC_MELO_Q] == 45u);
    { static sc_synth vs; sc_synth_init(&vs, 44100);
      sc_synth_set(&vs, SC_MELO_BREATH, 7u | SC_MELO_V_HONKY << SC_MELO_V_SHIFT);
      const int on = vs.voice == SC_MELO_V_HONKY && vs.p[SC_MELO_BREATH] == 7u && vs.t[SC_MELO_T_BODY_G] == 96u && vs.t[SC_MELO_T_NOISE] == 64u;
      vs.t[SC_MELO_T_NOISE] = 90u; sc_synth_set(&vs, SC_MELO_BREATH, 3u | SC_MELO_V_HONKY << SC_MELO_V_SHIFT);
      const int kept = vs.t[SC_MELO_T_NOISE] == 90u && vs.p[SC_MELO_BREATH] == 3u;   // (the same voicing: the trims left be)
      sc_synth_set(&vs, SC_MELO_BREATH, 6u);
      CHECK("melodica voicings: BREATH's bits 4-6 set a trimmer set (the rest as made), back to STANDARD",
            on && kept && vs.voice == SC_MELO_V_STANDARD && vs.t[SC_MELO_T_BODY_G] == 64u && vs.t[SC_MELO_T_NOISE] == 64u); }
}

typedef struct { uint32_t tick; uint8_t cmd, arg; } clash_rec;
static const clash_rec clash_script[] = {   // a recorded clash: ticks, commands
    { 10, SC_CLASH_START, 0 }, { 200, SC_CLASH_RSVD3, 0 },
    { 300, SC_CLASH_CMD_RELOAD, 0 }, { 400, SC_CLASH_VERDICT, 0 }, { 2000, SC_CLASH_VERDICT, 1 },
    { 2100, SC_CLASH_CMD_RELOAD, 0 }, { 4000, SC_CLASH_VERDICT, 2 },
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
    CHECK("clash: idle, nothing but START accepted", c.state == SC_CLASH_IDLE && !sc_clash_cmd(&c, SC_CLASH_CMD_RELOAD, 0, 0)
          && !sc_clash_cmd(&c, SC_CLASH_ABORT, 0, 0) && !sc_clash_cmd(&c, 99, 0, 0) && c.rejected == 3);
    CHECK("clash: START arms", sc_clash_cmd(&c, SC_CLASH_START, 0, 10) && c.state == SC_CLASH_ARMED && c.side == 0);
    sc_clash_step(&c, 10 + cfg.arm_ticks - 1);
    CHECK("clash: armed until the arm ticks pass", c.state == SC_CLASH_ARMED && !sc_clash_take_cues(&c));
    sc_clash_step(&c, 10 + cfg.arm_ticks + 5);
    CHECK("clash: round starts on the exact tick", c.state == SC_CLASH_PLAYING && c.t0 == 10 + cfg.arm_ticks
          && sc_clash_take_cues(&c) == SC_CUE_ROUND_START);
    uint32_t t = c.t0;
    CHECK("clash: the retired stamp / riddim / slot commands refused", !sc_clash_cmd(&c, SC_CLASH_RSVD3, 0, t + 1)
          && !sc_clash_cmd(&c, SC_CLASH_RSVD6, 0, t + 1) && !sc_clash_cmd(&c, SC_CLASH_RSVD7, 0, t + 1) && !sc_clash_take_cues(&c));
    t = t + 900;
    CHECK("clash: reload cues and rewinds", sc_clash_cmd(&c, SC_CLASH_CMD_RELOAD, 0, t) && c.state == SC_CLASH_RELOAD
          && sc_clash_take_cues(&c) == SC_CUE_RELOAD && !sc_clash_cmd(&c, SC_CLASH_CMD_RELOAD, 0, t + 1));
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
          && c.wins[1] == 1 && c.round == 1 && c.side == 1 && c.state == SC_CLASH_ARMED && !c.reloads);
    for (int r = 0; r < 6; r++) { sc_clash_step(&c, c.t0 + cfg.arm_ticks + cfg.round_ticks); sc_clash_cmd(&c, SC_CLASH_VERDICT, r & 1 ? 2 : 1, c.t0); }
    CHECK("clash: ties and side B's wins knock no one out: rounds go on past any cap", c.state == SC_CLASH_ARMED
          && c.round == 7 && c.draws == 3 && c.wins[1] == 4 && !c.wins[0]);
    for (int r = 0; r < (int)SC_CLASH_CREW; r++) { sc_clash_step(&c, c.t0 + cfg.arm_ticks + cfg.round_ticks); sc_clash_cmd(&c, SC_CLASH_VERDICT, 0, c.t0); }
    CHECK("clash: side A's third win knocks out the crew -> done, START again allowed", c.state == SC_CLASH_DONE
          && c.wins[0] == SC_CLASH_CREW && c.round == 9
          && sc_clash_cmd(&c, SC_CLASH_START, 0, c.t0 + 1) && !c.wins[1] && c.state == SC_CLASH_ARMED);
    CHECK("clash: abort -> idle, cues dropped", sc_clash_cmd(&c, SC_CLASH_ABORT, 0, c.t0 + 2) && c.state == SC_CLASH_IDLE
          && !sc_clash_take_cues(&c));
    {   // the match setup (app.c's card): crew, songs (the cap: songs x 2) and bars a volley, between clashes only
        static sc_clash m;
        sc_clash_cfg mc;
        sc_clash_defaults(&mc); mc.chain = 1;
        sc_clash_init(&m, &mc);
        CHECK("clash setup: the defaults are 3 V 1, 5 songs (the 10-round cap), 16 bars", m.cfg.crew == 3u
              && m.cfg.max_rounds == 2u * SC_CLASH_SONGS_DEF && SC_CLASH_MAX_ROUNDS == 10u && m.cfg.round_ticks == 16u * SC_CLASH_BAR);
        CHECK("clash setup: out of range refused (0 or 4 NPCs, 11 songs, a length bit), the cfg kept",
              !sc_clash_cmd(&m, SC_CLASH_SETUP, 3u, 0) && !sc_clash_cmd(&m, SC_CLASH_SETUP, sc_clash_setup_arg(1, 11), 0)
              && !sc_clash_cmd(&m, SC_CLASH_SETUP, sc_clash_setup_arg(1, 1) | 1u << 7, 0) && m.rejected == 3u && m.cfg.crew == 3u);
        CHECK("clash setup: MILITANT (bit 6): 32-bar volleys, a song each", sc_clash_cmd(&m, SC_CLASH_SETUP,
              sc_clash_setup_arg(2, 3) | SC_CLASH_SETUP_MILITANT, 0) && m.cfg.round_ticks == 32u * SC_CLASH_BAR && m.cfg.next_each
              && m.cfg.crew == 2u && m.cfg.max_rounds == 6u);
        CHECK("clash setup: 1 V 1, 1 song, 16 bars again (CHILL)", sc_clash_cmd(&m, SC_CLASH_SETUP, sc_clash_setup_arg(1, 1), 0)
              && m.cfg.crew == 1u && m.cfg.max_rounds == 2u && m.cfg.round_ticks == 16u * SC_CLASH_BAR && !m.cfg.next_each
              && sc_clash_setup_arg(3, 10) == (2u | 9u << 2));
        sc_clash_cmd(&m, SC_CLASH_START, 0, 0);
        CHECK("clash setup: refused mid-clash", !sc_clash_cmd(&m, SC_CLASH_SETUP, sc_clash_setup_arg(3, 5), 1) && m.cfg.crew == 1u);
        uint32_t t = 0;
        sc_clash_step(&m, t = m.t0 + m.cfg.arm_ticks + m.lead);
        sc_clash_step(&m, t += 16u * SC_CLASH_BAR);
        CHECK("clash setup: side A's 16 bars hand over to side B (bar-based)", m.state == SC_CLASH_PLAYING && m.side == 1u && m.t0 == t);
        sc_clash_step(&m, t += 16u * SC_CLASH_BAR);
        sc_clash_cmd(&m, SC_CLASH_VERDICT, 2, t);
        CHECK("clash setup: one song drawn -> CONTINUE? at round 2 of 2", m.state == SC_CLASH_CONT && m.round == 1u && m.cap == 2u);
        sc_clash_cmd(&m, SC_CLASH_CONTINUE, 0, t);
        CHECK("clash setup: continued, one song more", m.state == SC_CLASH_ARMED && m.round == 2u && m.cap == 4u);
        sc_clash_step(&m, t = m.t0 + m.cfg.arm_ticks + m.lead);
        sc_clash_step(&m, t += 16u * SC_CLASH_BAR);
        sc_clash_step(&m, t += 16u * SC_CLASH_BAR);
        sc_clash_cmd(&m, SC_CLASH_VERDICT, 0, t);
        CHECK("clash setup: 1 V 1, side A's one win knocks the crew out", m.state == SC_CLASH_DONE && m.over == 1u
              && sc_clash_cmd(&m, SC_CLASH_SETUP, sc_clash_setup_arg(2, 3), t + 1) && m.cfg.crew == 2u
              && m.cfg.max_rounds == 6u && m.cfg.round_ticks == 16u * SC_CLASH_BAR);
    }
    static sc_clash r1, r2;
    uint32_t d1 = clash_replay(&r1), d2 = clash_replay(&r2);
    CHECK("clash: deterministic replay", d1 == d2 && r1.round == 2 && !r1.wins[0] && r1.wins[1] == 1   // tick-400 verdict
          && r1.draws == 1 && r1.state == SC_CLASH_PLAYING && r1.rejected == 2 && r1.nlog == 12);      // RSVD3 refused, one more
    sc_clash_cmd(&r2, SC_CLASH_CMD_RELOAD, 0, 5001);
    CHECK("clash: digest sees a difference", sc_clash_digest(&r2) != d1);

    static sc_evq q; static sc_engine e; int16_t out[SC_BLOCK]; sc_evq_init(&q);   // through the engine
    sc_engine_init(&e, 44100, 12000, &q, 0, dub_buf, 1024);
    sc_event start = { 0, SC_EV_CLASH, 0, 0, SC_CLASH_START, 0, SC_TRACK_GLOBAL };
    sc_evq_push(&q, &start);
    while (e.clash.state != SC_CLASH_PLAYING) sc_engine_render(&e, out, SC_BLOCK);
    sc_event on = { 0, SC_EV_NOTE_ON, 0, 0, 60, 100, SC_TRACK_SYNTH }; on.tick = e.clock.tick; sc_evq_push(&q, &on);
    sc_engine_render(&e, out, SC_BLOCK);
    sc_event rl = { e.clock.tick, SC_EV_CLASH, 0, 0, SC_CLASH_CMD_RELOAD, 0, SC_TRACK_GLOBAL }; sc_evq_push(&q, &rl);
    for (int b = 0; b < 128; b++) sc_engine_render(&e, out, SC_BLOCK);
    CHECK("clash: engine reload releases the voices (the melodica's ~70 ms)", e.clash.state == SC_CLASH_RELOAD && sc_synth_quiet(&e.synth) && !e.hold);
    sc_evq_push(&q, &on); sc_evq_push(&q, &rl);
    sc_engine_panic(&e);
    sc_engine_render(&e, out, SC_BLOCK);
    CHECK("clash: panic resets to idle, drains, silent", e.clash.state == SC_CLASH_IDLE && !e.clash.rejected
          && !sc_evq_count(&q) && sc_synth_quiet(&e.synth) && panic_settled(&e, out));
    {   // the round cap: 10 rounds with the crew standing, CONTINUE? (CONT); continue: 10 more, knock-outs kept; end: DONE, over 2
        static sc_clash k; uint32_t t = 0, r;
        sc_clash_init(&k, 0);
        sc_clash_cmd(&k, SC_CLASH_START, 0, t);
        for (r = 0; r < 10u; r++) {          // side B wins every round but one of side A's (a knock-out): the crew stands
            t += k.cfg.arm_ticks + k.lead + k.cfg.round_ticks; sc_clash_step(&k, t);
            if (k.state != SC_CLASH_JUDGE) break;
            sc_clash_cmd(&k, SC_CLASH_VERDICT, r == 2u ? 0u : 1u, t);
            if (r < 9u && k.state != SC_CLASH_ARMED) break;
        }
        int ok = r == 10u && k.state == SC_CLASH_CONT && k.round == 9u && k.wins[0] == 1u && k.over == 0u;
        ok &= !sc_clash_cmd(&k, SC_CLASH_CMD_RELOAD, 0, t) && k.state == SC_CLASH_CONT;   // asked: nothing else
        t += 50000u; sc_clash_step(&k, t); ok &= k.state == SC_CLASH_CONT;              // (it waits: the app counts down)
        ok &= sc_clash_cmd(&k, SC_CLASH_START, 0, t) && k.state == SC_CLASH_ARMED && k.round == 10u && k.cap == 20u && k.wins[0] == 1u;
        for (r = 0; r < 10u; r++) {
            t += k.cfg.arm_ticks + k.lead + k.cfg.round_ticks; sc_clash_step(&k, t);
            sc_clash_cmd(&k, SC_CLASH_VERDICT, 1u, t);
        }
        ok &= k.state == SC_CLASH_CONT && k.round == 19u;
        ok &= sc_clash_cmd(&k, SC_CLASH_END, 0, t) && k.state == SC_CLASH_DONE && k.over == 2u;
        ok &= !sc_clash_cmd(&k, SC_CLASH_CONTINUE, 0, t) && !sc_clash_cmd(&k, SC_CLASH_END, 0, t);   // (only when asked)
        sc_clash_cmd(&k, SC_CLASH_START, 0, t);
        ok &= k.over == 0u && k.cap == 10u && k.round == 0u;
        for (r = 0; r < 3u; r++) {           // three knock-outs inside the cap: won (over 1)
            t += k.cfg.arm_ticks + k.lead + k.cfg.round_ticks; sc_clash_step(&k, t);
            sc_clash_cmd(&k, SC_CLASH_VERDICT, 0u, t);
        }
        ok &= k.state == SC_CLASH_DONE && k.over == 1u;
        sc_clash_cmd(&k, SC_CLASH_START, 0, t);
        sc_clash_cmd(&k, SC_CLASH_ABORT, 0, t);
        ok &= k.state == SC_CLASH_IDLE && k.over == 0u;
        CHECK("clash: 10 rounds with the crew standing ask CONTINUE?; continue 10 more (knock-outs kept), end DONE (over 2); won over 1, abort 0", ok);
    }
}

static void play_until(sc_engine *e, uint8_t state, int16_t *out)   // bounded: at most ~72 s of blocks (a 16-bar round is 32 s)
{
    for (int b = 0; b < 100000 && e->clash.state != state; b++) sc_engine_render(e, out, SC_BLOCK);
}

static int voices_on(const sc_engine *e) { int n = 0; for (unsigned i = 0; i < SC_VOICES; i++) n += e->synth.v[i].active; return n; }

static void test_route_cmds(void)   // the settings/command path: main-loop queue -> sc_midi_merge in the render
{
    static sc_midi_router r; static sc_engine e; static sc_evq kq; int16_t out[SC_BLOCK]; sc_event c;
    sc_midi_init(&r, 0x07, 0, 0xFFFF); sc_evq_init(&kq);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024);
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
    sc_event koff = key; koff.type = SC_EV_NOTE_OFF; sc_evq_push(&kq, &koff); RUN(128);
    CHECK("route cmd: no stuck notes", sc_synth_quiet(&e.synth));
    sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0x91, 62, 100); RUN(2);
    CHECK("route cmd: the new channel plays", voices_on(&e) == 1);
    c = sc_midi_follow_cmd(5, SC_TRACK_CLASH); sc_evq_push(&kq, &c); RUN(128);
    CHECK("follow cmd: set, held note released", r.auto_chan == 5 && r.active == SC_TRACK_CLASH && sc_synth_quiet(&e.synth));
    sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB5, SC_CC_CLASH_START, 127); RUN(1);
    CHECK("follow cmd: clash CCs follow it too", e.clash.state == SC_CLASH_ARMED);
    c = sc_midi_follow_cmd(5, SC_TRACK_SYNTH); sc_evq_push(&kq, &c); RUN(4);
    CHECK("follow cmd: switched back to the synth", r.active == SC_TRACK_SYNTH);
    uint32_t q0 = sc_evq_count(&r.in);
    c = sc_midi_route_cmd(SC_TRACK_COUNT, 0); sc_evq_push(&kq, &c);
    c = sc_midi_route_cmd(SC_TRACK_CLASH, 16); sc_evq_push(&kq, &c);
    c = sc_midi_follow_cmd(SC_CHAN_OMNI, SC_TRACK_CLASH); sc_evq_push(&kq, &c);
    sc_midi_merge(&r, &kq, e.clock.tick);
    CHECK("route cmd: bad commands refused, nothing posted", r.cmd_refused == 3 && sc_evq_count(&r.in) == q0
          && r.track_chan[SC_TRACK_CLASH] == SC_CLASH_CHAN_DEFAULT && r.auto_chan == 5);
    c = sc_midi_route_cmd(SC_TRACK_CLASH, SC_CHAN_OFF); sc_evq_push(&kq, &c);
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
    sc_midi_set_track_chan(&r, SC_TRACK_SYNTH, 0); sc_midi_set_track_chan(&r, SC_TRACK_CLASH, SC_CHAN_OFF);
    sc_midi_set_auto(&r, 15, SC_TRACK_CLASH);
    sc_status_channels(s, &r);  CHECK("status: remapped, off, follow", !strcmp(s, "CH 1 - F16D"));
    uint32_t sig = sc_status_sig(&r, &c);
    sc_status_clash(s, &c);     CHECK("status: clash idle", !strcmp(s, "CLASH -"));
    sc_status_counts(s, &c);    CHECK("status: no counts while idle", !s[0]);
    sc_clash_cmd(&c, SC_CLASH_START, 0, 0); sc_clash_step(&c, 96);
    sc_clash_cmd(&c, SC_CLASH_CMD_RELOAD, 0, 130);
    sc_status_clash(s, &c);     CHECK("status: round, side, state", !strcmp(s, "R1A RELD"));
    sc_status_counts(s, &c);    CHECK("status: reloads, score", !strcmp(s, "RL1 0-0"));
    CHECK("status: signature follows the clash", sc_status_sig(&r, &c) != sig);
    sc_clash_step(&c, 154 + 16 * 96); sc_clash_cmd(&c, SC_CLASH_VERDICT, 1, 2000);
    sc_status_clash(s, &c);     CHECK("status: next round, other side", !strcmp(s, "R2B ARM"));
    c.state = SC_CLASH_DONE; c.wins[0] = 12; c.wins[1] = 3;
    sc_status_clash(s, &c);     CHECK("status: done, score", !strcmp(s, "DONE 12-3"));
    c.wins[0] = c.wins[1] = c.reloads = 255;
    sc_status_counts(s, &c);    CHECK("status: longest line fits", strlen(s) < SC_STATUS_LEN && !strcmp(s, "RL255 255-255"));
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
    CHECK("hud: playing allows reload, abort", sc_hud_allowed(&c) == (1u << SC_HUD_RELOAD | 1u << SC_HUD_ABORT));
    uint32_t sig = sc_hud_sig(&r, &c, 96 + 2 * SC_HUD_BAR + 5);
    CHECK("hud: signature steady within a bar", sig == sc_hud_sig(&r, &c, 96 + 2 * SC_HUD_BAR + 90));
    CHECK("hud: signature moves with the bar", sig != sc_hud_sig(&r, &c, 96 + 3 * SC_HUD_BAR + 1));
    c.reloads = c.cfg.max_reloads;
    CHECK("hud: spent limits drop their buttons", sc_hud_allowed(&c) == 1u << SC_HUD_ABORT);
    sc_hud_limits(s, &c); CHECK("hud: limits", !strcmp(s, "RLD 3/3"));
    c.reloads = c.cfg.max_reloads = 255;
    sc_hud_limits(s, &c); CHECK("hud: longest limits fit", strlen(s) < SC_STATUS_LEN && !strcmp(s, "RLD 255/255"));
    c.rejected = 5000;
    sc_hud_refusals(s, &c); CHECK("hud: refusals capped and fit", !strcmp(s, "REFUSED 999"));
    c.state = SC_CLASH_DONE; c.wins[0] = 2; c.wins[1] = 1; c.draws = 1;
    sc_hud_title(s, &c);  CHECK("hud: final score", !strcmp(s, "FINAL 2-1 D1"));
    CHECK("hud: an unknown action is refused by the clash", sc_hud_event(SC_HUD_ACTIONS).d1 == 0);
    // the buttons' path: actions -> keys queue -> sc_midi_merge -> the engine's clash, as app.c posts them
    sc_midi_init(&r, 0x07, 0, 0xFFFF); sc_evq_init(&kq);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024);
    #define ACT(a) do { sc_event x_ = sc_hud_event(a); sc_evq_push(&kq, &x_); } while (0)
    #define HRUN(blocks) for (int b_ = 0; b_ < (blocks); b_++) { sc_midi_merge(&r, &kq, e.clock.tick); sc_engine_render(&e, out, SC_BLOCK); }
    #define UNTIL(cond) for (int g_ = 0; g_ < 200000 && !(cond); g_++) { HRUN(1); }
    ACT(SC_HUD_RELOAD); HRUN(2);
    CHECK("hud path: reload while idle refused", e.clash.state == SC_CLASH_IDLE && e.clash.rejected == 1);
    ACT(SC_HUD_START); HRUN(2);
    CHECK("hud path: start arms", e.clash.state == SC_CLASH_ARMED);
    UNTIL(e.clash.state == SC_CLASH_PLAYING);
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
          && e.clash.rejected == 0);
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
        /* SLAM (the DUBPLATE SLAM): a 30 ms noise crack, then the low thump dying (290 ms in all) */
        SFX_RUN(SC_SFX_SLAM); hp = 0; z = 0;
        for (uint32_t i = 0; i < m; i++) { int a = h[i] < 0 ? -h[i] : h[i]; if (a > hp) hp = a; }
        for (uint32_t i = 1; i < 1300u; i++) z += (h[i - 1] < 0) != (h[i] < 0);   /* the crack: noise */
        CHECK("sfx: SLAM lasts 0.29 s, <= -17 dBFS, a noisy crack first", sc_sfx_quiet(&s) && m >= 12780u && m <= 12800u + SC_RAMP_LEN + SC_BLOCK
              && hp <= SC_SFX_PEAK && hp > SC_SFX_PEAK / 3 && z > 300u);
        /* the one-shot sample (the pull-up's backspin, backspin_pcm.h at 16 kHz): its length at the engine's rate, under
         * the sfx peak; a stop fades it out; the synth plays beside it */
        {
            static const int8_t ramp8[64] = { 0, 40, 80, 120, 80, 40, 0, -40, -80, -120, -80, -40 };
            m = 0; hp = 0;
            sc_sfx_sample_adpcm(&s, SC_BACKSPIN_ADPCM, SC_BACKSPIN_LEN, SC_BACKSPIN_RATE);
            while (!sc_sfx_quiet(&s) && m + SC_BLOCK <= 120000u) {
                memset(acc, 0, sizeof acc); sc_sfx_render(&s, acc, SC_BLOCK);
                for (unsigned i = 0; i < SC_BLOCK; i++) { int a = acc[i] < 0 ? -acc[i] : acc[i]; if (a > hp) hp = a; }
                m += SC_BLOCK;
            }
            const uint32_t want = (uint32_t)((uint64_t)(SC_BACKSPIN_LEN - 1u) * 44100u / SC_BACKSPIN_RATE);
            CHECK("sfx: the backspin sample plays its 0.755 s at the engine's rate, <= -17 dBFS",
                  sc_sfx_quiet(&s) && s.shots == 1u && m + SC_BLOCK >= want && m <= want + SC_BLOCK && hp <= SC_SFX_PEAK && hp > SC_SFX_PEAK / 2);
            {   /* adpcm.h decodes both samples as the baker's own decode did (its SUM); the bong at its full length */
                const struct { const uint8_t *z; uint32_t len, sum; } A[2] = {
                    { SC_BACKSPIN_ADPCM, SC_BACKSPIN_LEN, SC_BACKSPIN_SUM }, { SC_BONG_ADPCM, SC_BONG_LEN, SC_BONG_SUM } };
                int ok = 1;
                for (unsigned j = 0; j < 2u; j++) {
                    sc_adpcm d = { 0, 0 };
                    uint32_t sum = 0;
                    for (uint32_t k = 0; k < A[j].len; k++) sum += (uint32_t)sc_adpcm_step(&d, sc_adpcm_code(A[j].z, k));
                    ok &= sum == A[j].sum;
                }
                CHECK("sfx: adpcm.h decodes the baked one-shots exactly as baked (backspin, bong)", ok);
            }
            sc_sfx_sample(&s, ramp8, 64, 1000u);   /* (a long one at 1 kHz: a stop ends it) */
            memset(acc, 0, sizeof acc); sc_sfx_render(&s, acc, SC_BLOCK); sc_sfx_stop(&s);
            for (int b = 0; b < 8 && !sc_sfx_quiet(&s); b++) { memset(acc, 0, sizeof acc); sc_sfx_render(&s, acc, SC_BLOCK); }
            CHECK("sfx: a stop fades the sample out within 8 blocks", sc_sfx_quiet(&s));
        }
#undef SFX_RUN
#undef PERIOD
    }
}

static int16_t sr_prev;   // the siren's last sample out, across siren_run and sr_zc (steps measured continuously)
static int siren_run(sc_siren *s, uint32_t blocks, int *peak, int *step, uint32_t *zc_first, uint32_t *zc_last)
{   // renders until quiet (returns the blocks) or blocks run out (0); zero crossings in the first / last 100 blocks
    int32_t acc[SC_BLOCK]; int16_t o[SC_BLOCK]; *peak = *step = 0; *zc_first = *zc_last = 0;
    if (sc_siren_quiet(s)) sr_prev = 0;   // from silence; else continuous with the last call
    for (uint32_t b = 0; b < blocks; b++) {
        memset(acc, 0, sizeof acc); sc_siren_render(s, acc, SC_BLOCK);
        for (unsigned i = 0; i < SC_BLOCK; i++) {
            o[i] = (int16_t)acc[i]; int a = o[i] < 0 ? -o[i] : o[i]; if (a > *peak) *peak = a;
            int16_t q = i ? o[i - 1] : sr_prev; int zc = (q < 0) != (o[i] < 0);
            if (b < 100) *zc_first += zc; else if (b >= blocks - 100) *zc_last += zc;
        }
        int m = max_step16(o, SC_BLOCK, sr_prev); if (m > *step) *step = m; sr_prev = o[SC_BLOCK - 1];
        if (sc_siren_quiet(s)) return (int)b + 1;
    }
    return 0;
}

static uint32_t sr_zc(sc_siren *s, uint32_t blocks, int *peak, int *step)
{   // blocks rendered on from the last call (no quiet stop): the zero crossings, the peak and the largest step
    int32_t acc[SC_BLOCK]; int16_t o[SC_BLOCK]; uint32_t zc = 0; *peak = *step = 0;
    for (uint32_t b = 0; b < blocks; b++) {
        memset(acc, 0, sizeof acc); sc_siren_render(s, acc, SC_BLOCK);
        for (unsigned i = 0; i < SC_BLOCK; i++) {
            o[i] = (int16_t)acc[i]; int a = o[i] < 0 ? -o[i] : o[i]; if (a > *peak) *peak = a;
            int16_t q = i ? o[i - 1] : sr_prev; zc += (q < 0) != (o[i] < 0);
        }
        int m = max_step16(o, SC_BLOCK, sr_prev); if (m > *step) *step = m; sr_prev = o[SC_BLOCK - 1];
    }
    return zc;
}
// the siren's TEMPO SYNC: n blocks of 32 (the engine's order: sync, render, the clock on); its phase's distance from the
// clock's grid now, in 2^-32 of a cycle (the square LFO: 0 on each note)
static uint32_t sync_run(sc_siren *s, sc_clock *c, uint32_t n)
{
    static int32_t acc[32];
    for (uint32_t b = 0; b < n; b++) { sc_siren_sync(s, c); sc_siren_render(s, acc, 32); sc_clock_advance(c, 32); }
    static const uint32_t T[3] = SC_SIREN_SYNC_TICKS;
    const uint32_t t = T[s->rate], q = 0xFFFFFFFFu / t;
    const uint32_t want = (c->tick % t) * q + (uint32_t)((double)c->acc / (c->rate * 6000.0) * q);
    const int32_t d = (int32_t)(s->lfo - want);
    return (uint32_t)(d < 0 ? -d : d);
}
static void test_siren_sync(void)
{
    static sc_synth sy; static sc_siren s; sc_clock c;
    sc_synth_init(&sy, 48000); sc_siren_init(&s, sy.inc_tab, 48000); sc_clock_init(&c, 48000, 12000);
    const uint32_t m2 = s.lfo_inc[SC_SIREN_MEDIUM];   // 2 Hz
    sc_siren_set_mode(&s, SC_SIREN_SQUARE);
    sc_siren_sync(&s, &c);
    CHECK("siren sync: off, the clock changes nothing", !s.sync && s.inc == m2);
    sc_siren_set_sync(&s, 1); sc_siren_sync(&s, &c);
    CHECK("siren sync: on, MEDIUM is 1/8 (4 Hz at 120 BPM)", s.sync && s.inc / 2u > m2 * 199u / 200u && s.inc / 2u < m2 * 201u / 200u);
    sc_siren_set_rate(&s, SC_SIREN_SLOW); sc_siren_sync(&s, &c);
    CHECK("siren sync: SLOW is 1/4 (2 Hz)", s.inc > m2 * 199u / 200u && s.inc < m2 * 201u / 200u);
    sc_siren_set_rate(&s, SC_SIREN_FAST); sc_siren_sync(&s, &c);
    CHECK("siren sync: FAST is 1/16 (8 Hz)", s.inc / 4u > m2 * 199u / 200u && s.inc / 4u < m2 * 201u / 200u);
    sc_siren_set_rate(&s, SC_SIREN_SLOW);
    sync_run(&s, &c, 750);                                // half a second idle: the clock on, 1/4 note = 1 beat
    sc_siren_fire(&s, 127);
    CHECK("siren sync: a fire mid-beat lands on the clock's grid", sync_run(&s, &c, 1) < 0x00400000u);
    CHECK("siren sync: ...still locked 2 s on", sync_run(&s, &c, 3000) < 0x00400000u);
    sc_clock_set_bpm(&c, 9000);
    sync_run(&s, &c, 150);
    CHECK("siren sync: a tempo change (120 -> 90): pulled back onto the grid", sync_run(&s, &c, 1500) < 0x00400000u
          && s.inc > m2 * 3u / 4u * 199u / 200u && s.inc < m2 * 3u / 4u * 201u / 200u);
    sc_siren_set_rate(&s, SC_SIREN_MANUAL);
    { const uint32_t l = s.lfo; sc_siren_sync(&s, &c); CHECK("siren sync: MANUAL: the LFO left alone", s.lfo == l); }
    sc_siren_set_rate(&s, SC_SIREN_FAST); sc_siren_set_sync(&s, 0); sc_siren_sync(&s, &c);
    CHECK("siren sync: off again: FAST's own 7 Hz", !s.sync && s.inc == s.lfo_inc[SC_SIREN_FAST]);
}
static uint32_t sr_on(sc_siren *s, uint32_t blocks, int lvl, uint32_t *edges)
{   // blocks rendered on: the blocks louder than lvl, and the shots (quiet, under lvl / 4, -> louder than lvl)
    int peak, step, armed = 1; uint32_t on = 0; *edges = 0;
    for (uint32_t b = 0; b < blocks; b++) {
        sr_zc(s, 1, &peak, &step); on += (uint32_t)(peak > lvl);
        if (armed && peak > lvl) (*edges)++, armed = 0; else if (peak < lvl / 4) armed = 1;
    }
    return on;
}
static void test_siren_shots(void)   // the lickshot modes (E-H), I CLASSIC, FINE
{
    static sc_synth sy; static sc_siren s;
    int peak, step; uint32_t ed;
    sc_synth_init(&sy, 44100); sc_siren_init(&s, sy.inc_tab, 44100);
    const uint32_t b0 = s.base;
    sc_siren_set_fine(&s, 4);
    CHECK("siren FINE: +4 quarters is a semitone up", s.base == sc_pitch_inc(sy.inc_tab, 75));
    sc_siren_set_fine(&s, 2);
    CHECK("siren FINE: +2 between", s.base > sc_pitch_inc(sy.inc_tab, 74) && s.base < sc_pitch_inc(sy.inc_tab, 75));
    sc_siren_set_fine(&s, 99); const int8_t hi = s.fine; sc_siren_set_fine(&s, -99);
    CHECK("siren FINE: clamped", hi == SC_SIREN_FINE_MAX && s.fine == SC_SIREN_FINE_MIN && s.base < b0);
    sc_siren_set_fine(&s, 0);
    // E LASER, SLOW: a zap falling, then silence till the next cycle
    sc_siren_set_mode(&s, SC_SIREN_LASER); sc_siren_set_rate(&s, SC_SIREN_SLOW); sc_siren_set_tune(&s, SC_SIREN_HIGH);
    sc_siren_fire(&s, 127); sr_prev = 0;
    const uint32_t z0 = sr_zc(&s, 8, &peak, &step); int pk = peak;
    sr_zc(&s, 120, &peak, &step);
    const uint32_t z1 = sr_zc(&s, 8, &peak, &step);
    CHECK("siren E LASER: the zap falls (pitch at ~100 ms well under its start), <= peak", z0 > z1 * 3 && pk > 2500 && pk <= SC_SIREN_PEAK);
    sr_zc(&s, 150, &peak, &step); sr_zc(&s, 400, &peak, &step);
    const int quiet = peak; sr_zc(&s, 1620, &peak, &step);
    const uint32_t z2 = sr_zc(&s, 8, &peak, &step);
    CHECK("siren E LASER: silent after the zap, the next cycle zaps again", quiet == 0 && z2 > z1 * 3);
    // E in MANUAL: a shot a fire, another an OCT+ press; OCT- a rising one
    sc_siren_set_rate(&s, SC_SIREN_MANUAL); sc_siren_fire(&s, 127); sr_zc(&s, 400, &peak, &step);
    sr_zc(&s, 10, &peak, &step); const int mq = peak;
    sc_siren_manual(&s, SC_SIREN_MAN_UP, 1); const uint32_t u0 = sr_zc(&s, 8, &peak, &step); sc_siren_manual(&s, SC_SIREN_MAN_UP, 0);
    sr_zc(&s, 300, &peak, &step);
    sc_siren_manual(&s, SC_SIREN_MAN_DOWN, 1); const uint32_t d0 = sr_zc(&s, 8, &peak, &step); sr_zc(&s, 120, &peak, &step);
    const uint32_t d1 = sr_zc(&s, 8, &peak, &step); sc_siren_manual(&s, SC_SIREN_MAN_DOWN, 0);
    CHECK("siren E MANUAL: silent between shots; OCT+ a zap down, OCT- a zap up", mq == 0 && u0 > d0 * 4 && d1 > d0 * 3);
    sc_siren_release(&s); sr_zc(&s, 200, &peak, &step);
    // F GUN, MEDIUM: shots at 16 a second in a burst, a gap at the cycle's end
    sc_siren_set_mode(&s, SC_SIREN_GUN); sc_siren_set_rate(&s, SC_SIREN_MEDIUM); sc_siren_set_tune(&s, SC_SIREN_LOW);
    sc_siren_fire(&s, 127); sr_prev = 0;
    const uint32_t on = sr_on(&s, 1378, 1500, &ed);   // 1 s: two cycles
    CHECK("siren F GUN: a burst of shots (crack and gap, ~12 in 1 s)", ed >= 10 && ed <= 16 && on > 100 && on < 1100);
    sc_siren_set_rate(&s, SC_SIREN_MANUAL); sc_siren_fire(&s, 127); sc_siren_manual(&s, SC_SIREN_MAN_UP, 1);
    sr_on(&s, 1378, 1500, &ed); sc_siren_manual(&s, SC_SIREN_MAN_UP, 0);
    CHECK("siren F MANUAL: OCT+ held, rapid fire on (~16 shots a second)", ed >= 14 && ed <= 18);
    sc_siren_release(&s); sr_zc(&s, 200, &peak, &step);
    // G HORN, MANUAL: a blast falling onto the pitch, held as long as the trigger
    sc_siren_set_mode(&s, SC_SIREN_HORN); sc_siren_set_fine(&s, -18);
    sc_siren_fire(&s, 127); sr_prev = 0; sr_zc(&s, 2756, &peak, &step);
    CHECK("siren G HORN: the blast held 2 s, <= peak, no click", peak > 2500 && peak <= SC_SIREN_PEAK && step < 2500 && !sc_siren_quiet(&s));
    sc_siren_release(&s); sr_zc(&s, 200, &peak, &step);
    CHECK("siren G HORN: the trigger off lets it go", sc_siren_quiet(&s));
    // H RICO, SLOW: the crack, then the whistle falling
    sc_siren_set_mode(&s, SC_SIREN_RICO); sc_siren_set_rate(&s, SC_SIREN_SLOW); sc_siren_set_fine(&s, 17);
    sc_siren_fire(&s, 127); sr_prev = 0; sr_zc(&s, 40, &peak, &step);
    const uint32_t r0 = sr_zc(&s, 40, &peak, &step); sr_zc(&s, 1220, &peak, &step);
    const uint32_t r1 = sr_zc(&s, 40, &peak, &step);
    CHECK("siren H RICOCHET: the whistle falls (~2 kHz -> ~900 Hz)", r0 * 10 > r1 * 18 && r0 * 10 < r1 * 28 && peak > 0);
    sc_siren_release(&s); sr_zc(&s, 200, &peak, &step);
    // I CLASSIC, MANUAL (no wobble): an octave's fall in 1 s
    sc_siren_set_mode(&s, SC_SIREN_CLASSIC); sc_siren_set_rate(&s, SC_SIREN_MANUAL); sc_siren_set_fine(&s, 0); sc_siren_set_tune(&s, SC_SIREN_HIGH);
    sc_siren_fire(&s, 127); sr_prev = 0; sr_zc(&s, 10, &peak, &step);
    const uint32_t c0 = sr_zc(&s, 60, &peak, &step); sr_zc(&s, 1500, &peak, &step);
    const uint32_t c1 = sr_zc(&s, 60, &peak, &step);
    CHECK("siren I CLASSIC: an octave's fall, held there, no click", c0 * 10 > c1 * 18 && c0 * 10 < c1 * 21 && step < 1200);
    sc_siren_manual(&s, SC_SIREN_MAN_UP, 1); sr_zc(&s, 2, &peak, &step);
    const uint32_t c2 = sr_zc(&s, 60, &peak, &step);
    CHECK("siren I CLASSIC: OCT+ falls again from the top", c2 * 10 > c1 * 17);
    sc_siren_silence(&s);
}
static void test_siren(void)   // the dub siren (LFO's: siren.h's panel, CC 18 its trigger)
{
    static sc_synth sy; static sc_siren s;
    int peak, step, pk2, st2; uint32_t z0, z1;
    sc_synth_init(&sy, 44100); sc_siren_init(&s, sy.inc_tab, 44100);
    CHECK("siren: idle quiet, MID / A SINE 1 / MEDIUM", sc_siren_quiet(&s) && siren_run(&s, 1, &peak, &step, &z0, &z1) == 1 && !peak
          && s.tune == SC_SIREN_MID && s.mode == SC_SIREN_SINE1 && s.rate == SC_SIREN_MEDIUM);
    sc_siren_fire(&s, 0);
    CHECK("siren: velocity 0 ignored", sc_siren_quiet(&s) && !s.hits);
    sc_siren_fire(&s, 127); int r = siren_run(&s, 200, &peak, &step, &z0, &z1);
    CHECK("siren: A SINE 1 sounds, -19..-17 dBFS, no click", !r && peak > 3600 && peak <= SC_SIREN_PEAK && step < 1200 && s.hits == 1);
    uint32_t lo = 0xFFFFFFFFu, hi = 0;
    for (int w = 0; w < 30; w++) { uint32_t z = sr_zc(&s, 50, &peak, &step); if (z < lo) lo = z; if (z > hi) hi = z; }   // ~1 s: 2 LFO cycles
    CHECK("siren: A's sine LFO swings the pitch up to an octave", hi * 10 > lo * 16 && hi * 10 < lo * 25 && step < 1200);
    r = siren_run(&s, 6000, &peak, &step, &z0, &z1);
    CHECK("siren: the trigger held, it holds (no time limit: a latch)", !r && peak > 3600);
    sc_siren_set_mode(&s, SC_SIREN_SQUARE);
    sr_zc(&s, 40, &peak, &step);
    CHECK("siren: a tone change while it sounds passes through silence, no click", s.mode == SC_SIREN_SQUARE && step < 1200);
    sc_siren_release(&s); r = siren_run(&s, 400, &peak, &step, &z0, &z1);
    CHECK("siren: the trigger off releases it, no click", r && (uint32_t)r * SC_BLOCK <= SC_SIREN_RELEASE + 2u * SC_BLOCK && step < 1200);
    // D SQUARE on the SLOW LFO: the high note first (a fifth up), then the base
    sc_siren_set_rate(&s, SC_SIREN_SLOW); sc_siren_fire(&s, 127);
    z0 = sr_zc(&s, 500, &peak, &step); sr_zc(&s, 700, &pk2, &st2); z1 = sr_zc(&s, 400, &pk2, &st2);
    CHECK("siren: D's square LFO: high-low a fifth (1.5:1), no click", z0 * 400 * 10 > z1 * 500 * 14 && z0 * 400 * 10 < z1 * 500 * 16 && step < 1200);
    // C TEST on the FAST LFO: keyed on and off
    sc_siren_set_mode(&s, SC_SIREN_TEST); sc_siren_set_rate(&s, SC_SIREN_FAST);
    { uint32_t quiet = 0, loud = 0;
      for (int b = 0; b < 1400; b++) { sr_zc(&s, 1, &peak, &step); if (peak < 50) quiet++; if (peak > 3600) loud++; }
      CHECK("siren: C's beep keyed by the square LFO (about half on, half off)", quiet > 400 && loud > 400 && s.mode == SC_SIREN_TEST); }
    // MANUAL: the LFO stopped, the switches the pitch
    sc_siren_set_rate(&s, SC_SIREN_MANUAL);
    sr_zc(&s, 20, &peak, &step);
    CHECK("siren: C in MANUAL, no switch: no beep", sr_zc(&s, 100, &peak, &step) == 0 && !peak);
    sc_siren_manual(&s, SC_SIREN_MAN_UP, 1); sr_zc(&s, 10, &peak, &step);
    CHECK("siren: C in MANUAL, OCT+ held: the beep", sr_zc(&s, 100, &peak, &step) > 0 && peak > 3600 && s.man == SC_SIREN_MAN_UP);
    sc_siren_manual(&s, SC_SIREN_MAN_UP, 0); sc_siren_set_mode(&s, SC_SIREN_SQUARE); sr_zc(&s, 20, &peak, &step);
    const uint32_t zb = sr_zc(&s, 400, &peak, &step);
    sc_siren_manual(&s, SC_SIREN_MAN_UP, 1); sr_zc(&s, 10, &peak, &step);
    const uint32_t zu = sr_zc(&s, 400, &peak, &step);
    sc_siren_manual(&s, SC_SIREN_MAN_UP, 0); sc_siren_manual(&s, SC_SIREN_MAN_DOWN, 1); sr_zc(&s, 10, &peak, &step);
    const uint32_t zd = sr_zc(&s, 400, &peak, &step);
    CHECK("siren: D in MANUAL: OCT+ a fifth up, OCT- a fifth under", zu * 10 > zb * 14 && zu * 10 < zb * 16 && zd * 30 > zb * 18 && zd * 30 < zb * 22);
    sc_siren_manual(&s, SC_SIREN_MAN_DOWN, 0); sc_siren_set_mode(&s, SC_SIREN_SINE2); sr_zc(&s, 30, &peak, &step);
    const uint32_t b0 = sr_zc(&s, 400, &peak, &step);
    sc_siren_manual(&s, SC_SIREN_MAN_DOWN, 1); sr_zc(&s, 10, &peak, &step);
    const uint32_t b1 = sr_zc(&s, 400, &peak, &step);
    sc_siren_manual(&s, SC_SIREN_MAN_DOWN, 0); sc_siren_manual(&s, SC_SIREN_MAN_UP, 1); sr_zc(&s, 10, &peak, &step);
    const uint32_t b2 = sr_zc(&s, 400, &peak, &step);
    CHECK("siren: B in MANUAL: OCT- does nothing, OCT+ an octave up", b1 * 20 > b0 * 19 && b1 * 20 < b0 * 21 && b2 * 10 > b0 * 18 && b2 * 10 < b0 * 22);
    sc_siren_manual(&s, SC_SIREN_MAN_UP, 0); sc_siren_set_mode(&s, SC_SIREN_SINE1); sr_zc(&s, 30, &peak, &step);
    sc_siren_manual(&s, SC_SIREN_MAN_UP, 1); sr_zc(&s, 200, &peak, &step);
    const uint32_t a1 = sr_zc(&s, 80, &peak, &step);
    sr_zc(&s, 400, &peak, &step);
    const uint32_t a2 = sr_zc(&s, 80, &peak, &step);
    CHECK("siren: A in MANUAL: OCT+ held glides up (no click)", a2 > a1 && step < 1200);
    sc_siren_release(&s);
    CHECK("siren: a release lets the manual switches go", !s.man);
    siren_run(&s, 400, &peak, &step, &z0, &z1);
    sc_siren_set_tune(&s, SC_SIREN_LOW); sc_siren_set_mode(&s, SC_SIREN_TEST); sc_siren_set_rate(&s, SC_SIREN_MANUAL);
    sc_siren_set_tune(&s, 3); sc_siren_set_mode(&s, SC_SIREN_MODES); sc_siren_set_rate(&s, 4);
    CHECK("siren: idle, a tone change at once; out of range ignored", s.mode == SC_SIREN_TEST && s.tune == SC_SIREN_LOW
          && s.rate == SC_SIREN_MANUAL && s.base == sc_pitch_inc(sy.inc_tab, 67));
    sc_siren_set_mode(&s, SC_SIREN_SINE1); sc_siren_set_rate(&s, SC_SIREN_MEDIUM);
    sc_siren_fire(&s, 127); siren_run(&s, 20, &peak, &step, &z0, &z1); sc_siren_stop(&s); r = siren_run(&s, 400, &peak, &step, &z0, &z1);
    CHECK("siren: a groove stop takes it out in ~6 ms", r && (uint32_t)r * SC_BLOCK <= 4u * SC_RAMP_LEN + 2u * SC_BLOCK);
    sc_siren_set_level(&s, 0); sc_ramp_set(&s.level, 0); sc_siren_fire(&s, 127); siren_run(&s, 200, &peak, &step, &z0, &z1);
    CHECK("siren: CC 19 level 0 mutes it", !peak);
    sc_ramp_set(&s.level, SC_Q15_ONE); sc_siren_fire(&s, 127); siren_run(&s, 5, &peak, &step, &z0, &z1); sc_siren_silence(&s);
    CHECK("siren: silence is immediate", sc_siren_quiet(&s) && siren_run(&s, 1, &peak, &step, &z0, &z1) == 1 && !peak);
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
    // HOLD (the dropout's silence): shut within its ramp
    sc_btin_duck(&b, SC_BTIN_HOLD); for (int k = 0; k < 20; k++) { bt_fill(&b, 20000, 20000, 256); bt_mix0(&b, d, 256, &clips); }
    CHECK("btin duck: HOLD shuts it", sc_ramp_gain(&b.duck) == 0 && !d[255]);
    sc_btin_duck(&b, SC_BTIN_OPEN); for (int k = 0; k < 40; k++) { bt_fill(&b, 20000, 20000, 256); bt_mix0(&b, d, 256, &clips); }
    CHECK("btin duck: reopens to nominal", d[255] == sc_mul_q15(20000, SC_BTIN_Q15));
    // panic: buffered frames dropped, gain to 0 over SC_RAMP_LEN even with new frames coming
    bt_fill(&b, 20000, 20000, 200); sc_btin_panic(&b);
    CHECK("btin panic: read position reset", !sc_btin_avail(&b) && b.rd == b.wr && b.gain.target == 0);
    bt_fill(&b, 20000, 20000, 256); bt_mix0(&b, d, 256, &clips);
    int pz = 1; for (unsigned i = SC_RAMP_LEN; i < 256; i++) pz &= d[i] == 0;
    CHECK("btin panic: gain ramps to 0, stays shut", pz && d[0] != 0);
    sc_btin_open(&b); bt_fill(&b, 20000, 20000, 128); bt_mix0(&b, d, 128, &clips);
    CHECK("btin open: back to nominal", d[127] == sc_mul_q15(20000, SC_BTIN_Q15));

    // engine: mixed into dry; MASTER, mute and CC 120 all reach it
    static sc_midi_router r; static sc_engine e; int16_t out[SC_BLOCK]; uint32_t ph = 0; int pk = 0;
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024);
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
static uint32_t asrc_cross;               // the last run's rising zero crossings, its settled 60 s (pitch: 1 kHz = 60000)
static int asrc_drift_hz(double ppm, uint32_t hz, int32_t *trim, uint32_t *fill_lo, uint32_t *fill_hi, int *d2max, sc_btin *b)
{
    static int16_t ring[2 * 4096]; int16_t d[SC_BLOCK], f[2 * 128]; double acc = 0, ph = 0;
    const double w = 2.0 * 3.14159265358979 * 1000.0 / (double)hz, rate = (double)hz / 44100.0 * (1.0 + ppm * 1e-6);
    int y1 = 0, y2 = 0, have = 0; uint32_t blocks = 120u * 44100u / SC_BLOCK;   // 120 s
    sc_btin_init(b, ring, 4096); sc_btin_rate(b, hz); *fill_lo = 4096; *fill_hi = 0; *d2max = 0; asrc_cross = 0;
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
            if (have >= 1 && y1 < 0 && d[i] >= 0) asrc_cross++;
            y2 = y1; y1 = d[i]; have++;
        }
    }
    *trim = b->src.trim;
    return !b->underruns && !b->overruns;
}
static int asrc_drift(double ppm, int32_t *trim, uint32_t *fill_lo, uint32_t *fill_hi, int *d2max, sc_btin *b)
{
    return asrc_drift_hz(ppm, 44100u, trim, fill_lo, fill_hi, d2max, b);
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
    // a 48 kHz stream (a TV's): read down to 44.1 by the base step, its drift trimmed as ever, its pitch kept
    for (unsigned i = 0; i < 2u; i++) {
        static sc_btin b; int32_t trim; uint32_t lo, hi; int d2; const double pp = i ? -800 : 800;
        int ok = asrc_drift_hz(pp, 48000u, &trim, &lo, &hi, &d2, &b);
        double got = (double)trim / 4294967296.0 * 1e6;   /* (of an output sample: the source ppm x 48 / 44.1) */
        char name[128]; snprintf(name, sizeof name, "asrc 48 kHz %+g ppm: no underrun/overrun, trim %+.1f ppm, fill %u..%u, 1 kHz kept (%u crossings / 60 s), d2 %d",
                                 pp, got, lo, hi, asrc_cross, d2);
        CHECK(name, ok && lo > 128u && hi < 4096u - 128u && d2 < 250 && asrc_cross > 59940u && asrc_cross < 60060u);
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
    sc_event c40 = { e.clock.tick, SC_EV_CC, 9, SC_PORT_LOCAL, SC_CC_BPM_SYNC, 127, SC_TRACK_CLASH }; sc_evq_push(&q, &c40); ca_run(&e, &q, &t, 0, 0, 0, 1);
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
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024);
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
    for (int b = 0; b < 100000 && e.clash.round == 0; b++) sc_engine_render(&e, out, SC_BLOCK);
    CHECK("clash mode: 16 bars on, side B's volley, no JUDGE between", e.clash.state == SC_CLASH_PLAYING && e.clash.side == 1
          && e.clash.round == 1 && last_go(&e.clash) == v0 + 16u * SC_CLASH_BAR);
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

static void bt_feed(sc_btin *b, uint32_t n) { bt_fill(b, 8000, 8000, n); }
static void tune_run(sc_engine *e, int16_t *out, uint32_t blocks, int feed)
{
    for (uint32_t i = 0; i < blocks; i++) { if (feed) bt_feed(e->bt, SC_BLOCK); sc_engine_render(e, out, SC_BLOCK); }
}
static void ho_cmd(sc_midi_router *r, const sc_engine *e, uint8_t cmd);
// ---- TUBBY DROP: the gesture's read (gesture.h) and the engine's gate, hold and restore (tubby.h) ----
static void td_kills(sc_midi_router *r, sc_engine *e, int16_t *out, uint8_t v, uint32_t gap_blocks)   // SUB..TOPS, a gap apart
{
    for (uint8_t b = 0; b < 4u; b++) {
        sc_midi_ingress(r, SC_PORT_USB, e->clock.tick, 0xB9, (uint8_t)(SC_CC_ISO_SUB + b), v);
        tune_run(e, out, gap_blocks ? gap_blocks : 1u, e->bt != 0);
    }
}
static void test_tubby_gest(void)
{
    sc_gest g; sc_gest_hit h;
    sc_gest_init(&g); sc_gest_echo(&g, 400, 16000);   // a long, intense echo already set
    int ok = sc_gest_cc(&g, SC_CC_ISO_SUB, 127, 1000, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_DROPOUT;
    sc_gest_cc(&g, SC_CC_ISO_BASS, 127, 1500, 0); sc_gest_cc(&g, SC_CC_ISO_MIDS, 127, 2200, 0);
    ok &= !sc_gest_tdrop_req(&g);
    sc_gest_cc(&g, SC_CC_ISO_TOPS, 127, 2900, 0);
    CHECK("tdrop: the four kills inside 2 s, the echo long: asked (the first kill still its own DROP-OUT)", ok && sc_gest_tdrop_req(&g) && !sc_gest_tdrop_req(&g));
    for (uint8_t b = 0; b < 4u; b++) sc_gest_cc(&g, (uint8_t)(SC_CC_ISO_SUB + b), 0, 4000u + b, 0);
    for (uint8_t b = 0; b < 4u; b++) sc_gest_cc(&g, (uint8_t)(SC_CC_ISO_SUB + b), 127, 10000u + 700u * b, 0);   /* 2.1 s */
    CHECK("tdrop: the four kills over 2.1 s: not asked", !sc_gest_tdrop_req(&g) && g.td_kill == 15u);
    for (uint8_t b = 0; b < 4u; b++) sc_gest_cc(&g, (uint8_t)(SC_CC_ISO_SUB + b), 0, 13000u + b, 0);
    sc_gest_echo(&g, 400, 9000);          /* INTENSITY under CHOP THROW's 80 */
    for (uint8_t b = 0; b < 4u; b++) sc_gest_cc(&g, (uint8_t)(SC_CC_ISO_SUB + b), 127, 20000u + 300u * b, 0);
    CHECK("tdrop: inside 2 s with no long delay set: not asked (plain DROP-OUTs)", !sc_gest_tdrop_req(&g));
    sc_gest_init(&g);
    CHECK("tdrop: lands as a KING TUBBY combo, its callout TUBBY", sc_gest_special(&g, SC_GM_TUBBY_DROP, 5000, 0) && sc_gest_take(&g, &h)
          && h.move == SC_GM_TUBBY_DROP && h.combo && !strcmp(sc_gest_name(SC_GM_TUBBY_DROP), "TUBBY DROP")
          && sc_gest_callout(SC_GM_TUBBY_DROP) == SC_CALL_TUBBY);
}
static void test_tubby(void)
{
    static sc_midi_router r; static sc_engine e; int16_t out[SC_BLOCK];
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, SC_DUB_SEND_BYTES / 2);
    sc_event n = { 0, SC_EV_NOTE_ON, 0, SC_PORT_LOCAL, 48, 110, SC_TRACK_SYNTH }; sc_evq_push(&r.in, &n);
    CC10X(SC_CC_ECHO_SEND, 127); CC10X(SC_CC_ECHO_RATE, 0); CC10X(SC_CC_ECHO_HEADS, 127); CC10X(SC_CC_ECHO_FB, 20);
    CC10X(SC_CC_ISO_SUB + 1, 127); CC10X(SC_CC_ISO_SUB + 1, 0);   /* (a band killed and opened: the strip's "before" all open) */
    tune_run(&e, out, 200, 0);
    td_kills(&r, &e, out, 127, 40);
    ho_cmd(&r, &e, SC_CLASH_TUBBY); tune_run(&e, out, 2, 0);
    CHECK("tubby: no long delay already set: refused, the kills left in (plain DROP-OUTs)", !e.tubby.on && e.tubby.why == SC_TUBBY_NO_ECHO
          && e.pre.kill == 15u && e.tubby.fires == 0);
    td_kills(&r, &e, out, 0, 1);
    CC10X(SC_CC_ECHO_FB, 110); tune_run(&e, out, 20, 0);
    const int16_t l1 = e.pre.lvl[1];
    td_kills(&r, &e, out, 127, 40);
    ho_cmd(&r, &e, SC_CLASH_TUBBY); tune_run(&e, out, 2, 0);
    CHECK("tubby: the four kills with the long delay set: TUBBY DROP, PUSH on, the strip held", e.tubby.on && e.tubby.fires == 1
          && e.echo.push && e.pre.kill == 15u && !e.tubby.vol);
    tune_run(&e, out, 200, 0);
    int32_t ret = 0; for (uint32_t i = 0; i < SC_BLOCK; i++) ret |= e.fx_ret[i];
    CHECK("tubby: the dry gone, the echo's tail ringing", e.tubby.on && ret);
    for (int i = 0; i < 4000 && e.tubby.on; i++) tune_run(&e, out, 1, 0);
    CHECK("tubby: a bar on, put back: the kills open, PUSH off as before, the EQ kept", !e.tubby.on && e.tubby.ends[SC_TUBBY_END_TAIL] == 1
          && e.pre.kill == 0 && e.pre.held == 0 && !e.echo.push && e.pre.lvl[1] == l1
          && e.clock.tick - e.tubby.t0 >= SC_TUBBY_TICKS && e.clock.tick - e.tubby.t0 <= SC_TUBBY_TICKS + 1u);
    td_kills(&r, &e, out, 127, 4); ho_cmd(&r, &e, SC_CLASH_TUBBY); tune_run(&e, out, 2, 0);
    CHECK("tubby: again inside its cooldown (HOME): refused", !e.tubby.on && e.tubby.why == SC_TUBBY_TAKEN);
    td_kills(&r, &e, out, 0, 1); tune_run(&e, out, 4u * 44100u / SC_BLOCK, 0);
    td_kills(&r, &e, out, 127, 4); ho_cmd(&r, &e, SC_CLASH_TUBBY); tune_run(&e, out, 2, 0);
    CHECK("tubby: past it: taken", e.tubby.on && e.tubby.fires == 2);
    sc_midi_ingress(&r, SC_PORT_USB, e.clock.tick, 0xB9, SC_CC_ISO_MIDS, 0); tune_run(&e, out, 2, 0);
    CHECK("tubby: a band opened by the player: over early, PUSH back, the player's other kills kept",
          !e.tubby.on && e.tubby.ends[SC_TUBBY_END_OPENED] == 1 && !e.echo.push && e.pre.kill == 0x0Bu);
    td_kills(&r, &e, out, 0, 1); tune_run(&e, out, 4u * 44100u / SC_BLOCK, 0);
    CC10X(SC_CC_ECHO_PUSH, 127); tune_run(&e, out, 2, 0);   /* PUSH already held: put back on */
    td_kills(&r, &e, out, 127, 4); ho_cmd(&r, &e, SC_CLASH_TUBBY); tune_run(&e, out, 2, 0);
    const int on3 = e.tubby.on;
    sc_event pu = { e.clock.tick, SC_EV_CLASH, 0, 0, SC_CLASH_REWIND, 0, SC_TRACK_GLOBAL }; sc_evq_push(&r.in, &pu); tune_run(&e, out, 2, 0);
    CHECK("tubby: a PULL-UP in it: let go at once, the kills open, PUSH as it was (held), no duck left", on3 && !e.tubby.on
          && e.tubby.ends[SC_TUBBY_END_CANCEL] == 1 && e.pre.kill == 0 && e.echo.push && !e.scrub.duck);
    CC10X(SC_CC_ECHO_PUSH, 0); tune_run(&e, out, 4u * 44100u / SC_BLOCK, 0);
    sc_event lv = { e.clock.tick, SC_EV_CLASH, 0, 0, SC_CLASH_TUBBY, 0, SC_TRACK_GLOBAL };
    CHECK("tubby: no kills in: refused", (sc_evq_push(&r.in, &lv), tune_run(&e, out, 2, 0), e.tubby.why == SC_TUBBY_NO_KILLS));
}
static void test_smoke(void)   // the smoke-out's engine half (SC_CLASH_SMOKE): the duck and the bong, the duck off
{
    static sc_midi_router r; static sc_engine e; int16_t out[SC_BLOCK];
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024);
    sc_event s1 = { 0, SC_EV_CLASH, 0, 0, SC_CLASH_SMOKE, 1, SC_TRACK_GLOBAL }; sc_evq_push(&r.in, &s1); tune_run(&e, out, 40, 0);
    CHECK("smoke: the music faded out, the bong hit playing (4.26 s of it)", e.smk_duck && e.co_dry_duck.target == 0
          && !sc_sfx_quiet(&e.sfx) && e.sfx.slen == SC_SMOKE_BONG_MS * 8u);   /* (8 kHz) */
    sc_event s2 = { e.clock.tick, SC_EV_CLASH, 0, 0, SC_CLASH_SMOKE, 2, SC_TRACK_GLOBAL }; sc_evq_push(&r.in, &s2); tune_run(&e, out, 4, 0);
    CHECK("smoke: the bong over, the cough (unbaked here: nothing said, nothing held)", !e.smk_say && e.smk_duck && sc_speech_quiet(&e.speech));
    tune_run(&e, out, 4300u * 44100u / 1000u / SC_BLOCK, 0);
    CHECK("smoke: the bong over, the music still out", sc_sfx_quiet(&e.sfx) && e.co_dry_duck.target == 0 && sc_ramp_done(&e.co_dry_duck));
    sc_event s0 = { e.clock.tick, SC_EV_CLASH, 0, 0, SC_CLASH_SMOKE, 0, SC_TRACK_GLOBAL }; sc_evq_push(&r.in, &s0); tune_run(&e, out, SC_SMOKE_FADE_UP / SC_BLOCK + 8u, 0);
    CHECK("smoke: the music faded back in (to unity)", !e.smk_duck && e.co_dry_duck.target == SC_Q15_ONE && sc_ramp_done(&e.co_dry_duck));
}
static void test_tubby_clash(void)   // side A's volley on BT: once a volley; the DUBPLATE SLAM cuts it; a volley's end too
{
    static sc_midi_router r; static sc_engine e; static sc_btin b; static int16_t ring[2 * 4096]; int16_t out[SC_BLOCK];
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, SC_DUB_SEND_BYTES / 2); e.clash.cfg.chain = 1;
    sc_btin_init(&b, ring, 4096); sc_engine_attach_btin(&e, &b);
    CC10X(SC_CC_ECHO_SEND, 127); CC10X(SC_CC_ECHO_RATE, 0); CC10X(SC_CC_ECHO_HEADS, 127); CC10X(SC_CC_ECHO_FB, 110);
    bt_feed(&b, 2048); tune_run(&e, out, 1000, 1);
    CC10X(SC_CC_CLASH_START, 127);
    for (int i = 0; i < 20000 && e.clash.state != SC_CLASH_PLAYING; i++) tune_run(&e, out, 1, 1);
    tune_run(&e, out, 200, 1);
    td_kills(&r, &e, out, 127, 4); ho_cmd(&r, &e, SC_CLASH_TUBBY); tune_run(&e, out, 2, 1);
    const int on = e.tubby.on && e.tubby.vol == e.clash.round + 1u && e.clash.side == 0;
    const uint32_t req = e.handoff.req, nx = e.slam_nexts;
    ho_cmd(&r, &e, SC_CLASH_SLAM); tune_run(&e, out, 2, 1);
    CHECK("tubby clash: side A's volley: taken; a DUBPLATE SLAM in it: let go at once, the kills open, one NEXT, the stream at full",
          on && !e.tubby.on && e.tubby.ends[SC_TUBBY_END_CANCEL] == 1 && e.pre.kill == 0 && e.handoff.req == req + 1u
          && e.slam_nexts == nx + 1u && b.duck.target == SC_Q15_ONE);
    tune_run(&e, out, 40, 1);
    CHECK("tubby clash: the NEXT sent once (AVRCP single-fire)", e.handoff.req == req + 1u);
    td_kills(&r, &e, out, 0, 1); td_kills(&r, &e, out, 127, 4); ho_cmd(&r, &e, SC_CLASH_TUBBY); tune_run(&e, out, 2, 1);
    CHECK("tubby clash: again in the same volley: refused (once a volley)", !e.tubby.on && e.tubby.why == SC_TUBBY_TAKEN);
    td_kills(&r, &e, out, 0, 1);
    for (int i = 0; i < 200000 && e.clash.side == 0; i++) tune_run(&e, out, 1, 1);
    for (int i = 0; i < 20000 && e.clash.state != SC_CLASH_PLAYING; i++) tune_run(&e, out, 1, 1);
    td_kills(&r, &e, out, 127, 4); ho_cmd(&r, &e, SC_CLASH_TUBBY); tune_run(&e, out, 2, 1);
    CHECK("tubby clash: side B's volley: refused", !e.tubby.on && e.tubby.why == SC_TUBBY_GATE);
    td_kills(&r, &e, out, 0, 1);
    for (int i = 0; i < 400000 && e.clash.state != SC_CLASH_JUDGE; i++) tune_run(&e, out, 1, 1);
    td_kills(&r, &e, out, 127, 4); ho_cmd(&r, &e, SC_CLASH_TUBBY); tune_run(&e, out, 2, 1);
    CHECK("tubby clash: the judge (between volleys): refused", !e.tubby.on && e.tubby.why == SC_TUBBY_GATE);
    td_kills(&r, &e, out, 0, 1);
    ho_cmd(&r, &e, SC_CLASH_VERDICT);        /* (side A's round: the next pair's) */
    for (int i = 0; i < 400000 && !(e.clash.side == 0 && e.clash.state == SC_CLASH_PLAYING); i++) tune_run(&e, out, 1, 1);
    td_kills(&r, &e, out, 127, 4); ho_cmd(&r, &e, SC_CLASH_TUBBY); tune_run(&e, out, 2, 1);
    const int on2 = e.tubby.on; const uint32_t c0 = e.tubby.ends[SC_TUBBY_END_CANCEL];
    for (int i = 0; i < 400000 && e.tubby.on; i++) { e.tubby.t0 = e.clock.tick; tune_run(&e, out, 1, 1); }   /* (held past its bar) */
    CHECK("tubby clash: the next volley: taken again; held to the volley's end: cancelled there, put back, nothing left muted",
          on2 && !e.tubby.on && e.tubby.ends[SC_TUBBY_END_CANCEL] == c0 + 1u && e.clash.side == 1 && e.pre.kill == 0);
    for (int i = 0; i < 400000 && e.clash.state != SC_CLASH_JUDGE; i++) tune_run(&e, out, 1, 1);
    ho_cmd(&r, &e, SC_CLASH_VERDICT);
    for (int i = 0; i < 400000 && !(e.clash.side == 0 && e.clash.state == SC_CLASH_PLAYING); i++) tune_run(&e, out, 1, 1);
    td_kills(&r, &e, out, 0, 1); td_kills(&r, &e, out, 127, 4); ho_cmd(&r, &e, SC_CLASH_TUBBY); tune_run(&e, out, 2, 1);
    const int on4 = e.tubby.on;
    CC10X(SC_CC_CLASH_ABORT, 127); tune_run(&e, out, 2, 1);
    CHECK("tubby clash: ABORT (back to HOME) in it: put back, the kills open, not left on", on4 && !e.tubby.on && e.pre.kill == 0);
}
static void test_next_militant(void)   // MILITANT (setup bit 6): 32-bar volleys, the next song at side B's start too
{
    static sc_midi_router r; static sc_engine e; static sc_btin b; static int16_t ring[2 * 4096]; int16_t out[SC_BLOCK];
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); e.clash.cfg.chain = 1;
    sc_btin_init(&b, ring, 4096); sc_engine_attach_btin(&e, &b);
    bt_feed(&b, 2048); tune_run(&e, out, 1000, 1);
    sc_event su = { e.clock.tick, SC_EV_CLASH, 0, 0, SC_CLASH_SETUP, (uint8_t)(sc_clash_setup_arg(1, 2) | SC_CLASH_SETUP_MILITANT), SC_TRACK_GLOBAL };
    sc_evq_push(&r.in, &su); tune_run(&e, out, 2, 1);
    CC10X(SC_CC_CLASH_START, 127);
    for (int i = 0; i < 20000 && e.clash.state != SC_CLASH_PLAYING; i++) tune_run(&e, out, 1, 1);
    const uint32_t req = e.handoff.req, t0 = e.clash.t0;
    for (int i = 0; i < 200000 && e.clash.side == 0; i++) tune_run(&e, out, 1, 1);
    tune_run(&e, out, 50, 1);
    CHECK("militant: side A's 32 bars, then side B on its own song (a NEXT at its start)", e.clash.cfg.round_ticks == 32u * SC_CLASH_BAR
          && e.clash.side == 1 && e.clash.t0 - t0 == 32u * SC_CLASH_BAR && e.handoff.req == req + 1u);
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

static void usb_tune_run(sc_engine *e, int16_t *out, const int16_t *src, uint32_t blocks, int feed)
{
    for (uint32_t i = 0; i < blocks; i++) { sc_usbroute_block(&e->usbr, SC_BLOCK); sc_engine_usb_block(e, feed ? src : 0); sc_engine_render(e, out, SC_BLOCK); }
}
static void test_tune_usb(void)   // Clash mode: the USB stream under the Bluetooth stream's tune rules (no BT attached)
{
    static sc_midi_router r; static sc_engine e; static int16_t src[SC_BLOCK]; int16_t out[SC_BLOCK];
    for (uint32_t i = 0; i < SC_BLOCK; i++) src[i] = (int16_t)(i & 1u ? 8000 : -8000);
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); e.clash.cfg.chain = 1;
    sc_engine_usb_in(&e, 1); sc_usbroute_want(&e.usbr, 1);
    usb_tune_run(&e, out, src, 1000, 1);   // the route open, ~0.7 s clean
    CHECK("usb tune: no clash: NONE, USB the source", e.tune == SC_TUNE_NONE && e.st_usb && sc_engine_source(&e) == SC_SRC_USB);
    CC10X(SC_CC_CLASH_START, 127); usb_tune_run(&e, out, src, 1, 1);
    CHECK("usb tune: GO with USB running clean: it is the tune", e.tune == SC_TUNE_BT);
    while (e.clash.state != SC_CLASH_PLAYING) usb_tune_run(&e, out, src, 1, 1);
    usb_tune_run(&e, out, src, 100, 1);
    for (int i = 0; i < 2000 && e.tune == SC_TUNE_BT; i++) usb_tune_run(&e, out, src, 1, 0);
    CHECK("usb tune: no frames past the grace: DROP, the round runs on", e.tune == SC_TUNE_DROP && e.tune_falls == 1
          && e.st_dry >= SC_TUNE_GRACE(44100u) && e.st_dry < SC_TUNE_GRACE(44100u) + SC_BLOCK && e.clash.state == SC_CLASH_PLAYING);
    usb_tune_run(&e, out, src, 700, 1);
    CHECK("usb tune: back clean: held silent till the bar (not the source)", e.tune == SC_TUNE_DROP && e.tune_pending == 2
          && sc_engine_source(&e) == SC_SRC_SYNTH);
    for (int i = 0; i < 6000 && e.tune != SC_TUNE_BT; i++) usb_tune_run(&e, out, src, 1, 1);
    CHECK("usb tune: on the bar line it fades back in", e.tune == SC_TUNE_BT && e.tune_backs == 1 && e.clock.tick % SC_CLASH_BAR < 2u
          && e.usbr.in.target == SC_USBR_LEVEL && sc_ramp_gain(&e.usbr.in) < SC_USBR_LEVEL && sc_engine_source(&e) == SC_SRC_USB);
    usb_tune_run(&e, out, src, 200, 1);
    CHECK("usb tune: open again (ramped)", sc_ramp_gain(&e.usbr.in) == SC_USBR_LEVEL);
}
static void test_tune(void)   // Clash mode: the Bluetooth stream as the volley's tune; a dropout held silent, faded back
{
    static sc_midi_router r; static sc_engine e; static int16_t ring[2 * 4096]; static sc_btin b; int16_t out[SC_BLOCK];
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); e.clash.cfg.chain = 1;
    sc_btin_init(&b, ring, 4096); sc_engine_attach_btin(&e, &b);
    bt_feed(&b, 2048); tune_run(&e, out, 1000, 1);   // ~0.7 s clean
    CHECK("tune: no clash: NONE", e.tune == SC_TUNE_NONE);
    CC10X(SC_CC_CLASH_START, 127); tune_run(&e, out, 1, 1);
    CHECK("tune: GO with the stream running clean: it is the tune", e.tune == SC_TUNE_BT);
    while (e.clash.state != SC_CLASH_PLAYING) tune_run(&e, out, 1, 1);
    tune_run(&e, out, 100, 1);
    CHECK("tune: the volley plays the stream, open", b.duck.target == SC_Q15_ONE && !b.starved);
    tune_run(&e, out, 64, 0);         // the ring drains (~46 ms) ...
    for (int i = 0; i < 2000 && e.tune == SC_TUNE_BT; i++) tune_run(&e, out, 1, 0);
    CHECK("tune: the drop waits out the grace (250 ms starved)", e.bt_dry >= SC_TUNE_GRACE(44100u) && e.bt_dry < SC_TUNE_GRACE(44100u) + SC_BLOCK);
    CHECK("tune: starved past the grace: DROP, held silent, the round runs on", e.tune == SC_TUNE_DROP && e.tune_falls == 1
          && e.clash.state == SC_CLASH_PLAYING);
    tune_run(&e, out, 2, 0);
    CHECK("tune: the stream's duck shut (HOLD)", b.duck.target == 0);
    bt_feed(&b, 2048); tune_run(&e, out, 700, 1);   // back: ~0.5 s clean
    CHECK("tune: the stream back clean: a fade back pending on the next bar", e.tune == SC_TUNE_DROP && e.tune_pending == 2
          && e.tune_at % SC_CLASH_BAR == 0 && b.duck.target == 0);
    tune_run(&e, out, 30, 0); tune_run(&e, out, 2756 / 8 + 30, 0);
    CHECK("tune: it drops again before the bar: still held", e.tune == SC_TUNE_DROP && !e.tune_pending && b.duck.target == 0);
    bt_feed(&b, 2048);
    for (int i = 0; i < 6000 && e.tune != SC_TUNE_BT; i++) tune_run(&e, out, 1, 1);
    CHECK("tune: on the bar line the stream fades back in", e.tune == SC_TUNE_BT && e.tune_backs == 1 && e.clock.tick % SC_CLASH_BAR < 2u);
    tune_run(&e, out, 200, 1);
    CHECK("tune: the stream back open (ramped)", b.duck.target == SC_Q15_ONE && sc_ramp_gain(&b.duck) == SC_Q15_ONE && !b.starved);
    const uint32_t r0 = e.clash.round;
    for (int i = 0; i < 100000 && e.clash.round == r0; i++) tune_run(&e, out, 1, 1);
    CHECK("tune: the next volley keeps the stream as its tune", e.tune == SC_TUNE_BT && e.tune_falls == 1);
    for (int i = 0; i < 400000 && e.clash.state != SC_CLASH_JUDGE; i++) tune_run(&e, out, 1, 1);
    tune_run(&e, out, 2, 0);
    CHECK("tune: the clash over: NONE, the stream released", e.tune == SC_TUNE_NONE && b.duck.target != 0);
    CC10X(SC_CC_CLASH_ABORT, 127); tune_run(&e, out, 1, 0);
    tune_run(&e, out, 3000, 0); CC10X(SC_CC_CLASH_START, 127); tune_run(&e, out, 1, 0);
    while (e.clash.state != SC_CLASH_PLAYING) tune_run(&e, out, 1, 0);
    tune_run(&e, out, 1, 0);
    CHECK("tune: no stream at GO: NONE, the round on the clock, no drop counted", e.tune == SC_TUNE_NONE && e.tune_falls == 1);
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
    static sc_midi_router r; static sc_engine e; int16_t out[SC_BLOCK];
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024);
    sc_event n = { 0, SC_EV_NOTE_ON, 0, SC_PORT_LOCAL, 48, 110, SC_TRACK_SYNTH }; sc_evq_push(&r.in, &n);
    CC10X(SC_CC_ECHO_SEND, 127); tune_run(&e, out, 300, 0);
    int32_t pk = 0, ret = 0; for (uint32_t i = 0; i < SC_BLOCK; i++) { pk |= e.dry[i]; ret |= e.fx_ret[i]; }
    CHECK("kill pre-FX: the note in the dry block, the echo returning", pk && ret);
    for (uint8_t c = SC_CC_ISO_SUB; c <= SC_CC_ISO_TOPS; c++) CC10X(c, 127);
    tune_run(&e, out, 40, 0);                // past the 10 ms ramps
    int32_t big = 0; ret = 0;
    for (uint32_t i = 0; i < SC_BLOCK; i++) { const int32_t a = e.dry[i] < 0 ? -e.dry[i] : e.dry[i]; if (a > big) big = a; ret |= e.fx_ret[i]; }
    CHECK("kill pre-FX: every band killed: the melodica (the synth) bypasses the kills, whole in the dry block",
          e.pre.kill == 15u && big > 2000);
    { sc_event f = { e.clock.tick, SC_EV_NOTE_OFF, 0, SC_PORT_LOCAL, 48, 0, SC_TRACK_SYNTH }; sc_evq_push(&r.in, &f); }
    for (int b = 0; b < 4000 && !sc_synth_quiet(&e.synth); b++) sc_engine_render(&e, out, SC_BLOCK);
    big = 0; ret = 0;
    for (uint32_t i = 0; i < SC_BLOCK; i++) { const int32_t a = e.dry[i] < 0 ? -e.dry[i] : e.dry[i]; if (a > big) big = a; ret |= e.fx_ret[i]; }
    CHECK("kill pre-FX: every band killed: the dry block (the sends' input) silent, the echo's tail rings on",
          e.pre.kill == 15u && big <= 2 && ret);
    { CC10X(SC_CC_DSIREN, 127); int32_t sp = 0;   // the dub siren comes in after the band kills: never cut by them
      for (int b = 0; b < 60; b++) { sc_engine_render(&e, out, SC_BLOCK); for (uint32_t i = 0; i < SC_BLOCK; i++) { int32_t a = e.dry[i] < 0 ? -e.dry[i] : e.dry[i]; if (a > sp) sp = a; } }
      CHECK("kill pre-FX: every band killed, the dub siren still sounds (in the dry block: the sends carry it)", e.pre.kill == 15u && sp > 2000);
      CC10X(SC_CC_DSIREN, 0); for (int b = 0; b < 4000 && !sc_siren_quiet(&e.dsiren); b++) sc_engine_render(&e, out, SC_BLOCK); }
    CC10X(SC_CC_SIREN_TUNE, sc_siren_tune_cc(SC_SIREN_HIGH, -7)); CC10X(SC_CC_SIREN_MODE, sc_siren_mode_cc(SC_SIREN_RICO));
    sc_engine_render(&e, out, SC_BLOCK);
    { const int ok = e.dsiren.tune == SC_SIREN_HIGH && e.dsiren.fine == -7 && e.dsiren.next == SC_SIREN_RICO;
      CC10X(SC_CC_SIREN_TUNE, sc_siren_tune_cc(SC_SIREN_LOW, SC_SIREN_FINE_MAX)); CC10X(SC_CC_SIREN_MODE, 127); sc_engine_render(&e, out, SC_BLOCK);
      const int ok2 = e.dsiren.tune == SC_SIREN_LOW && e.dsiren.fine == SC_SIREN_FINE_MAX && e.dsiren.next == SC_SIREN_CLASSIC;
      CC10X(SC_CC_SIREN_TUNE, 127); sc_engine_render(&e, out, SC_BLOCK);
      CHECK("siren CCs: 108 TUNE + FINE, 109 MODE (A-I), the top clamped", ok && ok2 && e.dsiren.tune == SC_SIREN_HIGH && e.dsiren.fine == SC_SIREN_FINE_MAX);
      CC10X(SC_CC_SIREN_TUNE, sc_siren_tune_cc(SC_SIREN_MID, 0)); CC10X(SC_CC_SIREN_MODE, sc_siren_mode_cc(SC_SIREN_SINE1)); sc_engine_render(&e, out, SC_BLOCK); }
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
          && !sc_midi_tracks_of(&r, 9, SC_EV_CC, SC_CC_PHASER_RATE) && sc_cc_fx(SC_CC_DSIREN_LEVEL) && !sc_cc_fx(SC_CC_SLAM));
    // the engine: the siren into the sends, the combo (BT the source, as test_handoff)
    static sc_engine e; static int16_t ring[2 * 4096]; static sc_btin bt; int16_t out[SC_BLOCK];
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); e.clash.cfg.chain = 1;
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
    CC10X(SC_CC_SLAM, 0); CC10X(SC_CC_SLAM, 127); tune_run(&e, out, 2, 1);
    CHECK("combo: CC 92 REWIND then a fader slam between volleys: one NEXT now", e.scrub.rewinds == 1 && e.combos == 1 && !e.combo_pending
          && e.handoff.req == rq + 1u);
    ho_cmd(&r, &e, SC_CLASH_REWIND); tune_run(&e, out, 2, 1); sc_engine_live(&e, 1);
    const uint32_t hl = e.handoff.held[SC_HO_LIVE];
    CC10X(SC_CC_SLAM, 0); CC10X(SC_CC_SLAM, 127); tune_run(&e, out, 2, 1); sc_engine_live(&e, 0);
    CHECK("combo: under live MIDI the NEXT is held (LIVE, counted)", e.combos == 2 && e.handoff.req == rq + 1u && e.handoff.held[SC_HO_LIVE] == hl + 1u);
    CC10X(SC_CC_SLAM, 0); tune_run(&e, out, 2, 1); CC10X(SC_CC_SLAM, 127); tune_run(&e, out, 2, 1);
    CHECK("combo: a slam with no REWIND before it: nothing", e.combos == 2 && e.handoff.req == rq + 1u);
    ho_cmd(&r, &e, SC_CLASH_REWIND); tune_run(&e, out, 2, 1); while (e.clock.tick - e.combo_rw_at <= SC_COMBO_TICKS) tune_run(&e, out, 1, 1);   // > a bar later
    CC10X(SC_CC_SLAM, 0); CC10X(SC_CC_SLAM, 127); tune_run(&e, out, 2, 1);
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
    CC10X(SC_CC_SLAM, 0); CC10X(SC_CC_SLAM, 127); tune_run(&e, out, 2, 1);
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
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); e.clash.cfg.chain = 1;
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
    // a dropout: the stream starves, held silent; the next boundary is no handoff
    for (int i = 0; i < 4000 && e.tune != SC_TUNE_DROP; i++) tune_run(&e, out, 1, 0);
    CHECK("handoff: the stream starved: dropped, no stream the source", e.tune == SC_TUNE_DROP && sc_engine_source(&e) == SC_SRC_SYNTH);
    uint32_t held = e.handoff.held[SC_HO_NOT_BT] + e.handoff.held[SC_HO_FADE];
    // (a pair is judged after side B's volley: a tie, and the next pair's start is the next handoff)
    for (int i = 0; i < 300000 && e.clash.round < 4; i++) {
        if (e.clash.state == SC_CLASH_JUDGE) CC10X(SC_CC_CLASH_VERDICT, 2);
        tune_run(&e, out, 1, 0);
    }
    CHECK("handoff: the round's end in a dropout asks no NEXT (held back)", e.clash.round == 4 && e.handoff.req == 1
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
    sc_hold_in in = { ms, tick, 12000u, bt, 0 }; return sc_hold_step(h, s->req, s->cancel, &in);   // 120 BPM: a tick 20.8 ms
}
static void test_scrub_open(void)   // SEL's PULL-UP: an open REWIND, held till the player lets go (or the 20 s cap)
{
    sc_scrub s = { 0 }; sc_hold h = { 0 };
    sc_hold_in in = { 100, 1000, 12000u, 1, 0 };
    int ok = sc_scrub_ticks(SC_SCRUB_OPEN) == SC_SCRUB_OPEN_TICKS;
    sc_scrub_try(&s, SC_HO_OK, SC_SCRUB_REWIND, SC_SCRUB_OPEN);
    ok &= sc_hold_step(&h, s.req, s.cancel, &in) == SC_ACT_PRESS && h.cap_ms == SC_SCRUB_OPEN_CAP_MS;
    in.ms = 8100, in.tick = 1000 + 32u * SC_PPQN;   /* 8 s on, 32 beats: still held (past any beat count) */
    { uint8_t a = sc_hold_step(&h, s.req, s.cancel, &in); ok &= (a == SC_ACT_REFRESH || a == SC_ACT_NONE) && h.st == SC_HOLD_ON; }
    in.ms = 8200, in.let_go = 1;
    ok &= sc_hold_step(&h, s.req, s.cancel, &in) == SC_ACT_RELEASE && h.why == SC_REL_LETGO && sc_hold_duck(&h);   /* + its beat's duck */
    CHECK("scrub: an open REWIND (SEL's PULL-UP) holds past any beat count till let go, then its beat's duck", ok);
    sc_hold h2 = { 0 }; sc_hold_in i2 = { 0, 0, 12000u, 1, 0 };
    sc_scrub_try(&s, SC_HO_OK, SC_SCRUB_REWIND, SC_SCRUB_OPEN);
    ok = sc_hold_step(&h2, s.req, s.cancel, &i2) == SC_ACT_PRESS;
    for (i2.ms = 0; i2.ms <= SC_SCRUB_OPEN_CAP_MS && h2.st == SC_HOLD_ON; i2.ms += 500u) (void)sc_hold_step(&h2, s.req, s.cancel, &i2);
    CHECK("scrub: an open REWIND never let go: released at its 20 s cap", ok && h2.st == SC_HOLD_TAIL && h2.why == SC_REL_CAP);
}
static void test_satan(void)   // SATAN'S SCRUB: the gesture side (the app times the 5 s hold)
{
    sc_gest g; sc_gest_hit h;
    sc_gest_init(&g);
    int ok = sc_gest_satan(&g, 20000u, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_SATAN && h.combo && h.points > 0u;
    CHECK("satan: lands as a combo, named, its callout", ok && !strcmp(sc_gest_name(SC_GM_SATAN), "SATAN'S SCRUB")
          && sc_gest_callout(SC_GM_SATAN) == SC_CALL_BIG_TUNE && SC_GEST_SATAN_MS == 5000u);
    CHECK("satan: again inside the combos' cooldown: not scored", !sc_gest_satan(&g, 21000u, 0));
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
          hstep(&h, &s, 100, 1000, 1) == SC_ACT_PRESS && h.ticks == 96 && h.cap_ms == 4250 && sc_hold_duck(&h) && s.pulls == 1);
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
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); e.clash.cfg.chain = 1;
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
          && e.scrub.rewinds == 1 && e.scrub.pulls == 1);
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
static void test_scrub_duck(void)   // the A2DP stream ducked while scrubbed; the pull-ups counted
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
    sc_btin_duck(&b, SC_BTIN_HOLD);  for (int k = 0; k < 20; k++) { bt_fill(&b, 20000, 20000, 256); bt_mix0(&b, d, 256, &clips); }
    sc_btin_duck(&b, SC_BTIN_SCRUB); for (int k = 0; k < 20; k++) { bt_fill(&b, 20000, 20000, 256); bt_mix0(&b, d, 256, &clips); }
    CHECK("scrub duck: from held silent, up to -18 dB (ramped)", sc_ramp_gain(&b.duck) == SC_SCRUB_DUCK_Q15 && b.duck.target == SC_SCRUB_DUCK_Q15);

    // the engine reads scrub.duck each block: onset, release, USB in, a dropout's hold wins
    static sc_midi_router r; static sc_engine e; static sc_btin eb; static int16_t ering[2 * 4096]; int16_t out[SC_BLOCK];
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024); e.clash.cfg.chain = 1;
    sc_btin_init(&eb, ering, 4096); sc_engine_attach_btin(&e, &eb);
    bt_feed(&eb, 2048); tune_run(&e, out, 1000, 1);
    CHECK("scrub duck: engine: open with no window", eb.duck.target == SC_Q15_ONE);
    e.scrub.duck = 1; tune_run(&e, out, 1, 1);
    CHECK("scrub duck: engine: the window opens the duck on the next block", eb.duck.target == SC_SCRUB_DUCK_Q15);
    tune_run(&e, out, 50, 1);
    CHECK("scrub duck: engine: held at -18 dB through the window", sc_ramp_gain(&eb.duck) == SC_SCRUB_DUCK_Q15 && e.tune_falls == 0);
    sc_engine_usb_in(&e, 1); tune_run(&e, out, 1, 1);
    CHECK("scrub duck: engine: USB audio in: not ducked by a stale window", eb.duck.target == SC_Q15_ONE);
    sc_engine_usb_in(&e, 0); tune_run(&e, out, 1, 1);
    e.scrub.duck = 0; tune_run(&e, out, 1, 1);
    CHECK("scrub duck: engine: the window cleared: released at once (ramped)", eb.duck.target == SC_Q15_ONE);
    tune_run(&e, out, 200, 1);   // SC_BTIN_DUCK_IN
    CHECK("scrub duck: engine: back to nominal", sc_ramp_gain(&eb.duck) == SC_Q15_ONE);
    CC10X(SC_CC_CLASH_START, 127); while (e.clash.state != SC_CLASH_PLAYING) tune_run(&e, out, 1, 1);
    e.scrub.duck = 1; e.tune = SC_TUNE_DROP; tune_run(&e, out, 1, 0);
    CHECK("scrub duck: engine: a dropout's hold wins over the window", eb.duck.target == 0);
    CC10X(SC_CC_CLASH_ABORT, 127); e.scrub.duck = 0; tune_run(&e, out, 600, 1);   // out of the hold's fade


    // the pull-ups: one per REWIND accepted, none for BACK
    sc_event ev = { 0, SC_EV_CLASH, 0, 0, SC_CLASH_REWIND, 2, SC_TRACK_GLOBAL };
    const uint32_t p0 = e.scrub.pulls;
    sc_evq_push(&r.in, &ev); tune_run(&e, out, 1, 1);
    CHECK("scrub pulls: an accepted REWIND counts one", e.scrub.pulls == p0 + 1u);
    ev.d1 = SC_CLASH_BACK; sc_evq_push(&r.in, &ev); tune_run(&e, out, 1, 1);
    CHECK("scrub pulls: BACK counts none", e.scrub.backs == 1 && e.scrub.pulls == p0 + 1u);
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
    CHECK("echo loop: PROF-SCI's old (SPACE 32: 58) / 52 / 64 on two heads over unity; its new 52 / 48 / 40 under 85 %",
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
static uint8_t t_slots[SC_HOME_CLIP_BUF];   // the cast's slots (app.c: HOME's clip buffer), loaded as app.c stage_load
static uint16_t t_key[SC_ART_CHARS];
static uint32_t t_load(const uint8_t f[SC_ART_CHARS]) { return sc_art_stage_load(t_slots, t_key, f); }
static void t_load1(uint32_t frame)          // frame's character on it, the others on their idles' first
{
    uint8_t f[SC_ART_CHARS];
    uint32_t i;
    for (i = 0; i < SC_ART_CHARS; i++) f[i] = (uint8_t)sc_art_frame_of(i, SC_ART_IDLE[i], 0);
    f[sc_art_frame_chr(frame) % SC_ART_CHARS] = (uint8_t)frame;
    t_load(f);
}
static void art_steps(uint16_t *scr, uint16_t *ref, uint16_t *cv, const uint8_t clip[SC_ART_CHARS], uint32_t steps,
                      uint32_t *most, uint32_t *step_most, int *same, int *inside)
{
    const sc_art_rect all = { 0, 0, 240, 240 };
    uint8_t pos[SC_ART_CHARS] = { 0 }, f[SC_ART_CHARS];
    uint32_t i, step;
    for (i = 0; i < SC_ART_CHARS; i++) f[i] = (uint8_t)sc_art_frame_of(i, clip[i], 0);
    memset(scr, 0xA5, 240u * 240u * 2u);
    sc_art_bg(scr, all, SC_ART_PAL);
    t_load(f);
    sc_art_cast(scr, all, f);
    for (step = 0; step < steps; step++) {
        sc_art_rect d, r;
        uint32_t n, from;
        int32_t y;
        i = (step + SC_ART_PLAYER1) % SC_ART_CHARS;
        from = f[i];
        f[i] = (uint8_t)sc_art_frame_of(i, clip[i], ++pos[i]);
        t_load(f);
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
#define STAGE_HUD_Y_T ((int32_t)SC_ART_HUD_Y)
static void test_art(void)
{
    static uint16_t scr[240 * 240], ref[240 * 240], cv[240 * 144];
    const sc_art_rect all = { 0, 0, 240, 240 };
    int same = 1, inside = 1, meter = 1, blobs = 1, clips = 1, apart = 1, clipx = 1;
    uint32_t most = 0, step_most = 0, i, j, k, off = 0, baked = 0;
    uint8_t idle[SC_ART_CHARS], fight[SC_ART_CHARS];
    sc_art_rect u[SC_ART_CHARS];
    for (k = 0; k < SC_ART_FRAMES; k++) {      // HOME's packing: a stream a frame, end to end, each unpacking whole (4 bpp rows)
        const sc_art_frame *a = &SC_ART_FRAME[k];
        const sc_art_pack *p = &SC_ART_FPACK[k];
        const uint32_t chr = sc_art_frame_chr(k);
        blobs &= p->z == off && p->len == (a->w + 1u) / 2u * a->h && p->len <= SC_ART_SLOT_LEN[chr] && a->off == 0u;
        blobs &= sc_art_unpack_z(t_slots + SC_ART_SLOT[chr], SC_ART_SLOT_LEN[chr], p, SC_ART_Z) == 1;
        off += p->zlen;
        inside &= a->x + a->w <= 240u && a->y >= SC_ART_MTR1 && a->y + a->h <= SC_ART_HUD_Y;
    }
    for (k = 0; k < SC_ART_FRAMES; k++) {      // a frame clipped to its box's left and right halves = the frame whole
        sc_art_rect b = sc_art_box(k), h0 = b, h1 = b;
        int32_t y, w;
        h0.x1 = h1.x0 = (b.x0 + b.x1 + 1) / 2;
        memset(t_key, 0, sizeof t_key);
        t_load1(k);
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
    clips &= SC_ART_CLIP[SC_ART_PLAYER1_ATTACK1].baked && SC_ART_CLIP[SC_ART_PLAYER1_WALK].baked;
    for (i = 0; i < SC_ART_PLAYER1; i++)       // each NPC: its ATTACK1 and ATTACK2 the clips after its idle (app.c)
        clips &= SC_ART_CLIP[SC_ART_IDLE[i] + 1u].baked && SC_ART_CLIP[SC_ART_IDLE[i] + 1u].chr == i
                 && SC_ART_CLIP[SC_ART_IDLE[i] + 2u].baked && SC_ART_CLIP[SC_ART_IDLE[i] + 2u].chr == i;
    for (i = 0; i < SC_ART_CHARS; i++) {       // each character's idle box; no idle touches the player's
        const sc_art_clip *c = &SC_ART_CLIP[SC_ART_IDLE[i]];
        clips &= c->baked && c->chr == i;
        u[i] = sc_art_box(SC_ART_SEQ[c->seq]);
        for (k = 1; k < c->frame_count; k++) u[i] = sc_art_join(u[i], sc_art_box(SC_ART_SEQ[c->seq + k]));
        idle[i] = fight[i] = SC_ART_IDLE[i];
    }
    for (i = 0; i < SC_ART_CHARS; i++)         // 1:1, the cast layers (drawn back to front): each idle on the stage
        apart &= u[i].x0 >= 0 && u[i].x1 <= 240 && u[i].y0 >= SC_ART_MTR1 && u[i].y1 <= STAGE_HUD_Y_T;
    fight[SC_ART_PLAYER1] = SC_ART_PLAYER1_ATTACK1;
    fight[SC_ART_MC] = SC_ART_MC_IDLE;           // (no NPC attack art yet)
    memset(scr, 0xA5, sizeof scr);
    sc_art_bg(scr, all, SC_ART_PAL);
    for (k = 26u * 240u; k < 32u * 240u; k++) meter &= scr[k] == 0xA5A5u;
    art_steps(scr, ref, cv, idle, 4u * 2u * 5u, &most, &step_most, &same, &inside);
    art_steps(scr, ref, cv, fight, 4u * 2u * 9u, &most, &step_most, &same, &inside);
    for (j = 0, k = 0; k < 240u * 240u; k++) j += scr[k] == 0xA5A5u;
    meter &= j == 6u * 240u;
    printf("   art: %u B (streams %u B deflate-packed, %u frames, %u of %u clips baked), largest step %u px, band %u px\n",
           (unsigned)(sizeof SC_ART_Z + sizeof SC_ART_FPACK + sizeof SC_ART_FRAME + sizeof SC_ART_CLIP + sizeof SC_ART_SEQ),
           (unsigned)sizeof SC_ART_Z, (unsigned)SC_ART_FRAMES, (unsigned)baked, (unsigned)SC_ART_CLIPS,
           (unsigned)step_most, (unsigned)most);
    CHECK("art: the meter's rows are never drawn", meter);
    CHECK("art: frames, steps and bands clear of the meter and the HUD band; no band over SC_ART_REDRAW_PX", inside);
    CHECK("art: the cast packed as HOME's: a stream a frame, end to end, each unpacking whole into its slot", blobs && off == sizeof SC_ART_Z);
    CHECK("art: a frame clipped to either half of its box = the frame whole", clipx);
    CHECK("art: clips: frame counts, idles + P1 Attack1 + P1 Walk baked, the NPC attacks manifest-only (idle stands in)", clips);
    CHECK("art: every idle box on the stage (the cast layers at 1:1)", apart);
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
    sc.dim = 0, sc.flash = 0, sc.p1_dx = 0, sc.hit_dx = 0, sc.hit_who = 0, sc.nfx = 0;
    t_load(sc.frame);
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
        same &= sc_art_view_shift(v) == (k == SC_ART_SHOT_WIDE || (k == SC_ART_SHOT_CREW && !sc_art_crew_fits(0)) ? 0 : -1);   // a close-up ~1.5x: sampled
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
        if (!sc_art_crew_fits(k)) {               /* (the cast at 1:1: the wide shot) */
            off &= v.step == 65536 && v.x16 == 0;
            continue;
        }
        off &= p.x0 >= p.x1;
        for (i = 0; i < SC_ART_PLAYER1; i++) {
            sc_art_rect b = sc_art_idle_box(i), q = sc_art_on_screen(b, v);
            if (!(k >> i & 1u) && (k & 1u))      /* (Speaker down: the others whole) */
                { const int32_t dw = (q.x1 - q.x0) - (int32_t)(((int64_t)(b.x1 - b.x0) << 16) / v.step); off &= dw >= -1 && dw <= 1; }   // (at the close-up's zoom)
        }
    }
    off &= sc_art_shot(SC_ART_SHOT_CREW, 0).x16 == 0;   // the crew whole: the window agreed (or wide), the MC's edge cut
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
        k2.want_ko = 1u << SC_ART_MC;             // the MC (PROF-SCI) lost the first round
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
        int g = sc_art_crew_groove(0, 0, 0) && sc_art_crew_groove(1, 1, 0) && !sc_art_crew_groove(1, 0, 0)
                && !sc_art_crew_groove(1, 0, 1) && sc_art_crew_groove(1, 0, 2) && sc_art_crew_groove(1, 0, 9);
        CHECK("art cam: crew groove on side B; side A holds frame 0 until its pull-ups >= 2", g);
    }
    {                                             // Player1's walk-in: from off the screen to its place, each step in <= 7 bands
        sc_art_rect p0 = sc_art_idle_box(SC_ART_PLAYER1);
        uint32_t most = 0, bands = 0, dx = SC_HOME_WALK_DX0, walk = p0.x0 + (int32_t)SC_HOME_WALK_DX0 >= 240, t, steps = 0;
        sc_art_view w = sc_art_shot(SC_ART_SHOT_WIDE, 0);
        for (t = 1; dx; t++) {                    // HOME's slide (sc_home_walk_dx, a step each SC_HOME_WALK_MS): never back
            uint32_t nd = (uint32_t)sc_home_walk_dx(t / SC_HOME_WALK_MS, t % SC_HOME_WALK_MS), nb = 0;
            if (nd == dx) continue;
            walk &= nd < dx && dx - nd <= 2u;
            if (p0.x0 + (int32_t)nd >= 240) { dx = nd; continue; }   /* (still off the screen: nothing drawn) */
            sc_art_rect d = sc_art_on_screen(sc_art_join(sc_art_shift(p0, (int32_t)dx), sc_art_shift(p0, (int32_t)nd)), w);
            uint32_t px = (uint32_t)((d.x1 - d.x0) * (d.y1 - d.y0));
            while (d.y0 < d.y1) { sc_art_rect b = sc_art_band(d, d.y0); d.y0 = b.y1; nb++;
                walk &= (uint32_t)((b.x1 - b.x0) * (b.y1 - b.y0)) <= SC_ART_REDRAW_PX; }
            if (px > most) most = px;
            if (nb > bands) bands = nb;
            dx = nd, steps++;
        }
        walk &= t / SC_HOME_WALK_MS <= SC_HOME_TURNAROUND;   // (in place by the walk clip's end)
        sc.p1_dx = SC_HOME_WALK_DX0;                // off the screen: nothing of Player1 drawn
        memset(a, 0, sizeof a), memset(b, 0, sizeof b);
        sc_art_sprite_v(a, (sc_art_rect){0, 0, 240, 240}, sc.frame[SC_ART_PLAYER1], -(int32_t)sc.p1_dx, SC_ART_TOP, 0, SC_ART_PAL, 16);
        for (k = 0; k < 240u * 240u; k++) walk &= a[k] == 0;
        sc.p1_dx = 0;
        printf("   art walk-in: %u slides, largest %u px in %u bands\n", (unsigned)steps, (unsigned)most, (unsigned)bands);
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
                    && sc_art_sway_dx(SC_ART_SWAY_PHASES - 1u) == 0 && (!SC_ART_SWAY_ON || p0.x1 + SC_ART_SWAY_R <= 240);   // still on the screen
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
        sc_art_rect cb = sc_art_body_box(SC_ART_PLAYER1), win;   // its trick's: its full body (idle + ATTACK1)
        sc_art_cam c = {0};
        uint32_t clip, pos, bands = 0, ok = sc_art_view_shift(v) == -1 && v.step >= sc_art_zoom_step() && v.step < 65536;   // up to ~1.5x (sampled)
        win.x0 = (int32_t)(v.x16 >> 16), win.y0 = (int32_t)(v.y16 >> 16);
        win.x1 = win.x0 + (int32_t)((240 * (int64_t)v.step) >> 16), win.y1 = win.y0 + (int32_t)((SC_ART_STAGE_H * (int64_t)v.step) >> 16);
        ok &= win.x0 <= cb.x0 && win.x1 + 1 >= (cb.x1 < 240 ? cb.x1 : 240) && win.y0 >= SC_ART_TOP && win.y1 <= (int32_t)SC_ART_HUD_Y
              && win.y1 + 1 >= (cb.y1 < (int32_t)SC_ART_HUD_Y ? cb.y1 : (int32_t)SC_ART_HUD_Y);   // its full body (to the world's edge)
        ok &= sc_art_combo_tier(0, 1) == 0 && sc_art_combo_tier(1, 1) == 1 && sc_art_combo_tier(2, 1) == 2
              && sc_art_combo_tier(3, 1) == 3 && sc_art_combo_tier(9, 1) == 3;                      // no bank: 1 / 2 / 3
        ok &= sc_art_combo_tier(2, 3) == 0 && sc_art_combo_tier(3, 3) == 1 && sc_art_combo_tier(4, 3) == 2
              && sc_art_combo_tier(5, 3) == 3;                                                       // a bank: 3 / 4 / 5
        ok &= sc_art_cam_want(&c, 0, SC_ART_HOLD_P1) == SC_ART_SHOT_P1 && sc_art_cam_want(&c, 1, SC_ART_HOLD_P1) == SC_ART_SHOT_P1;
        ok &= sc_art_cam_want(&c, 2u + SC_ART_SELECTOR, 0) == SC_ART_SHOT_KO + SC_ART_SELECTOR;   // side B: on the NPC dubbing
        c.fade = 1;
        ok &= sc_art_cam_want(&c, 0, SC_ART_HOLD_P1) == SC_ART_SHOT_KO;                              // a knock-out first
        for (clip = SC_ART_PLAYER1_IDLE; clip <= SC_ART_PLAYER1_ATTACK1; clip++) {   // (its trick's clips: the combos are wide)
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
    {   // the stage camera's rules (art.h sc_art_cam_rule): wide by default, a trick's full-body zoom, a combo's override,
        // the zoom cooldown; the body shots; a move reversed mid-way (no jump); a knock-out held off by a trick
        sc_art_trick z = {0, 0, 0, 0};
        sc_art_cam c = {0};
        sc_art_view v0, v1;
        uint32_t i, ok = sc_art_cam_rule(&z, -1, 0, 1000) == SC_ART_HOLD_NONE && !z.on;          // nothing: wide
        ok &= sc_art_cam_want(&c, 0, SC_ART_HOLD_NONE) == SC_ART_SHOT_WIDE && sc_art_cam_want(&c, 0, SC_ART_HOLD_WIDE) == SC_ART_SHOT_WIDE;
        ok &= sc_art_cam_rule(&z, SC_ART_SELECTOR, 0, 1000) == SC_ART_HOLD_BODY + SC_ART_SELECTOR && z.on;   // a trick: on it
        ok &= sc_art_cam_want(&c, 0, SC_ART_HOLD_BODY + SC_ART_SELECTOR) == SC_ART_SHOT_KO + SC_ART_SELECTOR;
        ok &= sc_art_cam_rule(&z, SC_ART_SELECTOR, 0, 1500) == SC_ART_HOLD_BODY + SC_ART_SELECTOR;   // its next: kept in
        ok &= sc_art_cam_rule(&z, SC_ART_SELECTOR, 1, 1600) == SC_ART_HOLD_WIDE && !z.on;          // a combo: wide at once
        ok &= sc_art_cam_rule(&z, SC_ART_SELECTOR, 0, 1700) == SC_ART_HOLD_NONE && !z.on;          // cooling: played wide
        ok &= sc_art_trick_cool(&z, 1599u + SC_ART_ZOOM_COOL_MS) && !sc_art_trick_cool(&z, 1600u + SC_ART_ZOOM_COOL_MS);
        ok &= sc_art_cam_rule(&z, SC_ART_PLAYER1, 0, 1600u + SC_ART_ZOOM_COOL_MS) == SC_ART_HOLD_BODY + SC_ART_PLAYER1;   // then in
        ok &= sc_art_cam_rule(&z, SC_ART_SPEAKER, 0, 4000) == SC_ART_HOLD_NONE && !z.on;          // another's: out, cooling
        ok &= SC_ART_ZOOM_COOL_MS > SC_ART_CAM_MS;                                                  // (the zoom out done first)
        for (i = 0; i < SC_ART_CHARS; i++) {      // each body shot: zoomed (up to the close-ups'), its full body in it, in the world
            const sc_art_view v = sc_art_shot(SC_ART_SHOT_KO + i, 0);
            const sc_art_rect b = sc_art_body_box(i);
            const int32_t x0 = v.x16 >> 16, y0 = v.y16 >> 16, x1 = (v.x16 + 240 * v.step) >> 16, y1 = (v.y16 + SC_ART_STAGE_H * v.step) >> 16;
            ok &= v.step < 65536 && v.step >= sc_art_zoom_step() && x0 >= 0 && x1 <= 240 && y0 >= SC_ART_TOP && y1 <= (int32_t)SC_ART_HUD_Y;
            ok &= x0 <= (b.x0 > 0 ? b.x0 : 0) && x1 + 1 >= (b.x1 < 240 ? b.x1 : 240) && y0 <= b.y0 && y1 + 1 >= (b.y1 < (int32_t)SC_ART_HUD_Y ? b.y1 : (int32_t)SC_ART_HUD_Y);
            printf("   art body shot %u: %.2fx, window x %d..%d y %d..%d on x %d..%d y %d..%d\n", (unsigned)i, 65536.0 / v.step,
                   (int)x0, (int)x1, (int)y0, (int)y1, (int)b.x0, (int)b.x1, (int)b.y0, (int)b.y1);
        }
        memset(&c, 0, sizeof c);                  // a zoom in cut short by a combo: reversed from the view it is at
        ok &= sc_art_cam_tick(&c, 0, 0, SC_ART_HOLD_BODY + SC_ART_SPEAKER, 1000) == SC_ART_CAM_FRAME && c.to == SC_ART_SHOT_KO + SC_ART_SPEAKER;
        sc_art_cam_tick(&c, 0, 0, SC_ART_HOLD_BODY + SC_ART_SPEAKER, 1200);
        v0 = sc_art_cam_view(&c);
        ok &= sc_art_cam_tick(&c, 0, 0, SC_ART_HOLD_WIDE, 1200) == SC_ART_CAM_FRAME && c.to == SC_ART_SHOT_WIDE && c.from == SC_ART_SHOT_KO + SC_ART_SPEAKER;
        v1 = sc_art_cam_view(&c);
        ok &= abs(v1.step - v0.step) < 1024 && abs(v1.x16 - v0.x16) < (2 << 16) && abs(v1.y16 - v0.y16) < (2 << 16);
        for (i = 1220; c.from != c.to && i < 3000; i += 20) sc_art_cam_tick(&c, 0, 0, SC_ART_HOLD_WIDE, i);
        ok &= c.to == SC_ART_SHOT_WIDE && i <= 1200u + 220u;  // (back in the 200 ms it had gone in, not a whole move)
        memset(&c, 0, sizeof c);                  // a knock-out waits for a trick's zoom, not for the winner's close-up
        ok &= sc_art_cam_tick(&c, 0, 1, SC_ART_HOLD_BODY + SC_ART_PLAYER1, 1000) == SC_ART_CAM_FRAME && c.fade == 0u;
        memset(&c, 0, sizeof c);
        sc_art_cam_tick(&c, 0, 1, SC_ART_HOLD_FACE + SC_ART_PLAYER1, 1000);
        ok &= c.fade == 1u;
        CHECK("art cam rules: wide default, a trick's body zoom (kept for its next), a combo wide at once, the cooldown, a reversal with no jump", ok);
    }
    {   // the backpack layer (clash_art.h SC_ART_LAYER): in each frame's own box; on Player1 and TUBBY-BOT, off for ARK-201, PROF-SCI
        uint32_t f, n = 0, ok = SC_ART_LAYER[SC_ART_PLAYER1].w > 0 && SC_ART_LAYER[SC_ART_SPEAKER].w > 0
                               && SC_ART_LAYER[SC_ART_SELECTOR].w == 0 && SC_ART_LAYER[SC_ART_MC].w == 0;
        for (f = 0; f < SC_ART_FRAMES; f++) {
            const sc_art_lay l = sc_art_lay_of(f);
            const sc_art_frame a = sc_art_frame_at(f);
            if (!l.px) continue;
            n++;
            ok &= l.x + l.w <= a.w && l.y + l.h <= a.h && (sc_art_frame_chr(f) == SC_ART_PLAYER1 || sc_art_frame_chr(f) == SC_ART_SPEAKER);
        }
        printf("   art layer: %u frames over a layer, %u B of layer pixels\n", (unsigned)n, (unsigned)sizeof SC_ART_LPX);
        CHECK("art layer: only the opted-in characters, each frame's layer inside its box", ok && n > 0u);
    }
    {   // Player1's trick's sound waves: at 1x (as drawn) clear of the HUD and the header; at 1.7x a flag, not a failure
        const sc_art_rect o = sc_art_idle_box(SC_ART_PLAYER1);
        uint32_t k, ok = 1, clip17 = 0;
        for (k = 0; k < 2u; k++) {
            int32_t x, y;
            sc_art_p1_pulse_at(o, k, &x, &y);
            const sc_art_rect r1 = sc_art_pulse_box_d(o.x0 + 12, y, -1, 256u), r17 = sc_art_pulse_box_d(o.x0 + 12, y, -1, 435u);   // (aimed left, at the NPC)
            ok &= r1.y0 >= SC_ART_TOP && r1.y1 <= (int32_t)SC_ART_HUD_Y;
            clip17 |= (uint32_t)(r17.y0 < SC_ART_TOP) | (uint32_t)(r17.y1 > (int32_t)SC_ART_HUD_Y) << 1 | (uint32_t)(r17.x0 < 0) << 2;
            printf("   art P1 pulse tap %u: 1x rows %d..%d cols %d..%d; 1.7x rows %d..%d cols %d..%d\n", (unsigned)k,
                   (int)r1.y0, (int)r1.y1, (int)r1.x0, (int)r1.x1, (int)r17.y0, (int)r17.y1, (int)r17.x0, (int)r17.x1);
        }
        if (clip17) printf("   FLAG art P1 pulse at 1.7x: %s%s%s\n", clip17 & 1u ? "over the header " : "",
                           clip17 & 2u ? "into the HUD " : "", clip17 & 4u ? "off the left edge" : "");
        CHECK("art P1 pulse: its rings at 1x clear of the header and the HUD", ok);
    }
    {   // the pulses aimed (sc_art_pulse_box_d: mirrored to the left), kept inside the shot's rows (sc_art_pulse_fit), the
        // flash accent (fx_draw.h: every other frame white-hot); Player1's in its trick's zoom: all seen; at 1.7x: trimmed
        const sc_art_rect o = sc_art_idle_box(SC_ART_PLAYER1);
        const sc_art_view vp = sc_art_shot(SC_ART_SHOT_P1, 0);
        sc_art_view v17 = vp;
        int32_t x, y, y0, trim = 0, ok = 1;
        uint32_t k, lit0 = 0, hot1 = 0, n1 = 0;
        sc_fx_ctx c0 = {0}, c1 = {0};
        c0.kind = c1.kind = SC_FX_PULSE, c1.f = 1;
        const sc_art_rect r = sc_art_pulse_box_d(100, 100, 1, 256u), l = sc_art_pulse_box_d(100, 100, -1, 256u);
        ok &= r.x0 + l.x1 == 200 && r.x1 + l.x0 == 200 && r.y0 == l.y0 && r.y1 == l.y1;   // left: the right one mirrored
        for (k = 0; k < 2u; k++) {
            sc_art_p1_pulse_at(o, k, &x, &y);
            x = o.x0 + 12;                        // (aimed left at the NPC: from its front)
            y0 = y;
            ok &= sc_art_pulse_fit(x, &y, -1, vp) == 0;
            {
                const sc_art_rect b = sc_art_pulse_box_d(x, y, -1, 256u);
                ok &= b.y0 >= (vp.y16 >> 16) && b.y1 <= ((vp.y16 + SC_ART_STAGE_H * vp.step) >> 16);
            }
            printf("   art P1 pulse tap %u in its zoom: row %d -> %d (moved %d)\n", (unsigned)k, (int)y0, (int)y, (int)(y - y0));
        }
        v17.step = 65536 * 10 / 17;               // a 1.7x shot: its window shorter than the rings' path
        v17.y16 = (((int32_t)SC_ART_HUD_Y << 16) - SC_ART_STAGE_H * v17.step);
        sc_art_p1_pulse_at(o, 1, &x, &y);
        trim = sc_art_pulse_fit(o.x0 + 12, &y, -1, v17);
        printf("   art P1 pulse at a 1.7x shot: %d rows trimmed (rings %d tall, window %d)\n", (int)trim,
               (int)(sc_art_pulse_box_d(0, 100, -1, 256u).y1 - sc_art_pulse_box_d(0, 100, -1, 256u).y0), (int)((SC_ART_STAGE_H * v17.step) >> 16));
        for (y = 0; y < 100; y++)
            for (x = 0; x < 54; x++) {
                const uint32_t a0 = sc_fx_px(&c0, x, y), a1 = sc_fx_px(&c1, x, y);
                lit0 += a0 != 0u;
                if (a1) n1++, hot1 += a1 == FXC_W || a1 == FXC_Y;
            }
        ok &= lit0 > 0u && n1 > 0u && hot1 == n1;   // the flash frame: all white / yellow
        CHECK("art pulse: aimed (mirrored), inside its shot's rows (trimmed only past ~1.5x), every other frame white-hot", ok && trim > 0);
    }
    {   // ZAP (an NPC's ATTACK1 sparks, fx_draw.h sc_fx_zap): convert_fx.py zap_px's pixels (its W / B counts a frame)
        static const int W[4] = {108, 102, 121, 111}, B[4] = {127, 141, 139, 141};
        int ok = 1;
        for (uint32_t f = 0; f < 4u; f++) {
            int w = 0, b = 0;
            for (int32_t y = 0; y < 44; y++)
                for (int32_t x = 0; x < 44; x++) { const uint32_t c = sc_fx_zap(f, x, y); w += c == FXC_W; b += c == FXC_B; }
            ok &= w == W[f] && b == B[f];
        }
        CHECK("art zap: the C sparks convert_fx.py's, pixel for pixel (W / B counts)", ok);
    }
    {   // the cones' lens (art.h sc_art_cone_*): off, the backdrop as it is; on, a cone's middle changed, its rim and
        // the world outside it not
        static uint8_t img[SC_ART_W / 2u * 240u];
        static const sc_art_cone cn[1] = {{60, 100, 10}};
        const uint8_t *was = sc_art_bg_img;
        uint32_t i, mid = 0, rim = 0, out = 0;
        for (i = 0; i < sizeof img; i++) img[i] = (uint8_t)(i * 37u + (i >> 7) * 11u);   /* (a busy texture) */
        sc_art_bg_img = img, sc_art_cones = cn, sc_art_ncones = 1;
        sc_art_cone_a = 0;
        int ok = sc_art_cone_row(100) == 0;
        for (int32_t y = 85; y < 116; y++)
            for (int32_t x = 45; x < 76; x++) {
                const uint32_t p0 = sc_art_px(img + (uint32_t)y * (SC_ART_W / 2u), (uint32_t)x);
                sc_art_cone_a = 56;
                const uint32_t p1 = sc_art_cone_px(x, y);
                sc_art_cone_a = 0;
                const int32_t d2 = (x - 60) * (x - 60) + (y - 100) * (y - 100);
                if (d2 >= 100) out += p1 != p0;
                else if (d2 >= 81) rim += p1 != p0;
                else if (d2 <= 36) mid += p1 != p0;
            }
        sc_art_cone_a = 56;
        ok &= sc_art_cone_row(100) && !sc_art_cone_row(120);
        sc_art_cone_a = 0, sc_art_bg_img = was, sc_art_ncones = 0;
        printf("   art cones: lens on: %u middle px changed, %u at the rim, %u outside\n", (unsigned)mid, (unsigned)rim, (unsigned)out);
        CHECK("art cones: the lens moves a cone's middle, never past its rim (off: the backdrop as it is)", ok && mid > 40u && out == 0u && rim < 20u);
    }
    {   // a trick's zoom on the 2/3-scale stage (one NPC on it: Q8 171 about its feet): ~1.5x (the close-ups' cap)
        uint32_t i, ok = 1;
        for (i = 0; i < SC_ART_PLAYER1; i++) {
            sc_art_cs[i] = 171;
            const sc_art_view v = sc_art_shot(SC_ART_SHOT_KO + i, 0);
            printf("   art body shot %u at 2/3: %.2fx\n", (unsigned)i, 65536.0 / v.step);
            ok &= 65536 * 100 / v.step >= 145;
            sc_art_cs[i] = 0;
        }
        CHECK("art body shots at the stage's 2/3: ~1.5x", ok);
    }
    CHECK("art cam: the KO dither keeps about half at 8, its grain finer than a 2x pixel", n8 * 10u > n16 * 4u && n8 * 10u < n16 * 6u && grain > 50);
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

static void test_home_art(void)   // the Home scene's and the opening scene's packed art (home_art.h): every stream unpacks whole,
{                                 // as the converter packed it (its CRC-32); every frame's box inside its clip's buffer
    static sc_home_mem m;
    uint32_t k, ok = 1, zsum = 0, raw = 0, packs = 0;
    for (k = 0; k <= SC_HOME_CLIPS + SC_BOOT_PACKS + 1u; k++) {   // HOME's backdrop, its clips, BOOT's clips, BOOT's backdrop
        const uint32_t last = SC_HOME_CLIPS + SC_BOOT_PACKS;
        const sc_art_pack *p = k <= last ? &SC_HOME_PACK[k] : &SC_BOOT_PACK;
        uint8_t *dst = k == 0u || k > last ? m.img : m.clip;
        const uint32_t cap = k == 0u || k > last ? sizeof m.img : sizeof m.clip;
        const int whole = sc_art_unpack(dst, cap, p);
        ok &= whole && sc_crc32(dst, p->len) == p->crc && p->z + p->zlen <= sizeof SC_HOME_Z;
        zsum += p->zlen; raw += p->len; packs++;
    }
    ok &= zsum == sizeof SC_HOME_Z && SC_BOOT_PACK.len == SC_HOME_IMG_BYTES && SC_HOME_PACK[0].len == SC_HOME_IMG_BYTES;
    for (k = 0; k < SC_HOME_SEQ_LEN; k++) {   // the step's frame in its clip (art.h sc_home_clip), within the bytes unpacked
        const sc_art_frame *a = &SC_HOME_FRAME[SC_HOME_SEQ[k]];
        ok &= a->off + (a->w + 1u) / 2u * a->h <= SC_HOME_PACK[1u + sc_home_clip(k)].len;
    }
    for (k = 0; k < SC_BOOT_FRAMES; k++) {   // BOOT's frames: within their clip's bytes (IDLE: HOME's STANDING)
        const sc_boot_frame *b = &SC_BOOT_FRAME[k];
        ok &= b->clip < SC_HOME_CLIPS + SC_BOOT_PACKS && b->off + (b->w + 1u) / 2u * b->h <= SC_HOME_PACK[1u + b->clip].len;
    }
    ok &= SC_BOOT_FRAME[SC_BOOT_IDLE].clip == SC_HOME_CLIPS + 2u && SC_BOOT_WALK_NE == 0u && SC_BOOT_PLAY + 9u == SC_BOOT_FRAMES;
    {   // a damaged stream: refused, drawn black (never a partial image), counted
        sc_art_pack bad = SC_HOME_PACK[1];
        bad.zlen /= 2u;
        m.clip[0] = 0x55;
        ok &= !sc_art_unpack(m.clip, sizeof m.clip, &bad) && m.clip[0] == 0u && m.clip[sizeof m.clip - 1u] == 0u;
    }
    {   // drawn: the backdrop opaque, Player1 over it (index 0 its transparency)
        static uint16_t px[240 * 240];
        sc_home_mem *h = &m;
        h->img_ok = 0; h->clip_at = 0; h->bad = 0;
        sc_home_draw(h, px, (sc_art_rect){0, SC_ART_TOP, 240, 240}, SC_HOME_SITTING, SC_ART_PAL);
        const sc_art_frame *a = &SC_HOME_FRAME[SC_HOME_SEQ[SC_HOME_SITTING]];
        uint32_t lit = 0, diff = 0, x, y;
        for (y = a->y; y < (uint32_t)a->y + a->h; y++)
            for (x = a->x; x < (uint32_t)a->x + a->w && x < 240u; x++) {
                const uint32_t c = sc_art_px(h->clip + a->off + (y - a->y) * ((a->w + 1u) / 2u), x - a->x);
                lit += c != 0u;
                diff += c && px[(y - SC_ART_TOP) * 240u + x] != SC_ART_PAL[c];
            }
        ok &= h->bad == 0u && h->img_ok == 1u && h->clip_at == 1u + sc_home_clip(SC_HOME_SITTING) && lit > 1000u && diff == 0u;
        // BOOT: its backdrop and a PLAY frame at the centre; then HOME's backdrop back
        sc_boot_draw(h, px, (sc_art_rect){0, 0, 240, 240}, SC_BOOT_PLAY, 120, 150, SC_ART_PAL);
        const sc_art_rect bb = sc_boot_box(SC_BOOT_PLAY, 120, 150);
        const sc_boot_frame *pf = &SC_BOOT_FRAME[SC_BOOT_PLAY];
        uint32_t blit = 0, bdiff = 0, bx, by;
        for (by = 0; by < pf->h; by++)       // its pixels drawn over the backdrop, as unpacked
            for (bx = 0; bx < pf->w; bx++) {
                const uint32_t c = sc_art_px(h->clip + pf->off + by * ((pf->w + 1u) / 2u), bx);
                blit += c != 0u;
                bdiff += c && px[(uint32_t)(bb.y0 + (int32_t)by) * 240u + (uint32_t)(bb.x0 + (int32_t)bx)] != SC_ART_PAL[c];
            }
        ok &= h->img_ok == 2u && h->clip_at == 1u + pf->clip && h->bad == 0u
              && bb.x0 >= 0 && bb.x1 <= 240 && bb.y0 >= 0 && bb.y1 <= 240 && blit > 1000u && bdiff == 0u;
        {   // mirrored: the same frame, each row read from its right end, its box mirrored about the anchor's column
            static uint16_t fx[240 * 240];
            sc_boot_draw_f(h, fx, (sc_art_rect){0, 0, 240, 240}, SC_BOOT_PLAY, 120, 150, SC_ART_PAL, 1);
            const sc_art_rect fb = sc_boot_box_f(SC_BOOT_PLAY, 120, 150, 1);
            uint32_t fdiff = 0, flit = 0;
            for (by = 0; by < pf->h; by++)
                for (bx = 0; bx < pf->w; bx++) {
                    const uint32_t c = sc_art_px(h->clip + pf->off + by * ((pf->w + 1u) / 2u), bx);
                    flit += c != 0u;
                    fdiff += c && fx[(uint32_t)(fb.y0 + (int32_t)by) * 240u + (uint32_t)(fb.x1 - 1 - (int32_t)bx)] != SC_ART_PAL[c];
                }
            ok &= flit == blit && fdiff == 0u && fb.x0 == 120 - bb.x1 + 120 && fb.x1 - fb.x0 == bb.x1 - bb.x0 && fb.y0 == bb.y0;
            sc_art_px4_vf(fx, (sc_art_rect){0, 0, 240, 1}, 0, 0, 3, 1, (const uint8_t[]){0x12, 0x30}, SC_ART_PAL, 1, 1);
            ok &= fx[0] == SC_ART_PAL[3] && fx[1] == SC_ART_PAL[2] && fx[2] == SC_ART_PAL[1];   // (an odd width: its pad nibble never read)
        }
        {   // CLASH's cast mirrored: every frame drawn in its box with flip, against the same frame without, read backwards
            static uint16_t ra[240 * 240], rb[240 * 240];
            uint32_t f, rdiff = 0, rlit = 0;
            for (f = 0; f < SC_ART_FRAMES; f++) {
                const sc_art_frame *a = &SC_ART_FRAME[f];
                const uint8_t *px = t_slots + SC_ART_SLOT[sc_art_frame_chr(f)];
                t_load1(f);
                memset(ra, 0, sizeof ra), memset(rb, 0, sizeof rb);
                const sc_art_rect ab = { a->x, a->y, a->x + a->w, a->y + a->h };
                sc_art_px4_world(ra, (sc_art_rect){0, 0, 240, 240}, ab, a->w, a->h, px, 0, SC_ART_TOP, 0, SC_ART_PAL, 16u, 0, 256u);
                sc_art_px4_world(rb, (sc_art_rect){0, 0, 240, 240}, ab, a->w, a->h, px, 0, SC_ART_TOP, 0, SC_ART_PAL, 16u, 1, 256u);
                for (by = 0; by < a->h; by++)
                    for (bx = 0; bx < a->w; bx++) {
                        const uint32_t y = SC_ART_TOP + a->y + by;
                        if (y >= 240u) continue;
                        rlit += ra[y * 240u + a->x + bx] != 0u;
                        rdiff += ra[y * 240u + a->x + bx] != rb[y * 240u + a->x + a->w - 1u - bx];
                    }
            }
            ok &= rlit > 1000u && rdiff == 0u;
            ok &= sc_art_mirror_x(10, 20, 240, 1) == 210 && sc_art_mirror_x(10, 20, 240, 0) == 10 && sc_art_mirror_x(130, 4, 2 * 120, 1) == 106;
            ok &= sc_art_frame_chr(SC_ART_SEQ[SC_ART_CLIP[SC_ART_PLAYER1_IDLE].seq]) == SC_ART_PLAYER1 && sc_art_frame_chr(0) == SC_ART_SPEAKER;
        }
        {   // the melodica's bob: a note dips it at once, the rise spread over the gap, rest on 0; mid-dip notes ride it
            sc_bob b; uint32_t t, ch = 0, last_ch = 0;
            memset(&b, 0, sizeof b);
            ok &= sc_bob_tick(&b, 100) == 0 && b.f == 0u;             // no note: no motion, whatever the clock
            ok &= sc_bob_note(&b, 1000) == 1 && b.f == 1u;
            ok &= sc_bob_note(&b, 1010) == 0 && b.f == 1u;            // (mid-dip)
            for (t = 1010; t < 3000; t++) if (sc_bob_tick(&b, t)) ch++, last_ch = t;
            ok &= b.f == 0u && b.run == 0u && ch == 8u && last_ch < 1000u + 2u * SC_BOB_DIP_MS + 7u * SC_BOB_MAX_MS + 2u;
            sc_bob_note(&b, 3000);                                    // a 600 ms gap: the rise ~66 ms a frame
            for (t = 3000; t < 3500 && b.f != 3u; t++) sc_bob_tick(&b, t);
            ok &= b.f == 3u && t >= 3000u + 2u * SC_BOB_DIP_MS && sc_bob_note(&b, t) == 1 && b.f == 1u;   // a note on the rise: dips again
        }
        sc_home_draw(h, px, (sc_art_rect){0, SC_ART_TOP, 240, 240}, 0, SC_ART_PAL);
        ok &= h->img_ok == 1u && h->bad == 0u;
    }
    for (k = 0; k < SC_HOME_FRAMES; k++)   // on the screen under the header; only the walk-in's right edge off it
        ok &= SC_HOME_FRAME[k].y >= SC_ART_TOP && SC_HOME_FRAME[k].y + SC_HOME_FRAME[k].h <= 240u && SC_HOME_FRAME[k].x < SC_ART_W;
    for (k = SC_HOME_TURNAROUND; k < SC_HOME_SEQ_LEN; k++) ok &= sc_home_box(k).x1 <= (int32_t)SC_ART_W && SC_HOME_FRAME[SC_HOME_SEQ[k]].x + SC_HOME_FRAME[SC_HOME_SEQ[k]].w <= SC_ART_W;
    ok &= sc_home_box_d(0, SC_HOME_WALK_DX0).x1 == (int32_t)SC_ART_W && SC_HOME_FRAME[SC_HOME_SEQ[0]].x + SC_HOME_FRAME[SC_HOME_SEQ[0]].w + SC_HOME_WALK_DX0 > SC_ART_W
          && SC_HOME_FRAME[SC_HOME_SEQ[0]].x + SC_HOME_WALK_DX0 < SC_ART_W;   // the walk-in slid: its first only partly in
    {   // the slide: from SC_HOME_WALK_DX0 to 0 as the turn starts, never back, a few px at most a pass of 10 ms
        int32_t last = sc_home_walk_dx(0, 0), most = 0, d;
        uint32_t st, ms;
        ok &= last == SC_HOME_WALK_DX0 && sc_home_walk_dx(SC_HOME_TURNAROUND - 1u, SC_HOME_WALK_MS) == 0 && sc_home_walk_dx(SC_HOME_TURNAROUND, 0) == 0;
        for (st = 0; st < SC_HOME_TURNAROUND; st++)
            for (ms = 0; ms <= SC_HOME_WALK_MS; ms += 10u) {
                d = last - sc_home_walk_dx(st, ms); ok &= d >= 0; if (d > most) most = d; last = sc_home_walk_dx(st, ms);
            }
        ok &= most <= 2;
    }
    printf("   home art: %u streams, %u B unpacked from %u B packed; the art in all %u B of SC_ART_BYTES %u B\n", packs, raw, zsum,
           (unsigned)(sizeof SC_ART_Z + sizeof SC_ART_FPACK + sizeof SC_ART_SLOT + sizeof SC_ART_SLOT_LEN + sizeof SC_ART_FRAME + sizeof SC_ART_CLIP + sizeof SC_ART_SEQ + sizeof SC_ART_IDLE
                      + sizeof SC_ART_PAL + sizeof SC_ART_PAL_DIM + sizeof SC_HOME_Z + sizeof SC_HOME_PACK + sizeof SC_BOOT_PACK
                      + sizeof SC_HOME_FRAME + sizeof SC_HOME_SEQ + sizeof SC_BOOT_FRAME + sizeof SC_GEST_ICON), (unsigned)SC_ART_BYTES);
    CHECK("home art: every stream unpacks whole, as packed (CRC-32), a damaged one refused black; frames in their clips; drawn; boxes on the screen",
          ok && packs == SC_HOME_CLIPS + SC_BOOT_PACKS + 2u && SC_HOME_FRAMES <= SC_HOME_SEQ_LEN);
}

static void test_home_clips(void)   // Player1's clips at home (art.h sc_home_next)
{
    uint32_t p = 0, i, ok = 1;
    uint8_t h = 1;
    for (i = 0; i < SC_HOME_STANDING; i++) { ok &= sc_home_next(i, 0, 0, &h) == i + 1u && !h && sc_home_next(i, 1, 1, &h) == i + 1u; }
    CHECK("home clips: WALKING_NW, then TURNAROUND, into STANDING, music or not, touched or not", ok && sc_home_clip(0) == 0u
          && sc_home_clip(SC_HOME_TURNAROUND) == 1u && sc_home_clip(SC_HOME_STANDING) == 2u && sc_home_clip(SC_HOME_SITDOWN) == 3u
          && sc_home_clip(SC_HOME_SITTING) == 4u && sc_home_clip(SC_HOME_SIT_PUSHBUTTON) == 5u && sc_home_clip(SC_HOME_RAISE - 1u) == 5u);
    for (h = 0, p = SC_HOME_STANDING, i = 0; p + 1u < SC_HOME_SITDOWN; i++) { uint32_t q = sc_home_next(p, 0, i & 1u, &h); ok &= q == p + 1u && !h; p = q; }
    ok &= sc_home_next(p, 0, 0, &h) == SC_HOME_STANDING && h;
    for (p = SC_HOME_STANDING, i = 0; i < 20u; i++) {   /* ...and on round: the idle looping in silence (a touch changes nothing) */
        const uint32_t q = sc_home_next(p, 0, i & 1u, &h);
        ok &= q == (p + 1u < SC_HOME_SITDOWN ? p + 1u : SC_HOME_STANDING) && h; p = q;
    }
    ok &= sc_home_due_idle(SC_HOME_STANDING + 1u, 12000, 0) == SC_HOME_IDLE_MS && sc_home_due_idle(SC_HOME_STANDING + 1u, 12000, 1) == 250u
          && sc_home_due_idle(SC_HOME_SITDOWN, 12000, 0) == SC_HOME_SIT_MS;   /* (the stand-up: its own pace) */
    CHECK("home clips: STANDING loops in silence at its own pace (SC_HOME_IDLE_MS; a touch changes nothing)", ok);
    h = 0;
    ok = sc_home_next(SC_HOME_STANDING, 1, 0, &h) == SC_HOME_STANDING + 1u && sc_home_next(SC_HOME_SITDOWN - 1u, 1, 0, &h) == SC_HOME_STANDING && h
         && sc_home_next(SC_HOME_STANDING, 1, 0, &h) == SC_HOME_SITDOWN && !h;
    for (p = SC_HOME_SITDOWN; p < SC_HOME_SITTING; p++) ok &= sc_home_next(p, 1, 1, &h) == p + 1u;
    CHECK("home clips: music: STANDING's loop finished (or held), then SITDOWN into SITTING (a touch waits for SITTING)", ok);
    ok = 1;
    for (p = SC_HOME_SITTING, i = 0; i < 3u * (SC_HOME_SIT_PUSHBUTTON - SC_HOME_SITTING); i++) { p = sc_home_next(p, 1, 0, &h); ok &= sc_home_clip(p) == 4u; }
    CHECK("home clips: SITTING loops while the music plays", ok && sc_home_next(SC_HOME_SIT_PUSHBUTTON - 1u, 1, 0, &h) == SC_HOME_SITTING);
    ok = sc_home_next(SC_HOME_SITTING + 2u, 1, 1, &h) == SC_HOME_SIT_PUSHBUTTON;
    for (p = SC_HOME_SIT_PUSHBUTTON; p + 1u < SC_HOME_RAISE; p++) ok &= sc_home_next(p, 1, 0, &h) == p + 1u && sc_home_next(p, 0, 0, &h) == p + 1u;
    ok &= sc_home_next(SC_HOME_RAISE - 1u, 1, 0, &h) == SC_HOME_SITTING && sc_home_next(SC_HOME_RAISE - 1u, 1, 1, &h) == SC_HOME_SIT_PUSHBUTTON
          && sc_home_next(SC_HOME_RAISE - 1u, 0, 1, &h) == SC_HOME_SITTING;
    CHECK("home clips: a touch: SIT_PUSHBUTTON once through, then SITTING (again while still touched)", ok);
    ok = sc_home_next(SC_HOME_SITTING + 1u, 0, 0, &h) == SC_HOME_SITTING + 2u && sc_home_next(SC_HOME_SIT_PUSHBUTTON - 1u, 0, 0, &h) == SC_HOME_SITTING - 1u;
    for (p = SC_HOME_SITTING - 1u, i = 0; p > SC_HOME_SITDOWN && i < 40u; i++) { uint32_t q = sc_home_next(p, 0, 0, &h); ok &= q == p - 1u; p = q; }
    ok &= sc_home_next(SC_HOME_SITDOWN, 0, 0, &h) == SC_HOME_STANDING && h && sc_home_next(SC_HOME_STANDING, 0, 0, &h) == SC_HOME_STANDING + 1u;
    CHECK("home clips: silence: SITTING's loop finished, SITDOWN backwards, into STANDING's loop again", ok
          && sc_home_next(SC_HOME_SITDOWN + 1u, 0, 1, &h) == SC_HOME_SITDOWN && sc_home_next(SC_HOME_SITDOWN + 1u, 1, 0, &h) == SC_HOME_SITDOWN + 2u);
    ok = sc_home_step_ms(12000) == 250u && sc_home_step_ms(15000) == 200u && sc_home_step_ms(7500) == 320u && sc_home_step_ms(30000) == 100u
         && sc_home_step_ms(60000) == 80u && sc_home_step_ms(0) == SC_HOME_FRAME_MS
         && sc_home_due_ms(0, 12000) == SC_HOME_WALK_MS && sc_home_due_ms(SC_HOME_STANDING - 1u, 7500) == SC_HOME_WALK_MS
         && sc_home_due_ms(SC_HOME_STANDING, 12000) == 250u
         && sc_home_due_ms(SC_HOME_SITDOWN, 7500) == SC_HOME_SIT_MS && sc_home_due_ms(SC_HOME_SITTING - 1u, 12000) == SC_HOME_SIT_MS
         && sc_home_due_ms(SC_HOME_SITTING, 7500) == 320u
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
    {   // the keys: standing, the melodica raised and played; let go, lowered to STANDING held; sitting: up first
        uint8_t k = 0; uint32_t q;
        int ok2 = sc_home_next_k(SC_HOME_STANDING, 0, 0, 1, &k) == SC_HOME_RAISE && !k
                  && sc_home_next_k(SC_HOME_STANDING, 1, 0, 1, &k) == SC_HOME_RAISE;
        k = 1; ok2 &= sc_home_next_k(SC_HOME_STANDING, 0, 0, 1, &k) == SC_HOME_RAISE && !k;
        for (q = SC_HOME_RAISE; q + 1u < SC_HOME_SEQ_LEN; q++) ok2 &= sc_home_next_k(q, 0, 0, 1, &k) == q + 1u;
        ok2 &= sc_home_next_k(SC_HOME_SEQ_LEN - 1u, 1, 0, 1, &k) == SC_HOME_PLAYING && sc_home_next_k(SC_HOME_PLAYING + 4u, 0, 0, 0, &k) == SC_HOME_PLAYING - 1u;
        for (q = SC_HOME_PLAYING - 1u; q > SC_HOME_RAISE; q--) ok2 &= sc_home_next_k(q, 0, 0, 0, &k) == q - 1u;
        ok2 &= sc_home_next_k(SC_HOME_RAISE, 1, 0, 0, &k) == SC_HOME_STANDING && k && sc_home_next_k(SC_HOME_STANDING, 1, 0, 0, &k) == SC_HOME_SITDOWN
               && sc_home_next_k(SC_HOME_RAISE, 0, 0, 0, &k) == SC_HOME_STANDING && sc_home_next_k(SC_HOME_STANDING, 0, 0, 0, &k) == SC_HOME_STANDING + 1u;
        // sitting: SITTING's loop finished, then up (SITDOWN reversed) even with the music, then RAISE
        ok2 &= sc_home_next_k(SC_HOME_SITTING + 1u, 1, 0, 1, &k) == SC_HOME_SITTING + 2u && sc_home_next_k(SC_HOME_SIT_PUSHBUTTON - 1u, 1, 0, 1, &k) == SC_HOME_SITTING - 1u
               && sc_home_next_k(SC_HOME_SITDOWN + 1u, 1, 0, 1, &k) == SC_HOME_SITDOWN && sc_home_next_k(SC_HOME_SITDOWN, 1, 0, 1, &k) == SC_HOME_STANDING && k
               && sc_home_next_k(SC_HOME_STANDING, 1, 0, 1, &k) == SC_HOME_RAISE && sc_home_next_k(SC_HOME_RAISE - 1u, 1, 1, 1, &k) == SC_HOME_SITTING - 1u;
        ok2 &= sc_home_clip(SC_HOME_RAISE) == SC_HOME_RAISE_CLIP && sc_home_clip(SC_HOME_SEQ_LEN - 1u) == SC_HOME_PLAYING_CLIP
               && sc_home_due_ms(SC_HOME_PLAYING, 12000) == SC_HOME_WALK_MS;
        CHECK("home clips: the keys raise the melodica (from sitting: up first), PLAYING loops, let go it is lowered to STANDING (the music: on to sitting)", ok2);
    }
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
    {   // a move repeated: SC_GEST_REPEAT_MAX in a run score, the next starts a 15 s cooldown, then a fresh run
        uint32_t i, ms = 100000u, ok = 1;
        sc_gest_init(&g);
        for (i = 0; i < SC_GEST_REPEAT_MAX; i++, ms += 1000u) {
            ok &= sc_gest_cc(&g, SC_CC_ISO_SUB, 127, ms, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_DROPOUT;
            sc_gest_cc(&g, SC_CC_ISO_SUB, 0, ms + 500u, 0); sc_gest_take(&g, &h);
        }
        ok &= !sc_gest_cc(&g, SC_CC_ISO_SUB, 127, ms, 0) && g.cooled == SC_GM_DROPOUT && g.cools >= 1u;
        CHECK("gest: a move past its repeats: its cooldown starts (said once), not scored", ok);
        sc_gest_cc(&g, SC_CC_ISO_SUB, 0, ms + 500u, 0); g.cooled = 0;   // (its release: SLAM BACK's own cooldown)
        ok = !sc_gest_cc(&g, SC_CC_ISO_SUB, 127, ms + 10000u, 0) && !g.cooled;
        sc_gest_cc(&g, SC_CC_ISO_SUB, 0, ms + 10500u, 0);
        CHECK("gest: ...still cooling 10 s on", ok);
        ok = sc_gest_cc(&g, SC_CC_ISO_SUB, 127, ms + SC_GEST_REST_MS, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_DROPOUT;
        CHECK("gest: ...15 s on: it scores again (a fresh run)", ok);
        sc_gest_init(&g);
        for (i = 0; i < 2u * SC_GEST_REPEAT_MAX; i++) ok &= sc_gest_cc(&g, SC_CC_ISO_SUB, 127, 200000u + i * 16000u, 0) && sc_gest_take(&g, &h)
                                                         && (sc_gest_cc(&g, SC_CC_ISO_SUB, 0, 200500u + i * 16000u, 0), 1);
        CHECK("gest: repeats rested 15 s apart never cool down (the session flows)", ok && !g.cools);
    }
    {   // the TUBBY SPECIAL at a human's pace: a bank switched between its steps (10 s in all)
        sc_gest_init(&g);
        sc_gest_cc(&g, SC_CC_ECHO_SEND, 10, 0, 0);
        sc_gest_cc(&g, SC_CC_ISO_SUB, 127, 1000, 0); sc_gest_take(&g, &h);
        sc_gest_cc(&g, SC_CC_ECHO_SEND, 80, 5000, 0); sc_gest_cc(&g, SC_CC_ECHO_SEND, 10, 5600, 0); sc_gest_take(&g, &h);
        CHECK("gest: drop, throw, back in over 10 s: a TUBBY SPECIAL", sc_gest_cc(&g, SC_CC_ISO_SUB, 0, 11000, 0) && g.out.move == SC_GM_TUBBY && g.out.combo);
    }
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
    CHECK("gest: a combo's steps past its window are singles", sc_gest_cc(&g, SC_CC_REWIND, 127, 1100 + 9000 + 100, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_PULL_UP);
    sc_gest_init(&g);
    { uint32_t t = 1000, i, ok = 1;   // a chain: x0.25 a hit, to x3.0; broken by a gap past SC_GEST_CHAIN_MS
      for (i = 0; i < 12u; i++, t += 2000u) { g.reps[SC_GM_DROPOUT] = g.reps[SC_GM_SLAM_BACK] = 0;   // (the repeat cap aside)
          sc_gest_cc(&g, SC_CC_ISO_SUB, i & 1u ? 0 : 127, t, 0); sc_gest_take(&g, &h); ok &= h.chain == i + 1u && h.mult == (i < 8u ? 4u + i : 12u); }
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
      for (i = 0, n = 0; i < 10u; i++) { t += 8000u;   /* (16 s a kill: rested, no cooldown) */ n += sc_gest_cc(&g, SC_CC_ISO_SUB, i & 1u ? 127 : 0, t, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_DROPOUT && h.points == 150u; }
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
    CHECK("cat: the TUBBY's shape held past its window: VERSION ARCH", sc_gest_cc(&g, SC_CC_ISO_SUB, 0, 1000 + 12000 + 1000, 0) && sc_gest_take(&g, &h) && h.move == SC_GM_VERSION && h.combo);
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

// SIREN CHOP (gesture.h): SC_GEST_SCHOP_TAPS quick taps of the siren's trigger with a bending manual switch held
static int schop(sc_gest *g, uint32_t n, uint32_t t, uint32_t hold, uint32_t gap, sc_gest_hit *h)
{   // n taps from t (each held hold ms, gap ms press to press): 1 if the last one put SIREN CHOP out
    int got = 0;
    for (uint32_t k = 0; k < n; k++, t += gap) {
        sc_gest_cc(g, SC_CC_DSIREN, 127, t, 0);
        got = sc_gest_cc(g, SC_CC_DSIREN, 0, t + hold, 0) && sc_gest_take(g, h) && h->move == SC_GM_SIREN_CHOP;
    }
    return got;
}
static void test_siren_chop(void)
{
    static sc_gest g; sc_gest_hit h;
    sc_gest_init(&g); sc_gest_siren(&g, 3); sc_gest_cc(&g, SC_CC_SIREN_UP, 127, 900, 0);
    CHECK("schop: OCT+ held, 3 quick taps: SIREN CHOP (a combo, the last tap's stab not scored)",
          schop(&g, 3, 1000, 100, 300, &h) && h.combo && h.block == SC_GB_RESET && g.combos == 1u && h.chain == 2u);
    CHECK("schop: its name, tag and own callout", !strcmp(sc_gest_name(SC_GM_SIREN_CHOP), "SIREN CHOP") && !strcmp(sc_gest_tag(SC_GM_SIREN_CHOP), "SOUND SYSTEM")
          && sc_gest_callout(SC_GM_SIREN_CHOP) == SC_CALL_SIREN_CHOP && SC_CALL_SIREN_CHOP == SC_CALL_CHOP_THROW + 1 && SC_GM_SIREN_CHOP == SC_GM_CHOP_THROW + 1);
    CHECK("schop: again inside the combos' cooldown: no second one", !schop(&g, 3, 2200, 100, 300, &h) && g.combos == 1u);
    sc_gest_init(&g); sc_gest_siren(&g, 3); sc_gest_cc(&g, SC_CC_SIREN_DOWN, 127, 900, 0);
    CHECK("schop: OCT- held (A or D: both bend): SIREN CHOP", schop(&g, 3, 1000, 100, 300, &h));
    sc_gest_init(&g); sc_gest_siren(&g, 3);
    CHECK("schop: no switch held (unmodulated taps): none", !schop(&g, 3, 1000, 100, 300, &h) && !g.combos);
    sc_gest_init(&g); sc_gest_siren(&g, 0); sc_gest_cc(&g, SC_CC_SIREN_UP, 127, 900, 0);
    CHECK("schop: a switch held, the RATE not MANUAL (it bends nothing): none", !schop(&g, 3, 1000, 100, 300, &h) && !g.combos);
    sc_gest_init(&g); sc_gest_siren(&g, 2); sc_gest_cc(&g, SC_CC_SIREN_DOWN, 127, 900, 0);
    CHECK("schop: B or C with OCT- (it bends nothing there): none", !schop(&g, 3, 1000, 100, 300, &h) && !g.combos);
    sc_gest_init(&g); sc_gest_siren(&g, 2); sc_gest_cc(&g, SC_CC_SIREN_UP, 127, 900, 0);
    CHECK("schop: B or C with OCT+: SIREN CHOP", schop(&g, 3, 1000, 100, 300, &h));
    sc_gest_init(&g); sc_gest_siren(&g, 3); sc_gest_cc(&g, SC_CC_SIREN_UP, 127, 900, 0);
    CHECK("schop: slow taps (past the gap): none", !schop(&g, 3, 1000, 100, SC_GEST_SCHOP_GAP_MS + 50u, &h) && !g.combos);
    CHECK("schop: long holds (a wail each, past the tap): none", !schop(&g, 3, 5000, SC_GEST_SCHOP_TAP_MS + 50u, 400, &h) && !g.combos);
    CHECK("schop: two taps: none", !schop(&g, 2, 9000, 100, 300, &h) && !g.combos);
    sc_gest_cc(&g, SC_CC_DSIREN, 127, 12000, 0); sc_gest_cc(&g, SC_CC_DSIREN, 0, 15000, 0);   // latched, then a press off
    CHECK("schop: a latched siren then two taps: none (the latch no tap)", !schop(&g, 2, 15200, 100, 300, &h) && !g.combos);
    sc_gest_cc(&g, SC_CC_DSIREN, 127, 20000, 0); sc_gest_cc(&g, SC_CC_DSIREN, 0, 20100, 0);
    sc_gest_cc(&g, SC_CC_SIREN_UP, 0, 20200, 0);
    CHECK("schop: the switch let go mid-run: none", !schop(&g, 2, 20300, 100, 300, &h) && !g.combos);
    sc_gest_init(&g); sc_gest_round(&g, 1); sc_gest_siren(&g, 3); sc_gest_cc(&g, SC_CC_SIREN_UP, 127, 900, 0);
    { uint32_t k, c = 0, p[3] = {0};
      for (k = 0; k < 5u; k++) if (schop(&g, 3, 1000u + k * 16000u, 100, 300, &h)) { p[c < 3u ? c : 2u] = h.points; c++; }
      CHECK("schop: CLASH: capped at 3 a round, each scored less than the last", c == 3u && g.uses[SC_GM_SIREN_CHOP] == 3u
            && g.refused >= 2u && p[1] < p[0] && p[2] < p[1]); }
}

// CHOP THROW (gesture.h): the MIDS kill let go and back on inside SC_GEST_CHOP_WIN_MS, only while the echo is long
// (its longest head SC_GEST_CHOP_MS) and intense (SC_GEST_CHOP_FB); a kill, its release, the kill again from t
static int chop(sc_gest *g, uint8_t cc1, uint8_t cc2, uint32_t t, uint32_t open, sc_gest_hit *h)
{
    sc_gest_cc(g, cc1, 127, t, 0); sc_gest_take(g, h);
    sc_gest_cc(g, cc1, 0, t + 1000u, 0); sc_gest_take(g, h);
    return sc_gest_cc(g, cc2, 127, t + 1000u + open, 0) && sc_gest_take(g, h);
}
static void test_chop_throw(void)
{
    static sc_gest g; sc_gest_hit h;
    sc_gest_init(&g); sc_gest_echo(&g, 400, 16000);
    CHECK("chop: MIDS let through and killed again, the echo long and intense: CHOP THROW",
          chop(&g, SC_CC_ISO_MIDS, SC_CC_ISO_MIDS, 1000, 400, &h) && h.move == SC_GM_CHOP_THROW && h.combo && h.block == SC_GB_THROW && g.combos == 1u);
    CHECK("chop: its name, tag and own callout", !strcmp(sc_gest_name(SC_GM_CHOP_THROW), "CHOP THROW") && !strcmp(sc_gest_tag(SC_GM_CHOP_THROW), "DUB WISE")
          && sc_gest_callout(SC_GM_CHOP_THROW) == SC_CALL_CHOP_THROW && SC_CALL_CHOP_THROW == SC_CALL_READY + 1 && SC_GM_CHOP_THROW == SC_GM_ONE_DROP + 1);
    CHECK("chop: PERFECT, chain 3 (x1.5 x 6/4): 700 x 3 x 6 / 8", h.timing == SC_GT_PERFECT && h.chain == 3u && h.points == 1575u);
    sc_gest_init(&g); sc_gest_echo(&g, SC_GEST_CHOP_MS, SC_GEST_CHOP_FB);
    CHECK("chop: at the thresholds", chop(&g, SC_CC_ISO_MIDS, SC_CC_ISO_MIDS, 1000, 400, &h) && h.move == SC_GM_CHOP_THROW);
    sc_gest_init(&g); sc_gest_echo(&g, 400, SC_GEST_CHOP_FB - 1u);
    CHECK("chop: INTENSITY low: the DROP-OUT alone", chop(&g, SC_CC_ISO_MIDS, SC_CC_ISO_MIDS, 1000, 400, &h) && h.move == SC_GM_DROPOUT && !h.combo && !g.combos);
    sc_gest_init(&g); sc_gest_echo(&g, SC_GEST_CHOP_MS - 1u, 16000);
    CHECK("chop: the delay short: the DROP-OUT alone", chop(&g, SC_CC_ISO_MIDS, SC_CC_ISO_MIDS, 1000, 400, &h) && h.move == SC_GM_DROPOUT && !g.combos);
    sc_gest_init(&g); sc_gest_echo(&g, 0, 16000);
    CHECK("chop: no head on (REVERB ONLY): the DROP-OUT alone", chop(&g, SC_CC_ISO_MIDS, SC_CC_ISO_MIDS, 1000, 400, &h) && h.move == SC_GM_DROPOUT && !g.combos);
    sc_gest_init(&g); sc_gest_echo(&g, 400, 16000);
    CHECK("chop: the SUB kill: no CHOP THROW", chop(&g, SC_CC_ISO_SUB, SC_CC_ISO_SUB, 1000, 400, &h) && h.move == SC_GM_DROPOUT && !g.combos);
    sc_gest_init(&g); sc_gest_echo(&g, 400, 16000);
    CHECK("chop: the TOPS kill: no CHOP THROW", chop(&g, SC_CC_ISO_TOPS, SC_CC_ISO_TOPS, 1000, 400, &h) && h.move == SC_GM_DROPOUT && !g.combos);
    sc_gest_init(&g); sc_gest_echo(&g, 400, 16000);
    CHECK("chop: MIDS let go, TOPS killed: no CHOP THROW", chop(&g, SC_CC_ISO_MIDS, SC_CC_ISO_TOPS, 1000, 400, &h) && h.move == SC_GM_DROPOUT && !g.combos);
    sc_gest_init(&g); sc_gest_echo(&g, 400, 16000);
    CHECK("chop: MIDS open past the window: no CHOP THROW", chop(&g, SC_CC_ISO_MIDS, SC_CC_ISO_MIDS, 1000, SC_GEST_CHOP_WIN_MS + 1u, &h) && h.move == SC_GM_DROPOUT && !g.combos);
    sc_gest_init(&g); sc_gest_echo(&g, 400, 16000);
    sc_gest_cc(&g, SC_CC_ISO_MIDS, 127, 1000, 0); sc_gest_cc(&g, SC_CC_ISO_MIDS, 0, 1300, 0); sc_gest_take(&g, &h);
    CHECK("chop: the kill again inside the DROP-OUT's cooldown: spam, no combo", !sc_gest_cc(&g, SC_CC_ISO_MIDS, 127, 1000 + SC_GEST_COOL_MS - 1u, 0) && !g.combos && g.spam == 1u);
    sc_gest_init(&g); sc_gest_round(&g, 1); sc_gest_echo(&g, 400, 16000);
    { uint32_t k, c = 0, p[3] = {0};
      for (k = 0; k < 5u; k++)   /* (16 s apart: each a fresh run, past SC_GEST_REST_MS) */
          if (chop(&g, SC_CC_ISO_MIDS, SC_CC_ISO_MIDS, 1000u + k * 16000u, 400, &h) && h.move == SC_GM_CHOP_THROW) { p[c < 3u ? c : 2u] = h.points; c++; }
      CHECK("chop: CLASH: capped at 3 a round, each scored less than the last (the rules' decay)", c == 3u && g.uses[SC_GM_CHOP_THROW] == 3u && g.refused == 2u
            && p[1] < p[0] && p[2] < p[1]);
      sc_gest_round(&g, 1);
      CHECK("chop: ...a new round: scored again", chop(&g, SC_CC_ISO_MIDS, SC_CC_ISO_MIDS, 100000, 400, &h) && h.move == SC_GM_CHOP_THROW); }
}

// GLO GLOBAL CALLOUTS (SC_CLASH_CALL_MUTE): the callouts' robot voice and / or their SFX muted; READY (its phrase,
// then the air horn) as each setting has it; nothing left: a no-op (no duck); the player's own voices untouched
static void test_call_mute(void)
{
    static sc_midi_router r; static sc_engine e; int16_t out[SC_BLOCK];
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024);
    sc_speech_test_table(sc_test_calls); tune_run(&e, out, 200, 0);
#define MU(v) do { sc_event m_ = { e.clock.tick, SC_EV_CLASH, 0, 0, SC_CLASH_CALL_MUTE, (v), SC_TRACK_GLOBAL }; sc_evq_push(&r.in, &m_); tune_run(&e, out, 2, 0); } while (0)
#define SAY() do { sc_event c_ = { e.clock.tick, SC_EV_CALLOUT, 0, 0, SC_CALL_READY, 1, SC_TRACK_GLOBAL }; sc_evq_push(&r.in, &c_); } while (0)
    uint32_t said, sfx, n; int talked, duck;
#define RUN() do { said = e.co_said; sfx = e.co_sfx; talked = duck = 0; SAY(); \
        for (n = 0; n < 60000u && (e.co_id || !sc_speech_quiet(&e.speech) || !sc_sfx_quiet(&e.cue_sfx) || e.co_then || n < 2000u); n++) { \
            tune_run(&e, out, 1, 0); talked |= !sc_speech_quiet(&e.speech); duck |= e.co_dry_duck.target != SC_Q15_ONE; } \
        tune_run(&e, out, 3000, 0); } while (0)
    MU(SC_CALL_MUTE_ROBOT); RUN();
    CHECK("call mute: ROBOT OFF: READY is the air horn alone (no words)", !talked && e.co_sfx == sfx + 1u && e.co_said == said + 1u);
    MU(SC_CALL_MUTE_SFX); RUN();
    CHECK("call mute: SFX OFF: READY is its words alone (no horn after)", talked && e.co_sfx == sfx && e.co_said == said + 1u);
    MU(SC_CALL_MUTE_ROBOT | SC_CALL_MUTE_SFX); RUN();
    CHECK("call mute: BOTH OFF: a no-op (nothing said, nothing played, no duck)", !talked && !duck && e.co_sfx == sfx && e.co_said == said);
    MU(0); RUN();
    CHECK("call mute: ON: READY's words, then the horn", talked && e.co_sfx == sfx + 1u && e.co_said == said + 1u);
#define VOL(v) do { sc_event v_ = { e.clock.tick, SC_EV_CLASH, 0, 0, SC_CLASH_CALL_VOL, (v), SC_TRACK_GLOBAL }; sc_evq_push(&r.in, &v_); tune_run(&e, out, 40, 0); } while (0)
    VOL(5);
    CHECK("call vol: 5 of 10: a quarter's gain (squared), ramped there", e.call_vol == 5u && sc_ramp_done(&e.co_vol)
          && sc_ramp_gain(&e.co_vol) == (int16_t)((uint32_t)SC_Q15_ONE * 25u / 100u));
    RUN();
    CHECK("call vol: 5: READY still plays (its words, the horn)", talked && e.co_sfx == sfx + 1u && e.co_said == said + 1u);
    VOL(0); RUN();
    CHECK("call vol: 0: a no-op (nothing said, nothing played, no duck)", !talked && !duck && e.co_sfx == sfx && e.co_said == said);
    VOL(SC_CALL_VOL_MAX);
    CHECK("call vol: 10: unity (the level as tuned)", sc_ramp_gain(&e.co_vol) == SC_Q15_ONE);
#undef VOL
    MU(SC_CALL_MUTE_ROBOT | SC_CALL_MUTE_SFX);
    sc_event sm = { e.clock.tick, SC_EV_CLASH, 0, 0, SC_CLASH_SMOKE, 1, SC_TRACK_GLOBAL }; sc_evq_push(&r.in, &sm); tune_run(&e, out, 4, 0);
    CHECK("call mute: BOTH OFF leaves the rest alone (the smoke-out's bong still plays)", !sc_sfx_quiet(&e.sfx) && e.smk_duck);
    { sc_event st = { e.clock.tick, SC_EV_CLASH, 0, 0, SC_CLASH_STAMP, 0, SC_TRACK_GLOBAL }; const uint32_t h0 = e.sfx.hits;
      sc_evq_push(&r.in, &st); tune_run(&e, out, 4, 0);
      CHECK("stamp: SC_CLASH_STAMP fires the STAMP sfx on the one-shot voice (no callout: never muted)",
            e.sfx.hits == h0 + 1u && e.sfx.p == &sc_sfx_presets[SC_SFX_STAMP] && sc_sfx_presets[SC_SFX_STAMP].n == 3u); }
#undef MU
#undef SAY
#undef RUN
    sc_speech_test_table(0);
}
// Speech callouts (speech_cfg.h; the fixture's hand-made clips, run_tests.sh SC_SPEECH_HDR): the queue (one pending,
// on the beat, the cooldown, no repeat unless forced), held through a pull-up, BT ducked as the groove, ABORT / panic
static void test_callouts(void)
{
    static sc_midi_router r; static sc_engine e; static int16_t ring[2 * 4096]; static sc_btin bt; int16_t out[SC_BLOCK];
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024);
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
    const int16_t d0 = bt.duck.target;
    CO(SC_CALL_KNOCKOUT, 1); UNTIL(!sc_speech_quiet(&e.speech), 4000u); tune_run(&e, out, 20, 1);   /* (the duck down: 16 blocks) */
    const int16_t dk = bt.duck.target, dmix = sc_ramp_gain(&e.co_dry_duck);
    UNTIL(sc_speech_quiet(&e.speech), 4000u); tune_run(&e, out, 400, 1);
    CHECK("callout: the dry music ducked -12 dB while it talks (BT not twice; the FX returns not), back to unity after",
          d0 == SC_Q15_ONE && dk == SC_Q15_ONE && bt.duck.target == SC_Q15_ONE
          && dmix == SC_CALL_DUCK_Q15 && e.co_dry_duck.target == SC_Q15_ONE && sc_ramp_done(&e.co_dry_duck));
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
    e.clash.cfg.call_cooldown = 2u * SC_PPQN; const uint32_t last = e.co_last_at;
    CO(SC_CALL_FORWARD, 0); UNTIL(e.co_said == said + 3u, 8000u);
    CHECK("callout: the cooldown holds the next one", e.co_said == said + 3u && e.co_last_at - last >= 2u * SC_PPQN);
    e.clash.cfg.call_cooldown = SC_PPQN;
    // a pull-up: a callout talking fades, nothing said through its duck, its own (PULL UP) after the rest
    UNTIL(sc_speech_quiet(&e.speech), 4000u);
    CO(SC_CALL_KNOCKOUT, 1); UNTIL(!sc_speech_quiet(&e.speech), 4000u);
    e.co_pull = 1; e.co_pull_duck = 0; e.co_pull_at = e.clock.tick; e.scrub.duck = 1;   /* (the REWIND's arming, as clash_cmd's) */
    sc_speech_stop(&e.speech); CO(SC_CALL_FORWARD, 0);
    const uint32_t s0 = e.co_said; tune_run(&e, out, 600, 1);
    CHECK("callout: nothing said through a pull-up's duck", e.co_said == s0 && sc_speech_quiet(&e.speech));
    e.scrub.duck = 0; UNTIL(e.co_said > s0, 8000u);
    CHECK("callout: the pull-up's own after its rest (it wins the queue)", e.co_last == SC_CALL_PULL_UP && !e.co_pull);
    UNTIL(sc_speech_quiet(&e.speech), 4000u); UNTIL(e.clock.tick - e.co_last_at >= 2u * SC_PPQN, 40000u);   /* past the cooldown */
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
        uint32_t last = 0, seen = 0; int twice = 0, sir_dry = 1;
        for (int i = 0; i < 24; i++) {
            CO(SC_CALL_WHEEL, 1);
            UNTIL(!sc_speech_quiet(&e.speech) || !sc_sfx_quiet(&e.cue_sfx) || !sc_siren_quiet(&e.cue_siren), 8000u);
            const uint32_t k = e.co_vlast[SC_CALL_WHEEL];   /* 1 its line, 2 the horn, 3 CLASSIC, 4 AIR HORN (sirens) */
            if (k >= 3u) { tune_run(&e, out, 20, 1); sir_dry &= sc_ramp_gain(&e.co_dry_duck) == SC_CALL_DUCK_Q15 && e.dsiren.stage == SC_SIREN_IDLE; }
            twice |= k == last; last = k; seen |= 1u << k;
            UNTIL(sc_speech_quiet(&e.speech) && sc_sfx_quiet(&e.cue_sfx) && sc_siren_quiet(&e.cue_siren), 40000u); tune_run(&e, out, 60, 1);
        }
        CHECK("cue: WHEEL plays its line, the air horn or a siren preset, at random, never the same twice running", !twice && seen == 0x1Eu);
        CHECK("cue: a siren preset: its own voice (the player's siren untouched), the dry music ducked, let go on its time",
              sir_dry && sc_siren_quiet(&e.cue_siren) && !e.co_sir_n);
        /* READY: its phrase, then (THEN) the horn; the mix ducked through both, the gap too, back to unity after */
        CO(SC_CALL_READY, 1); UNTIL(!sc_speech_quiet(&e.speech), 8000u);
        const uint32_t f0 = e.co_sfx; int up = 0;
        while (sc_sfx_quiet(&e.cue_sfx) && e.co_then) { tune_run(&e, out, 1, 1); if (e.co_then) up |= e.co_dry_duck.target != SC_CALL_DUCK_Q15; }   /* (the gap) */
        const int horn = !sc_sfx_quiet(&e.cue_sfx) && e.cue_sfx.p == &sc_sfx_presets[SC_SFX_AIRHORN] && e.co_sfx == f0 + 1u;
        tune_run(&e, out, 20, 1); const int16_t dh = sc_ramp_gain(&e.co_dry_duck);
        UNTIL(sc_sfx_quiet(&e.cue_sfx), 40000u); tune_run(&e, out, 400, 1);
        CHECK("cue: READY says its phrase, then the air horn, both through the FX (the dry music ducked through both), back after",
              horn && !up && dh == SC_CALL_DUCK_Q15 && sc_speech_quiet(&e.speech)
              && e.co_dry_duck.target == SC_Q15_ONE && sc_ramp_done(&e.co_dry_duck));
        /* no words baked (the committed app/): READY is the horn alone, ducked; an id with nothing still a no-op */
        sc_speech_test_table(0); tune_run(&e, out, 100, 1);
        const uint32_t f1 = e.co_sfx; CO(SC_CALL_READY, 1); UNTIL(!sc_sfx_quiet(&e.cue_sfx), 8000u); tune_run(&e, out, 20, 1);
        CHECK("cue: no words baked: READY is the air horn alone, the dry music ducked (not the whole mix)", e.co_sfx == f1 + 1u
              && sc_speech_quiet(&e.speech) && sc_ramp_gain(&e.co_dry_duck) == SC_CALL_DUCK_Q15);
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

// DUB SATTA (satta.h): the pre-kill tap, the bass follower (YIN + parabolic fit + the tuning offset), the freezes
// (scrub / REWIND, the BT pause), the R+5th skank, the key's hysteresis
static void sat_run(sc_engine *e, sc_satta *s, int16_t *src, int16_t *out, double hz, uint32_t blocks, uint32_t *n)
{
    for (uint32_t b = 0; b < blocks; b++) {
        for (uint32_t i = 0; i < SC_BLOCK; i++, (*n)++) src[i] = (int16_t)(8000.0 * sin(6.283185307179586 * hz * (double)*n / 44100.0));
        sc_usbroute_block(&e->usbr, SC_BLOCK); sc_engine_usb_block(e, src); sc_engine_render(e, out, SC_BLOCK);
        sc_satta_step(s);
    }
}
static void sat_hops(sc_satta *s, const int *seq, uint32_t nseq, uint32_t hops_each, uint32_t cycles)
{
    for (uint32_t c = 0; c < cycles; c++) for (uint32_t k = 0; k < nseq; k++) for (uint32_t h = 0; h < hops_each; h++) sc_satta_hop(s, seq[k]);
}
static void test_satta_guide(void)   // the key guide's hysteresis and debounce; the grind's chain and its cash-in
{
    static sc_satta s; sc_satta_guide g = {0, 0, 0}; uint32_t t = 1000u, m;
    sc_satta_init(&s);
    s.locked = 1; s.root = 9; s.fam = SC_SATTA_MINOR; s.fam3 = SC_SATTA_MINOR; s.conf = 49;
    m = sc_satta_guide_step(&g, &s, t); t += 500u; m |= sc_satta_guide_step(&g, &s, t);
    CHECK("satta guide: under 50 % never lit", m == 0u);
    s.conf = 50; (void)sc_satta_guide_step(&g, &s, t); t += 399u; m = sc_satta_guide_step(&g, &s, t);
    const int wait = m == 0u;
    t += 1u; m = sc_satta_guide_step(&g, &s, t);
    CHECK("satta guide: at 50 % lit after 400 ms steady (A minor's pitch classes)", wait && m == (sc_satta_mask(&s) & 0xFFFu) && (m >> 9 & 1u) && (m >> 0 & 1u) && !(m >> 1 & 1u));
    {   int strobe = 0;                  /* wobbling 46..52: kept lit throughout */
        for (int i = 0; i < 40; i++) { s.conf = (uint8_t)(i & 1 ? 46 : 52); t += 50u; strobe |= sc_satta_guide_step(&g, &s, t) == 0u; }
        s.conf = 44; t += 50u; const int held = sc_satta_guide_step(&g, &s, t) != 0u;   /* (under 45: off only after 400 ms) */
        s.conf = 47; t += 50u; (void)sc_satta_guide_step(&g, &s, t); s.conf = 44;   /* (a blip back up: the wait from again) */
        t += 300u; const int held2 = sc_satta_guide_step(&g, &s, t) != 0u; t += 400u;
        CHECK("satta guide: hysteresis 45-50 % (no strobe), off under 45 % only after 400 ms steady",
              !strobe && held && held2 && sc_satta_guide_step(&g, &s, t) == 0u); }
    {   uint8_t c = 0;
        c = sc_satta_grind(c, SC_SATTA_SKANK); c = sc_satta_grind(c, SC_SATTA_STRONG); c = sc_satta_grind(c, SC_SATTA_SCALE);
        c = sc_satta_grind(c, SC_SATTA_GRACE); c = sc_satta_grind(c, SC_SATTA_PEND);
        const int built = c == 6u;
        c = sc_satta_grind(c, SC_SATTA_MISS);
        const int halved = c == 3u;
        for (int i = 0; i < 20; i++) c = sc_satta_grind(c, SC_SATTA_SKANK);
        CHECK("satta grind: skank +3, root/5th +2, scale +1, grace / pending 0, a miss halves, capped at 16",
              built && halved && c == SC_SATTA_GRIND_MAX);
        CHECK("satta grind: cashed in x(16+g)/16 on the rules' points (x2 at the cap; 0 stays 0)",
              sc_satta_grind_pts(100u, 0) == 100u && sc_satta_grind_pts(100u, 8) == 150u && sc_satta_grind_pts(100u, 16) == 200u
              && sc_satta_grind_pts(100u, 40) == 200u && sc_satta_grind_pts(0u, 16) == 0u); }
    CHECK("satta grind: a note's own points (scale 5, root/5th 10, skank 20, x the chain; grace / miss 0)",
          sc_satta_grind_note_pts(SC_SATTA_SCALE, 0) == 5u && sc_satta_grind_note_pts(SC_SATTA_STRONG, 0) == 10u
          && sc_satta_grind_note_pts(SC_SATTA_SKANK, 16) == 40u && sc_satta_grind_note_pts(SC_SATTA_STRONG, 8) == 15u
          && sc_satta_grind_note_pts(SC_SATTA_GRACE, 16) == 0u && sc_satta_grind_note_pts(SC_SATTA_MISS, 16) == 0u);
}
static void test_satta(void)
{
    static sc_midi_router r; static sc_engine e; static sc_satta s; static int16_t src[SC_BLOCK]; int16_t out[SC_BLOCK];
    uint32_t n = 0;
    const uint32_t sec = 44100u / SC_BLOCK;
    sc_midi_init(&r, 0x07, 0, 0xFFFF);
    sc_engine_init(&e, 44100, 12000, &r.in, 0, dub_buf, 1024);
    sc_engine_usb_in(&e, 1); sc_usbroute_want(&e.usbr, 1);
    sc_satta_init(&s); e.satta = &s;
    sat_run(&e, &s, src, out, 110.0, sec, &n);
    CHECK("satta: off: never fed, no work", s.fed == 0u && s.wr == 0u && s.pitches == 0u);
    s.on = 1;
    for (uint8_t c = SC_CC_ISO_SUB; c <= SC_CC_ISO_TOPS; c++) CC10X(c, 127);   // every band killed: the tap is before them
    sat_run(&e, &s, src, out, 110.0 * pow(2.0, 0.2 / 12.0), 4u * sec, &n);   // A2, 20 cents sharp
    int32_t big = 0; for (uint32_t i = 0; i < SC_BLOCK; i++) { const int32_t a = e.dry[i] < 0 ? -e.dry[i] : e.dry[i]; if (a > big) big = a; }
    CHECK("satta: pre-kill tap: every band killed (the dry block silent), the follower still hears A2", e.pre.kill == 15u && big <= 2 && s.bass == 45);
    CHECK("satta: the tuning offset learnt (+20 cents), the note snapped to A2", s.tune > 0.15f && s.tune < 0.25f && s.pitches > 100u);
    {   // the parabolic fit: a pitch between lags, to a few cents
        float x[SC_SATTA_SPAN], ap; const double f = 98.0;   // G2 (lag 14.06)
        for (uint32_t j = 0; j < SC_SATTA_SPAN; j++) x[j] = (float)(0.3 * sin(6.283185307179586 * f * j / 1378.125) + 0.1 * sin(2 * 6.283185307179586 * f * j / 1378.125));
        const float m = sc_satta_pitch(&s, x, &ap);
        CHECK("satta: YIN + parabolic fit: G2 within 5 cents", m > 42.95f && m < 43.05f && ap < 0.1f);
    }
    for (uint8_t c = SC_CC_ISO_SUB; c <= SC_CC_ISO_TOPS; c++) CC10X(c, 0);
    {   // REWIND / scrub: the render's duck window freezes it; a new note under it unheard; fresh again after
        const uint32_t p0 = s.pitches;
        e.scrub.duck = 1;
        sat_run(&e, &s, src, out, 82.41, sec, &n);       // E2 under the scrub
        CHECK("satta: scrub / REWIND duck: frozen (no pitch, the bass and key held, the ring fresh again)",
              (s.hold_eng & SC_SATTA_H_SCRUB) && s.frozen && s.pitches == p0 && s.bass == 45 && s.fresh == 0u);
        e.scrub.duck = 0;
        sat_run(&e, &s, src, out, 82.41, 2u * sec, &n);
        CHECK("satta: scrub over: thawed, the new note heard", !s.frozen && s.bass == 40 && s.pitches > p0);
        s.hold_app = SC_SATTA_H_PULL;                    // SEL's pull-up (the app's): frozen alike
        const uint32_t p1 = s.pitches;
        sat_run(&e, &s, src, out, 110.0, sec / 2u, &n);
        CHECK("satta: SEL's pull-up: frozen", s.frozen && s.pitches == p1 && s.bass == 40);
        s.hold_app = 0;
    }
    // the key: an A-minor two-chord vamp in R+5ths (Am, G: A E G D), no third ever: locked on A, R+5
    sc_satta_init(&s);
    static const int VAMP[] = {45, 45, 52, 52, 43, 43, 50, 50}, CMAJ[] = {48, 48, 55, 55, 52, 48, 53, 55}, GONLY[] = {43};
    sat_hops(&s, VAMP, 8, 20, 1);
    CHECK("satta: vamp: locked on A, no third heard: R+5", s.locked && s.root == 9u && s.fam == SC_SATTA_R5);
    sat_hops(&s, VAMP, 8, 20, 40);
    CHECK("satta: hysteresis: 40 bars of the two-chord vamp, A held (never flipped)", s.root == 9u && s.switches == 0u && s.conf > 0u);
    sat_hops(&s, GONLY, 1, 43, 1);                       // a second of G alone (a fill)
    CHECK("satta: hysteresis: a second on the other chord, still A", s.root == 9u && s.switches == 0u);
    {   // the judge on the held key
        uint32_t t = 1000;
        const uint32_t m0 = s.misses;
        CHECK("satta: R+5th skank (A3+E4) accepted", sc_satta_note_on(&s, 57, t) == SC_SATTA_STRONG && sc_satta_note_on(&s, 64, t + 10) == SC_SATTA_SKANK);
        sc_satta_note_off(&s, 57, t + 100); sc_satta_note_off(&s, 64, t + 100); t += 500;
        CHECK("satta: R+8ve skank (A3+A4) accepted", sc_satta_note_on(&s, 57, t) == SC_SATTA_STRONG && sc_satta_note_on(&s, 69, t + 5) == SC_SATTA_SKANK);
        sc_satta_note_off(&s, 57, t + 100); sc_satta_note_off(&s, 69, t + 100); t += 500;
        const uint8_t g3 = sc_satta_note_on(&s, 60, t); sc_satta_note_off(&s, 60, t + 300); t += 500;
        const uint8_t g4 = sc_satta_note_on(&s, 61, t); sc_satta_note_off(&s, 61, t + 300); t += 500;
        CHECK("satta: R+5: either third a scale tone (a missing third never a miss)", g3 == SC_SATTA_SCALE && g4 == SC_SATTA_SCALE && s.misses == m0);
        const uint8_t pp = sc_satta_note_on(&s, 58, t), pg = sc_satta_note_off(&s, 58, t + 120); t += 500;   // Bb: passing
        sc_satta_note_on(&s, 58, t); const uint8_t pm = sc_satta_note_off(&s, 58, t + 600); t += 1000;
        CHECK("satta: a passing tone: grace if let go quickly, a miss if held", pp == SC_SATTA_PEND && pg == SC_SATTA_GRACE && pm == SC_SATTA_MISS && s.misses == m0 + 1u);
    }
    {   // the BT pause: frozen; no phrase composed or played, the judge never misses; back: they play
        static sc_satta_phrase ph; sc_satta_hit h; uint32_t rng = 1;
        s.conf = 100u;                       // (a sure key for the crew's phrases from here: the 60 % rule checked below)
        const int ok0 = sc_satta_compose(&s, SC_SATTA_TUBBY, SC_SATTA_PH_SKANK, &rng, &ph);
        s.hold_app = SC_SATTA_H_PAUSE; s.on = 1; sc_satta_step(&s);
        const int fc = sc_satta_compose(&s, SC_SATTA_ARK, SC_SATTA_PH_SOLO, &rng, &ph);
        int fp = 0; for (uint32_t st = 0; st < 32u; st++) fp += sc_satta_play(&s, &ph, st, &h);
        const uint32_t m0 = s.misses; sc_satta_note_on(&s, 58, 9000); sc_satta_note_off(&s, 58, 9900);
        CHECK("satta: BT pause: frozen, no phrase composed or played, no miss", ok0 && s.frozen && !fc && fp == 0 && s.misses == m0);
        s.hold_app = 0; s.on = 0; sc_satta_step(&s);
        s.conf = SC_SATTA_CONF_MIN; const int lo1 = sc_satta_compose(&s, SC_SATTA_TUBBY, SC_SATTA_PH_SKANK, &rng, &ph);
        const int lo2 = sc_satta_compose(&s, SC_SATTA_PROF, SC_SATTA_PH_SOLO, &rng, &ph);
        s.conf = SC_SATTA_CONF_MIN + 1u; const int hi = sc_satta_compose(&s, SC_SATTA_TUBBY, SC_SATTA_PH_SKANK, &rng, &ph);
        s.conf = 100u;
        CHECK("satta: the crew plays only over a key above 60% (no skank or solo at 60%, a skank at 61%)", !lo1 && !lo2 && hi);
    }
    {   // the crew's phrases, 200 of each kind and style
        static sc_satta_phrase ph; sc_satta_hit h; uint32_t rng = 7;
        uint32_t sk_bad = 0, sk_ev = 0, sk_few = 0, out = 0, steps = 0, ints = 0, big = 0, leg = 0, stc = 0, home = 0, start = 0, breath = 0, nph = 0, lo = 0, hi = 0;
        const uint32_t r = s.root % 12u;
        uint32_t blen[SC_SATTA_BARS_MAX + 1u] = {0}, bout = 0, nmax = 0;
        for (uint32_t it = 0; it < 200u; it++) for (uint8_t y = 0; y < SC_SATTA_NSTYLE; y++) {
            sc_satta_compose(&s, y, SC_SATTA_PH_SKANK, &rng, &ph);
            if (ph.n > nmax) nmax = ph.n;
            uint32_t bars = ph.bars;
            if (bars >= SC_SATTA_BARS_MIN && bars <= SC_SATTA_BARS_MAX) blen[bars]++; else bout++;
            if (ph.n < bars * 2u - 1u) sk_few++;
            for (uint32_t k = 0; k < ph.n; k++) {
                const sc_satta_ev *e = &ph.ev[k];
                sk_ev++;
                if (e->at % 4u == 0u || e->at >= bars * 16u || !(e->flags & SC_SATTA_F_REL)) sk_bad++;   // never on the beat
            }
            for (uint32_t st = 0; st < bars * 16u; st++)
                while (sc_satta_play(&s, &ph, st, &h)) for (uint32_t i = 0; i < h.n; i++) {
                    out += h.note[i] < SC_SATTA_LO || h.note[i] > SC_SATTA_HI;
                    if (i && h.note[i] != h.note[0] + 7u && h.note[i] != h.note[0] + 12u) sk_bad++;   // R+5th / 8ve
                }
            sc_satta_compose(&s, y, SC_SATTA_PH_SOLO, &rng, &ph); nph++;
            if (ph.n > nmax) nmax = ph.n;
            bars = ph.bars;
            if (bars >= SC_SATTA_BARS_MIN && bars <= SC_SATTA_BARS_MAX) blen[bars]++; else bout++;
            int prev = -1, has_l = 0, has_s = 0; uint32_t end = 0;
            for (uint32_t st = 0; st < bars * 16u; st++)
                while (sc_satta_play(&s, &ph, st, &h)) {
                    const int n = h.note[0];
                    out += n < (int)SC_SATTA_LO || n > (int)SC_SATTA_HI; lo += n < 77; hi += n >= 77;
                    if (prev < 0) { const uint32_t pc = ((uint32_t)n + 12u - r) % 12u; start += pc == 0u || pc == 7u || pc == 10u || pc == 2u; }
                    else { const int d = n > prev ? n - prev : prev - n; ints++; steps += d <= 3; big += d > 12; }
                    has_l |= (h.flags & SC_SATTA_F_LEGATO) != 0; has_s |= (h.flags & SC_SATTA_F_STACC) != 0;
                    prev = n; end = st + h.len16;
                }
            { const uint32_t pc = ((uint32_t)prev + 12u - r) % 12u; home += pc == 0u || pc == 7u; }
            leg += (uint32_t)has_l; stc += (uint32_t)has_s; breath += end < bars * 16u;
        }
        {   uint32_t every = 1; for (uint32_t b = SC_SATTA_BARS_MIN; b <= SC_SATTA_BARS_MAX; b++) every &= blen[b] > 100u;
            CHECK("satta: phrases 1 to 4 bars, each length played", bout == 0u && every);
            CHECK("satta: the densest phrase (PROF-SCI's 16ths over 4 bars) under the buffer's 36 events, never clipped", nmax < SC_SATTA_PH_MAX); }
        CHECK("satta: skank: 1-4 bar grooves on the off-beats (R+5th / 8ve, on the chord), never one-off stabs", sk_bad == 0u && sk_few == 0u && sk_ev > 600u * 2u);
        CHECK("satta: solo: mostly stepwise (>= 60 %), no leap past an octave", ints && steps * 100u >= ints * 60u && big == 0u);
        CHECK("satta: solo: legato slurs and staccato pickups in every phrase, a breath after", leg == nph && stc == nph && breath == nph);
        CHECK("satta: solo: starts on 1 / 5 / b7 / 2, ends home on the root or the 5th", start == nph && home == nph);
        CHECK("satta: crew: every note in the keys' octave 1 (F4..G6), low and high halves both played", out == 0u && lo > 0u && hi > 0u);
    }
    sat_hops(&s, CMAJ, 8, 20, 30);                       // a new tune: C major, clearly, for half a minute
    CHECK("satta: hysteresis: a clear, held change moves the key to C (by way of G, its 5th, at most)",
          s.root == 0u && (s.fam3 == SC_SATTA_MIXO || s.fam3 == SC_SATTA_MAJOR) && s.switches >= 1u && s.switches <= 2u);
}

int main(void)
{
    test_clock(); test_evq_midi(); test_cpu2(); test_bus();
    test_midi_guards(); test_cpu2_edges(); test_bus_counters();
    test_ramp_dub(); test_engine_slice(); test_engine_cpu2(); test_engine_lifecycle();
    test_tracks();
    test_pitch_tab();
    test_melodica();
    test_chord();
    test_status();
    test_clash();
    test_guard(); test_siren(); test_siren_shots(); test_siren_sync(); test_sfx(); test_callouts(); test_btin(); test_btin_feed(); test_asrc();
    test_route_cmds();
    test_hud();
    test_live_routing(); test_clocksrc(); test_bpm(); test_clkauto(); test_clash_mode(); test_tune(); test_tune_usb(); test_next_militant(); test_next_owed(); test_live_bt(); test_handoff(); test_stage_c(); test_kill_pre_fx(); test_scrub(); test_scrub_open(); test_satan(); test_tubby_gest(); test_tubby(); test_tubby_clash(); test_smoke(); test_call_mute(); test_scrub_duck(); test_satta(); test_satta_guide();
    test_preamp();
    test_echo();
    test_reverb();
    test_meter(); test_ride();
    test_sweep();
    test_usbroute();
    test_vcancel();
    test_fx_c2();
    test_art();
    test_gesture(); test_gest_catalog(); test_chop_throw(); test_siren_chop();
    test_home_art();
    test_home_clips();
    test_space_wash();
    test_art_cam();
    return fails ? 1 : 0;
}
