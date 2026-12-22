// SPDX-License-Identifier: MPL-2.0
#include "preamp.h"
#include "hot.h"
#include "voice_bus.h"   /* SC_BLOCK */

// g = tan(pi f / 44100) in Q15. The HPF's corners: Flat (unused g), 70 Hz .. 7.5 kHz.
static const int16_t hpf_g[SC_HPF_STEPS] = { 0, 163, 233, 350, 584, 1168, 2338, 4700, 7112, 12192, 19388 };
#define SC_HPF_K 32768          // k = 1: the 2-pole half of a 3rd-order Butterworth (with the 1-pole at the same g)
// Isolator crossovers, Butterworth (k = sqrt 2) squared = Linkwitz-Riley 4: sc_svf_design(g, 46341), precomputed.
enum { X90, X300, X3K };
static const sc_svf_k xo[3] = { {210, 32472, 208, 13573}, {700, 31793, 679, 13573}, {7112, 24200, 5252, 13573} };

SC_HOT static void svf_clear(sc_svf *s, uint32_t n) { for (uint32_t i = 0; i < n; i++) s[i] = (sc_svf){0, 0}; }
static void ramp_toward(sc_ramp *r, int16_t g) { if (r->target != g) sc_ramp_to(r, g, SC_PRE_RAMP); }

static void iso_apply(sc_preamp *p)
{
    uint8_t k = p->mode == SC_ISO_MOMENTARY ? p->held : p->mode == SC_ISO_LATCH ? p->latch
              : p->solo < SC_ISO_BANDS ? (uint8_t)(0xFu & ~(1u << p->solo)) : 0u;
    p->kill = k & 0xFu;
    if (p->kill && !p->iso_on) { SC_FAR(svf_clear)(p->iso, 11); p->iso_on = 1; }   // engaged from rest: the dry mix fades out
    for (uint32_t b = 0; b < SC_ISO_BANDS; b++) ramp_toward(&p->band[b], (p->kill >> b) & 1u ? 0 : SC_Q15_ONE);
    ramp_toward(&p->iso_mix, p->kill ? SC_Q15_ONE : 0);
}

void sc_hpf_clear(sc_hpf *h)
{
    SC_FAR(svf_clear)(&h->hs, 1); sc_ramp_set(&h->mix, 0);
    h->on = 0; h->step = 0; h->glide = 0; h->hz = 0;
}
void sc_hpf_init(sc_hpf *h)
{
    h->g = h->g_to = hpf_g[1]; h->g_step = 0;
    sc_svf_design(&h->hk, h->g, SC_HPF_K); h->hG = sc_tpt1_G(h->g);
    sc_hpf_clear(h);
}

void sc_preamp_clear(sc_preamp *p)
{
    SC_FAR(svf_clear)(p->iso, 11);
    for (uint32_t b = 0; b < SC_ISO_BANDS; b++) sc_ramp_set(&p->band[b], SC_Q15_ONE);
    sc_ramp_set(&p->iso_mix, 0);
    p->held = p->latch = p->kill = 0; p->solo = SC_ISO_BANDS;
    p->iso_on = 0;
    sc_hpf_clear(&p->hpf);
}

void sc_preamp_init(sc_preamp *p)
{
    p->mode = SC_ISO_MOMENTARY; p->clamps = 0;
    sc_hpf_init(&p->hpf);
    sc_preamp_clear(p);
}

void sc_preamp_band(sc_preamp *p, uint8_t band, int down)
{
    if (band >= SC_ISO_BANDS) return;
    const uint8_t bit = (uint8_t)(1u << band);
    if (p->mode == SC_ISO_MOMENTARY) p->held = down ? p->held | bit : p->held & (uint8_t)~bit;
    else if (!down) return;                  // LATCH and SOLO act on the press
    else if (p->mode == SC_ISO_LATCH) p->latch ^= bit;
    else p->solo = p->solo == band ? SC_ISO_BANDS : band;
    iso_apply(p);
}

