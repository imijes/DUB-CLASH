// SPDX-License-Identifier: MPL-2.0
#include "engine.h"

static void src_dry(void *ctx, int16_t *o, uint32_t n) { const int16_t *d = ((sc_engine *)ctx)->dry; for (uint32_t i = 0; i < n; i++) o[i] = d[i]; }
static void src_dub(void *ctx, int16_t *o, uint32_t n) { sc_engine *e = ctx; sc_dub_process(&e->dub, e->dry, o, n); }

int sc_engine_init(sc_engine *e, uint32_t rate, uint32_t bpm_x100, sc_evq *in, const sc_cpu2 *cpu2,
                   int16_t *dub_buf, uint32_t dub_len)
{
    if (!in || !sc_dub_init(&e->dub, dub_buf, dub_len, SC_DUB_SEND_BYTES)) return 0;
    sc_clock_init(&e->clock, rate, bpm_x100);
    sc_synth_init(&e->synth, rate);
    sc_bus_init(&e->bus);
    sc_bus_add(&e->bus, src_dry, e, SC_Q15_ONE);
    sc_bus_add(&e->bus, src_dub, e, SC_DUB_RETURN_Q15);
    sc_ramp_set(&e->master, SC_Q15_ONE);
    e->in = in; e->cpu2 = cpu2; e->fallback_blocks = 0;
    return 1;
}

void sc_engine_mute(sc_engine *e, int mute) { sc_ramp_to(&e->master, mute ? 0 : SC_Q15_ONE, SC_RAMP_LEN); }
void sc_engine_dub_send(sc_engine *e, int16_t q15) { sc_dub_set_send(&e->dub, q15); }

void sc_engine_render(sc_engine *e, int16_t *out, uint32_t n)
{
    while (n) {
        uint32_t k = n < SC_BLOCK ? n : SC_BLOCK;
        sc_clock_advance(&e->clock, k);
        const sc_event *ev;
        while ((ev = sc_evq_peek(e->in)) && (int32_t)(ev->tick - e->clock.tick) <= 0) {   // due events only
            sc_synth_event(&e->synth, ev);
            sc_evq_drop(e->in);
        }
        if (!e->cpu2 || !sc_cpu2_offloaded(e->cpu2)) e->fallback_blocks++;
        sc_synth_render(&e->synth, e->dry, k);   // CPU2 offload not wired yet: always rendered here
        sc_bus_render(&e->bus, out, k);
        sc_ramp_apply(&e->master, out, k);
        out += k; n -= k;
    }
}
