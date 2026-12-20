// SPDX-License-Identifier: MPL-2.0
#include "riddim.h"

static int16_t clamp_cut(int16_t q15) { return q15 < SC_RIDDIM_LP_MIN ? SC_RIDDIM_LP_MIN : q15; }

void sc_riddim_init(sc_riddim *r, uint32_t rate)
{
    sc_shot_init(&r->deck, rate, 0);
    sc_ramp_set(&r->pre, SC_RIDDIM_PRE_Q15); sc_ramp_set(&r->fader, 0); sc_ramp_set(&r->lp, SC_RIDDIM_LP_OPEN);
    sc_ramp_set(&r->duck, SC_Q15_ONE);
    r->cut = SC_RIDDIM_LP_OPEN; r->f = (sc_lp1){0};
    r->idx = SC_RIDDIM_NONE; r->state = SC_RID_STOP; r->starts = r->pulls = r->missing = 0;
}

void sc_riddim_silence(sc_riddim *r)
{
    sc_shot_silence(&r->deck); sc_ramp_set(&r->fader, 0); sc_ramp_set(&r->lp, r->cut); sc_ramp_set(&r->duck, SC_Q15_ONE);
    r->f = (sc_lp1){0}; r->state = SC_RID_STOP;
}

void sc_riddim_bank(sc_riddim *r, const sc_bank *bank)
{
    sc_sample x;
    sc_riddim_silence(r);
    r->deck.bank = bank; r->idx = SC_RIDDIM_NONE;
    for (uint32_t i = 0; bank && i < bank->count && i < SC_RIDDIM_NONE; i++)   // boot: a short scan
        if (sc_bank_get(bank, i, &x) && (x.flags & SC_BANK_LOOP)) { r->idx = (uint8_t)i; break; }
}

int sc_riddim_select(sc_riddim *r, uint8_t idx)
{
    sc_sample x;
    if (idx == SC_RIDDIM_NONE || !sc_bank_get(r->deck.bank, idx, &x)) return 0;
    r->idx = idx; return 1;
}

void sc_riddim_start(sc_riddim *r)
{
    sc_sample x;
    if (r->idx == SC_RIDDIM_NONE || !sc_bank_get(r->deck.bank, r->idx, &x)) { r->missing++; return; }
    if (!sc_ramp_gain(&r->fader)) sc_shot_silence(&r->deck);   // faded out: a clean start from frame 0
    sc_shot_trigger(&r->deck, r->idx, 127);                     // still sounding: a ramped steal
    sc_ramp_to(&r->fader, SC_Q15_ONE, SC_RAMP_LEN);
    sc_ramp_to(&r->lp, r->cut, SC_RIDDIM_FADE);                 // a pulled filter sweeps back open
    r->state = SC_RID_PLAY; r->starts++;
}

static void fade(sc_riddim *r, uint8_t to)
{
    if (r->state == SC_RID_STOP) return;
    if (r->state == SC_RID_PLAY || r->state == SC_RID_PULL) sc_ramp_to(&r->fader, 0, SC_RIDDIM_FADE);
    r->state = to;
}

void sc_riddim_pull(sc_riddim *r)
{
    if (r->state != SC_RID_PLAY) return;
    fade(r, SC_RID_PULL); r->pulls++;
    sc_ramp_to(&r->lp, SC_RIDDIM_LP_PULL < r->cut ? SC_RIDDIM_LP_PULL : r->cut, SC_RIDDIM_FADE);
}

void sc_riddim_stop(sc_riddim *r) { fade(r, SC_RID_FADE); }

void sc_riddim_set_pre(sc_riddim *r, int16_t q15) { sc_ramp_to(&r->pre, q15 < 0 ? 0 : q15, SC_RAMP_LEN); }

void sc_riddim_duck(sc_riddim *r, int on)
{
    int16_t g = on ? SC_RIDDIM_DUCK_Q15 : SC_Q15_ONE;
    if (r->duck.target != g) sc_ramp_to(&r->duck, g, on ? SC_RIDDIM_DUCK_IN : SC_RIDDIM_DUCK_OUT);
}

void sc_riddim_set_cut(sc_riddim *r, int16_t q15)
{
    r->cut = clamp_cut(q15);
    if (r->state != SC_RID_PULL) sc_ramp_to(&r->lp, r->cut, SC_RAMP_LEN * 4u);
}

void sc_riddim_mix(sc_riddim *r, int16_t *dry, uint32_t n, uint32_t *clips)
{
    if (sc_shot_quiet(&r->deck)) {                      // deck done (faded, or a one-shot ran out)
        if (r->state != SC_RID_PULL) r->state = SC_RID_STOP;
        if (!r->f.y) return;                              // filter settled at 0: skip the math
    }
    sc_shot_render(&r->deck, r->buf, n);                // an idle deck renders zeros: the filter rings down
    for (uint32_t i = 0; i < n; i++) {
        int16_t g = sc_ramp_next(&r->pre), c = sc_ramp_next(&r->duck);   // two continuous ramps: their min is too
        int32_t x = sc_mul_q15(sc_mul_q15(r->buf[i], g < c ? g : c), sc_ramp_next(&r->fader));
        sc_add_sat(&dry[i], sc_lp1_step(&r->f, x, sc_ramp_next(&r->lp)), clips);   // |x - y| <= 65535: fits
    }
    if (r->state != SC_RID_PLAY && sc_ramp_done(&r->fader) && !sc_shot_quiet(&r->deck))
        sc_shot_silence(&r->deck);                      // faded: the fader is at 0, no jump
}