void sc_preamp_mode(sc_preamp *p, uint8_t mode)
{
    if (mode > SC_ISO_SOLO || mode == p->mode) return;
    p->mode = mode; p->held = p->latch = 0; p->solo = SC_ISO_BANDS;   // a new mode starts with every band open
    iso_apply(p);
}

void sc_hpf_set(sc_hpf *h, uint8_t step)
{
    if (step >= SC_HPF_STEPS) step = SC_HPF_STEPS - 1u;
    if (step == h->step) return;
    h->step = step;
    if (!step) { ramp_toward(&h->mix, 0); return; }   // Flat: the wet mix fades out at the corner it had
    h->g_to = hpf_g[step];
    if (!h->on) {                            // from rest: start at the corner, the wet mix fades in
        SC_FAR(svf_clear)(&h->hs, 1); h->hz = 0; h->on = 1;
        h->g = h->g_to; h->glide = 0;
        sc_svf_design(&h->hk, h->g, SC_HPF_K); h->hG = sc_tpt1_G(h->g);
    } else { h->g_step = (h->g_to - h->g) / (int32_t)SC_HPF_GLIDE; h->glide = SC_HPF_GLIDE; }
    ramp_toward(&h->mix, SC_Q15_ONE);
}
void sc_preamp_hpf(sc_preamp *p, uint8_t step) { sc_hpf_set(&p->hpf, step); }

void sc_preamp_reset(sc_preamp *p, int hpf)
{
    p->held = p->latch = 0; p->solo = SC_ISO_BANDS;
    iso_apply(p);
    if (hpf) sc_preamp_hpf(p, 0);
}

int sc_preamp_cc(sc_preamp *p, uint8_t cc, uint8_t v)
{
    if (cc < SC_CC_ISO_SUB || cc > SC_CC_HPF) return 0;
    if (cc <= SC_CC_ISO_TOPS) sc_preamp_band(p, (uint8_t)(cc - SC_CC_ISO_SUB), v >= 64u);
    else if (cc == SC_CC_ISO_MODE) sc_preamp_mode(p, v < 43u ? SC_ISO_MOMENTARY : v < 86u ? SC_ISO_LATCH : SC_ISO_SOLO);
    else sc_preamp_hpf(p, sc_hpf_step_of(v));
    return 1;
}

SC_HOT static int32_t iso_tick(sc_preamp *p, int32_t x)
{
    sc_svf *s = p->iso;
    int32_t bp, t, lo, hi, L, H, y;
    lo = sc_svf_tick(&xo[X300], &s[0], x, &bp); hi = sc_svf_hp(&xo[X300], x, lo, bp);   // LR4 at 300 Hz
    L = sc_svf_tick(&xo[X300], &s[1], lo, &bp);
    t = sc_svf_tick(&xo[X300], &s[2], hi, &bp); H = sc_svf_hp(&xo[X300], hi, t, bp);
    L = sc_svf_ap(&xo[X3K], &s[3], L);       // each side takes the other side's split as an all-pass: phase-matched
    H = sc_svf_ap(&xo[X90], &s[4], H);
    lo = sc_svf_tick(&xo[X90], &s[5], L, &bp); hi = sc_svf_hp(&xo[X90], L, lo, bp);    // SUB | BASS at 90 Hz
    y  = sc_mul32_q15(sc_svf_tick(&xo[X90], &s[6], lo, &bp), sc_ramp_next(&p->band[SC_ISO_SUB]));
    t = sc_svf_tick(&xo[X90], &s[7], hi, &bp);
    y += sc_mul32_q15(sc_svf_hp(&xo[X90], hi, t, bp), sc_ramp_next(&p->band[SC_ISO_BASS]));
    lo = sc_svf_tick(&xo[X3K], &s[8], H, &bp); hi = sc_svf_hp(&xo[X3K], H, lo, bp);    // MIDS | TOPS at 3 kHz
    y += sc_mul32_q15(sc_svf_tick(&xo[X3K], &s[9], lo, &bp), sc_ramp_next(&p->band[SC_ISO_MIDS]));
    t = sc_svf_tick(&xo[X3K], &s[10], hi, &bp);
    y += sc_mul32_q15(sc_svf_hp(&xo[X3K], hi, t, bp), sc_ramp_next(&p->band[SC_ISO_TOPS]));
    return x + sc_mul32_q15(y - x, sc_ramp_next(&p->iso_mix));
}

