// SPDX-License-Identifier: MPL-2.0
// Host-simulator checks for app/engine and app/midi (built and run by tests/run_tests.sh).
#include <stdio.h>
#include "../engine/clock.h"
#include "../engine/evq.h"
#include "../engine/voice_bus.h"
#include "../engine/cpu2.h"
#include "../engine/engine.h"
#include "../midi/midi_route.h"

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
    CHECK("evq bounded at SC_EVQ_LEN", n == SC_EVQ_LEN && sc_evq_room(&q) == 0 && q.dropped == 1);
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
    CHECK("midi thru to other port", sc_evq_count(&r.out[SC_PORT_UART]) == 1);
    sc_midi_ingress(&r, SC_PORT_UART, 0, 0xF8, 0, 0);
    CHECK("midi thru skips source port", sc_evq_count(&r.out[SC_PORT_UART]) == 1);
    n = 0;
    while (sc_midi_send(&r, SC_PORT_USB, &e)) n++;
    CHECK("midi out room check", n == SC_EVQ_LEN && r.out[SC_PORT_USB].dropped == 1);
}

static int up, beat;
static int m_start(void *ctx) { (void)ctx; return up; }
static int m_alive(void *ctx) { (void)ctx; return beat; }

static void test_cpu2(void)
{
    sc_cpu2_ops ops = { m_start, m_alive, 0 }; sc_cpu2 c;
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
_Static_assert(SC_EVQ_COUNT == 2 + SC_PORT_COUNT, "SC_EVQ_COUNT out of date (budgets.h)");

static void test_midi_guards(void)
{
    static sc_midi_router r; sc_event e = {0};
    // all ports in, thru to all: a message must never come back out of the port it arrived on
    sc_midi_init(&r, 0x07, 0x07, 0xFFFF);
    sc_midi_ingress(&r, SC_PORT_BLE, 0, 0x95, 64, 1);
    CHECK("guard: thru skips source, reaches others",
          sc_evq_count(&r.out[SC_PORT_BLE]) == 0 && sc_evq_count(&r.out[SC_PORT_USB]) == 1 &&
          sc_evq_count(&r.out[SC_PORT_UART]) == 1);
    sc_evq_pop(&r.in, &e);
    CHECK("guard: channel split from type", e.type == SC_EV_NOTE_ON && e.chan == 5 && e.port == SC_PORT_BLE);
    // backpressure: a full out queue drops and counts, ingress to the engine is unaffected
    sc_midi_init(&r, 0x01, 0x02, 0xFFFF);
    int in = 0;
    for (unsigned i = 0; i < SC_EVQ_LEN + 3; i++) in += sc_midi_ingress(&r, SC_PORT_USB, i, 0xB0, 1, (uint8_t)i);
    CHECK("backpressure: out drops counted, note-off reserve kept",
          sc_evq_room(&r.out[SC_PORT_UART]) == SC_MIDI_NOFF_RESERVE && r.out[SC_PORT_UART].dropped == 3 + SC_MIDI_NOFF_RESERVE);
    CHECK("backpressure: in keeps its own bound", in == SC_EVQ_LEN && r.in.dropped == 3);
    CHECK("backpressure: CC refused inside reserve", !sc_midi_send(&r, SC_PORT_UART, &e));
    sc_event off = { 0, SC_EV_NOTE_OFF, 0, 0, 60, 0 }; unsigned offs = 0;
    while (sc_midi_send(&r, SC_PORT_UART, &off)) offs++;
    CHECK("backpressure: note-offs fill the reserve", offs == SC_MIDI_NOFF_RESERVE && sc_evq_room(&r.out[SC_PORT_UART]) == 0);
    CHECK("backpressure: note-off refused only when truly full", !sc_midi_send(&r, SC_PORT_UART, &off));
    for (unsigned i = 0; i <= SC_MIDI_NOFF_RESERVE; i++) sc_evq_pop(&r.out[SC_PORT_UART], &e);
    CHECK("backpressure: send resumes after drain", sc_midi_send(&r, SC_PORT_UART, &e));
    CHECK("guard: send to bad port refused", !sc_midi_send(&r, SC_PORT_COUNT, &e));
    CHECK("guard: realtime passes channel mask", (sc_midi_init(&r, 0x01, 0, 0), sc_midi_ingress(&r, SC_PORT_USB, 0, 0xF8, 0, 0)));
}

static void test_cpu2_edges(void)
{
    sc_cpu2_ops ops = { m_start, m_alive, 0 }, half = { m_start, 0, 0 }; sc_cpu2 c;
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
    sc_event on = { 2, SC_EV_NOTE_ON, 0, 0, 69, 127 };
    sc_evq_push(&q, &on);
    sc_engine_render(&e, out, SC_BLOCK * 8);
    CHECK("engine holds future event until its tick", sc_evq_count(&q) == 1 && max_step(out, SC_BLOCK * 8, 0) == 0);
    while (e.clock.tick < 2) sc_engine_render(&e, out, SC_BLOCK);
    sc_engine_render(&e, out, SC_BLOCK * 8);
    CHECK("engine plays due event", sc_evq_count(&q) == 0 && e.synth.v[0].active);
    // steal: four held notes, a fifth steals the oldest. Per sample, the stolen voice's gain must
    // move by at most one ramp step and the new note may only start from gain 0.
    for (uint8_t nt = 70; nt < 74; nt++) { sc_event o = { e.clock.tick, SC_EV_NOTE_ON, 0, 0, nt, 127 }; sc_evq_push(&q, &o); }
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
    for (uint8_t nt = 69; nt < 74; nt++) { sc_event o = { e.clock.tick, SC_EV_NOTE_OFF, 0, 0, nt, 0 }; sc_evq_push(&q, &o); }
    sc_engine_render(&e, out, SC_BLOCK * 4);
    int idle = 1; for (unsigned i = 0; i < SC_VOICES; i++) idle &= !e.synth.v[i].active && !sc_ramp_gain(&e.synth.v[i].amp);
    CHECK("engine note-offs release all voices", idle);
    CHECK("engine no CPU2 -> every block on CPU0", e.fallback_blocks > 0);
}

static void test_engine_cpu2(void)
{
    static sc_evq q; static sc_engine e; sc_cpu2_ops ops = { m_start, m_alive, 0 }; sc_cpu2 c;
    int16_t out[SC_BLOCK]; sc_evq_init(&q);
    sc_cpu2_init(&c, &ops); up = 1; beat = 1; sc_cpu2_poll(&c); sc_cpu2_poll(&c);
    sc_engine_init(&e, 44100, 12000, &q, &c, dub_buf, 4096);
    sc_event on = { 0, SC_EV_NOTE_ON, 0, 0, 60, 100 }; sc_evq_push(&q, &on);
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
    sc_event on = { 0, SC_EV_NOTE_ON, 0, 0, 60, 127 }; sc_evq_push(&q, &on);
    for (int b = 0; b < 100; b++) sc_engine_render(&e, out, SC_BLOCK);
    CHECK("engine not quiet while playing", !sc_engine_quiet(&e));
    sc_evq_push(&q, &on);
    sc_engine_panic(&e);
    int silent = 1;
    for (uint32_t t = 0; t < 2048; t += SC_BLOCK) { sc_engine_render(&e, out, SC_BLOCK); for (unsigned i = 0; i < SC_BLOCK; i++) silent &= !out[i]; }
    CHECK("panic: silent while lines empty, queue flushed", silent && !sc_evq_count(&q));
    for (int b = 0; b < 8; b++) sc_engine_render(&e, out, SC_BLOCK);
    int echo = 0; for (unsigned i = 0; i < SC_BLOCK; i++) echo |= out[i];
    CHECK("panic: lines clear, master reopened, quiet", !echo && sc_engine_quiet(&e) && sc_ramp_gain(&e.master) == SC_Q15_ONE);
}

int main(void)
{
    test_clock(); test_evq_midi(); test_cpu2(); test_bus();
    test_midi_guards(); test_cpu2_edges(); test_bus_counters();
    test_ramp_dub(); test_engine_slice(); test_engine_cpu2(); test_engine_lifecycle();
    return fails ? 1 : 0;
}
