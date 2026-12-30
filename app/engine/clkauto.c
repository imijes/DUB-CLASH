// SPDX-License-Identifier: MPL-2.0
#include "clkauto.h"

void sc_clkauto_init(sc_clkauto *a) { *a = (sc_clkauto){ .clk_idle = UINT32_MAX, .note_idle = UINT32_MAX }; }

static void to_int(sc_clocksrc *s, sc_clock *c)   // leaving MIDI: the measured tempo carries on
{
    const uint32_t m = s->bpm_x100;
    sc_clocksrc_set(s, SC_CLK_INT);
    if (m) sc_clocksrc_tempo(s, c, m);
}
void sc_clkauto_set(sc_clkauto *a, sc_clocksrc *s, sc_clock *c, int on)
{
    if (!on && a->on && a->tier == SC_CLKA_MIDI) to_int(s, c);
    a->on = (uint8_t)(on != 0); a->tier = SC_CLKA_INT; a->drop = 0;
}
void sc_clkauto_onset(sc_clkauto *a, uint32_t tick)
{
    const int32_t t = (int32_t)(tick % SC_PPQN), off = t < (int32_t)SC_PPQN / 2 ? t : t - (int32_t)SC_PPQN;
    a->onset_off_x16 = (int16_t)(a->onset_off_x16 + (off * 16 - a->onset_off_x16) / 8);
    a->onsets++;
    a->onset_tick = tick;
}
static uint32_t sat_add(uint32_t v, uint32_t n) { return v > UINT32_MAX - n ? UINT32_MAX : v + n; }

void sc_clkauto_block(sc_clkauto *a, sc_clocksrc *s, sc_clock *c, sc_bpm *b, uint32_t n)
{
    const uint32_t bar = c->tick / SC_CLK_BAR_TICKS;
    a->edge = bar != a->bar; a->bar = bar;
    a->beat = (uint8_t)(c->tick / SC_PPQN % 4u); a->tick_in_beat = (uint8_t)(c->tick % SC_PPQN);
    a->clk_idle = sat_add(a->clk_idle, n); a->note_idle = sat_add(a->note_idle, n);
    if (!a->on) { a->tier = s->src == SC_CLK_INT ? SC_CLKA_INT : SC_CLKA_MIDI; return; }   // telemetry only: a hand pick
    const uint8_t h = b ? b->hold : SC_BPM_HOLD_NOSTREAM;
    const int loss = h == SC_BPM_HOLD_NOSTREAM || h == SC_BPM_HOLD_USB_OFF || h == SC_BPM_HOLD_NO_CPU2 || h == SC_BPM_HOLD_LIVE;
    const int locked = b && b->state == SC_BPM_LOCKED;
    a->drop = locked && loss ? sat_add(a->drop, n) : 0;
    if (locked && a->drop >= SC_CLKA_DROP_S * c->rate) { b->state = SC_BPM_SEARCH; b->n_hist = 0; b->h_w = 0; a->drop = 0; a->demotes++; }
    const int midi = a->clk_idle < SC_CLKA_CLK_MS * (c->rate / 1000u) && a->note_idle < SC_CLKA_NOTE_S * c->rate
                     && a->clk_port + 1u < SC_CLK_COUNT;
    const uint8_t want = b && b->state == SC_BPM_LOCKED ? SC_CLKA_AUDIO : midi ? SC_CLKA_MIDI : SC_CLKA_INT;
    if (want == a->tier && (want != SC_CLKA_MIDI || s->src == a->clk_port + 1u)) return;
    if (a->tier == SC_CLKA_MIDI && s->src != SC_CLK_INT) to_int(s, c);
    if (want == SC_CLKA_MIDI) sc_clocksrc_set(s, (uint8_t)(a->clk_port + 1u));
    a->tier = want; a->switches++;
}
