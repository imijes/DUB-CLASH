// SPDX-License-Identifier: MPL-2.0
#include "clocksrc.h"

#define SC_CLK_QUIET_DIV 2u   // quiet after rate / 2 samples (0.5 s) without a tick from the chosen port

void sc_clocksrc_init(sc_clocksrc *s)
{
    *s = (sc_clocksrc){0};
    s->src = SC_CLK_INT; s->running = 1;
}

void sc_clocksrc_set(sc_clocksrc *s, uint8_t src)
{
    if (src >= SC_CLK_COUNT) src = SC_CLK_COUNT - 1u;
    if (src == s->src) return;
    s->src = src; s->running = src == SC_CLK_INT; s->transport = 0;   // external: Start / Continue, or ticks alone
    s->quiet = 0; s->idle = 0; s->beat_n = 0; s->beat_samples = 0; s->bpm_x100 = 0; s->primed = 0;
}

uint32_t sc_clocksrc_block(sc_clocksrc *s, sc_clock *c, uint32_t n)
{
    if (s->src == SC_CLK_INT) return sc_clock_advance(c, n);
    s->beat_samples += n;
    if (s->idle < c->rate) s->idle += n;          // (saturates near a second: no wrap)
    if (!s->quiet && s->idle >= c->rate / SC_CLK_QUIET_DIV) { s->quiet = 1; s->lost++; s->beat_n = 0; s->primed = 0; }
    return 0;
}

int sc_clocksrc_rt(sc_clocksrc *s, sc_clock *c, uint8_t status, uint8_t port)
{
    if (s->src == SC_CLK_INT || port + 1u != s->src) { s->ignored++; return 0; }
    switch (status) {
    case 0xFA:                                     // Start: song position 0, so the next tick opens a bar
        c->tick = (c->tick + SC_CLK_BAR_TICKS - 1u) / SC_CLK_BAR_TICKS * SC_CLK_BAR_TICKS;
        s->running = 1; s->transport = 1; s->beat_n = 0; s->primed = 0; return 1;
    case 0xFB: s->running = 1; s->transport = 1; return 1;   // Continue
    case 0xFC: s->running = 0; s->transport = 1; return 1;   // Stop: the clock holds (some senders keep ticking)
    case 0xF8:
        s->idle = 0; s->quiet = 0;
        if (!s->running && s->transport) return 0;   // a sender with no transport at all: its ticks alone run it
        c->tick++; s->ticks++;
        if (s->beat_n == 0) {                      // a beat starts: tempo = 60 s / the last beat's samples (display;
            if (s->primed && s->beat_samples)      // block-quantised, so within ~1 % at 120 BPM)
                s->bpm_x100 = c->rate * 6000u / s->beat_samples;
            s->beat_samples = 0; s->primed = 1;
        }
        if (++s->beat_n >= SC_PPQN) s->beat_n = 0;
        return 1;
    default: s->ignored++; return 0;
    }
}

void sc_clocksrc_tempo(sc_clocksrc *s, sc_clock *c, uint32_t bpm_x100)
{
    if (s->src != SC_CLK_INT) { s->ignored++; return; }
    if (bpm_x100 < 2000u) bpm_x100 = 2000u;
    if (bpm_x100 > 30000u) bpm_x100 = 30000u;
    sc_clock_set_bpm(c, bpm_x100);
}
