// SPDX-License-Identifier: MPL-2.0
#include "sweep.h"
#include "hot.h"

// tan(pi f / 44100) for f = 200 x 25^(i / 16), and 1 / Q for Q = 0.7 x (4 / 0.7)^(i / 16), i = 0..16 (Q15)
static const int16_t G_TAB[17] = { 467, 571, 698, 854, 1044, 1277, 1562, 1911, 2338, 2862, 3504, 4293, 5264, 6465,
                                   7956, 9824, 12192 };
static const uint16_t K_TAB[17] = { 46811, 41980, 37647, 33761, 30277, 27152, 24350, 21836, 19583, 17561, 15749, 14123,
                                    12666, 11358, 10186, 9135, 8192 };
#define SWEEP_LIMIT ((1 << 17) - 1)   // the input clamp (+12 dBFS, as the preamp's): Q8 states inside 2^31

static int32_t tab(const int16_t *t16, const uint16_t *tu, uint8_t v)
{
    const uint32_t x = (uint32_t)(v & 127u) * 16u * 256u / 127u, i = x >> 8, f = x & 255u;
    const int32_t a = t16 ? t16[i] : tu[i], b = i < 16u ? (t16 ? t16[i + 1] : tu[i + 1]) : a;
    return a + (((b - a) * (int32_t)f) >> 8);
}

void sc_sweep_init(sc_sweep *w)
{
    w->mode = w->pend = SC_SWEEP_OFF; w->on = 0; w->freq = 64u; w->q = 64u;
    w->g = w->g_to = tab(G_TAB, 0, w->freq); w->kq = w->kq_to = tab(0, K_TAB, w->q);
    sc_svf_design(&w->k, w->g, w->kq); w->s = (sc_svf){0, 0};
    sc_ramp_set(&w->mix, 0);
}
void sc_sweep_set_freq(sc_sweep *w, uint8_t v) { w->freq = v & 127u; w->g_to = tab(G_TAB, 0, w->freq); }
void sc_sweep_set_q(sc_sweep *w, uint8_t v) { w->q = v & 127u; w->kq_to = tab(0, K_TAB, w->q); }

void sc_sweep_set_mode(sc_sweep *w, uint8_t mode)
{
    if (mode > SC_SWEEP_NOTCH || mode == sc_sweep_target(w)) return;
    if (!w->on) {                              // engaged from rest: a clear filter at the setting, the wet fades in
        w->on = 1; w->mode = w->pend = mode; w->s = (sc_svf){0, 0};
        w->g = w->g_to; w->kq = w->kq_to; sc_svf_design(&w->k, w->g, w->kq);
        sc_ramp_to(&w->mix, SC_Q15_ONE, SC_SWEEP_FADE);
        return;
    }
    w->pend = mode;
    if (mode == w->mode) sc_ramp_to(&w->mix, SC_Q15_ONE, SC_SWEEP_FADE);   // back to the mode it was fading out of
    else sc_ramp_to(&w->mix, 0, SC_SWEEP_FADE);                            // off or the other mode: fade out first
}

void sc_sweep_panic(sc_sweep *w) { w->on = 0; w->mode = w->pend = SC_SWEEP_OFF; sc_ramp_set(&w->mix, 0); w->s = (sc_svf){0, 0}; }

int sc_sweep_cc(sc_sweep *w, uint8_t cc, uint8_t v)
{
    if (cc == SC_CC_SWEEP_MODE) sc_sweep_set_mode(w, v < 43u ? SC_SWEEP_OFF : v < 86u ? SC_SWEEP_BP : SC_SWEEP_NOTCH);
    else if (cc == SC_CC_SWEEP_FREQ) sc_sweep_set_freq(w, v);
    else if (cc == SC_CC_SWEEP_Q) sc_sweep_set_q(w, v);
    else return 0;
    return 1;
}

SC_HOT void sc_sweep_process(sc_sweep *w, int32_t *acc, uint32_t n)
{
    if (!w->on) return;                        // off: bit-exact, no work
    if (w->g != w->g_to || w->kq != w->kq_to) {   // the glide: an eighth of the way a block, landing exactly
        int32_t dg = (w->g_to - w->g) / 8, dk = (w->kq_to - w->kq) / 8;
        w->g = dg ? w->g + dg : w->g_to; w->kq = dk ? w->kq + dk : w->kq_to;
        sc_svf_design(&w->k, w->g, w->kq);
    }
    const int notch = w->mode == SC_SWEEP_NOTCH;
    if (sc_ramp_done(&w->mix) && w->mix.target == SC_Q15_ONE) {   // fully wet (the usual case): no mix multiply
        for (uint32_t i = 0; i < n; i++) {
            const int32_t x = sc_clamp32(acc[i], -SWEEP_LIMIT, SWEEP_LIMIT) * 256;
            int32_t bp;
            (void)sc_svf_tick(&w->k, &w->s, x, &bp);
            const int32_t kbp = sc_svf_kv(&w->k, bp);
            acc[i] = ((notch ? x - kbp : kbp) + 128) >> 8;
        }
        return;
    }
    for (uint32_t i = 0; i < n; i++) {
        const int32_t x = sc_clamp32(acc[i], -SWEEP_LIMIT, SWEEP_LIMIT) * 256;
        int32_t bp;
        (void)sc_svf_tick(&w->k, &w->s, x, &bp);
        const int32_t kbp = sc_svf_kv(&w->k, bp), y = notch ? x - kbp : kbp;
        acc[i] = (x + sc_mul32_q15(y - x, sc_ramp_next(&w->mix)) + 128) >> 8;
    }
    if (sc_ramp_done(&w->mix) && !w->mix.target) {   // faded out: off, or on in the other mode
        if (w->pend == SC_SWEEP_OFF) { w->on = 0; w->mode = SC_SWEEP_OFF; w->s = (sc_svf){0, 0}; }
        else { w->mode = w->pend; sc_ramp_to(&w->mix, SC_Q15_ONE, SC_SWEEP_FADE); }
    }
}