SC_HOT static int32_t hpf_tick(sc_hpf *f, int32_t x)
{
    int32_t bp, lp = sc_svf_tick(&f->hk, &f->hs, x, &bp);
    int32_t h = sc_tpt1_hp(f->hG, &f->hz, sc_svf_hp(&f->hk, x, lp, bp));   // 12 + 6 dB/oct
    return x + sc_mul32_q15(h - x, sc_ramp_next(&f->mix));
}
SC_HOT static void hpf_glide(sc_hpf *f)      // one glide step a block
{
    if (!f->glide) return;
    f->g = --f->glide ? f->g + f->g_step : f->g_to;
    sc_svf_design(&f->hk, f->g, SC_HPF_K); f->hG = sc_tpt1_G(f->g);
}
SC_HOT static void hpf_settle(sc_hpf *f)     // Flat and faded out: at rest
{
    if (!f->step && sc_ramp_done(&f->mix)) { f->on = 0; svf_clear(&f->hs, 1); f->hz = 0; f->glide = 0; }
}
SC_HOT void sc_hpf_run(sc_hpf *h, const int16_t *in, int16_t *out, uint32_t n)
{
    hpf_glide(h);
    for (uint32_t i = 0; i < n; i++) out[i] = sc_sat16((hpf_tick(h, (int32_t)in[i] * 256) + 128) >> 8);   // Q8 inside
    hpf_settle(h);
}

SC_HOT static int ramps_done(const sc_preamp *p)
{
    for (uint32_t b = 0; b < SC_ISO_BANDS; b++) if (!sc_ramp_done(&p->band[b])) return 0;
    return sc_ramp_done(&p->iso_mix);
}

// the stages asked (hpf, iso), each only while engaged; at rest each returns the block untouched (bit-exact)
static SC_HOT void stages(sc_preamp *p, int32_t *acc, uint32_t n, int hpf, int iso)
{
    hpf &= p->hpf.on; iso &= p->iso_on;
    if (!hpf && !iso) return;
    if (hpf) hpf_glide(&p->hpf);
    for (uint32_t i = 0; i < n; i++) {
        int32_t v = acc[i];
        if (v > SC_PRE_LIMIT || v < -SC_PRE_LIMIT) { p->clamps++; v = v > 0 ? SC_PRE_LIMIT : -SC_PRE_LIMIT; }
        int32_t x = v * 256;                 // Q8 inside: sub-LSB states for the low corners
        if (hpf) x = hpf_tick(&p->hpf, x);
        if (iso) x = iso_tick(p, x);
        acc[i] = (x + 128) >> 8;
    }
    if (hpf) hpf_settle(&p->hpf);
    if (iso && !p->kill && ramps_done(p)) { p->iso_on = 0; svf_clear(p->iso, 11); }
}
SC_HOT void sc_preamp_insert(void *ctx, int32_t *acc, uint32_t n) { stages(ctx, acc, n, 1, 1); }
SC_HOT void sc_preamp_iso_dry(sc_preamp *p, int16_t *dry, uint32_t n, uint32_t *clips)
{
    int32_t a[SC_BLOCK];
    if (!p->iso_on) return;                  // every band open, settled: the dry block untouched
    for (uint32_t i = 0; i < n; i++) a[i] = dry[i];
    stages(p, a, n, 0, 1);
    for (uint32_t i = 0; i < n; i++) {       // the crossovers' overshoot, saturated (counted)
        if (a[i] > 32767 || a[i] < -32768) { (*clips)++; a[i] = a[i] > 0 ? 32767 : -32768; }
        dry[i] = (int16_t)a[i];
    }
}
