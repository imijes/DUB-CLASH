// SPDX-License-Identifier: MPL-2.0
#include "btin.h"
#include "fx.h"
#include "scrub.h"
// compiler barrier: frames are copied before the index that publishes them. No __atomic: pi32v2 lowers it to
// libcalls the firmware does not link; the ring is single-core (stream task / audio interrupt), as evq.h
#define SC_BTIN_BARRIER() __asm__ volatile("" ::: "memory")

int sc_btin_init(sc_btin *b, int16_t *buf, uint32_t frames)
{
    if (!buf || frames < 2u || !sc_is_pow2(frames)) return 0;
    b->buf = buf; b->mask = frames - 1u; b->wr = b->rd = 0; b->overruns = b->underruns = b->hush = 0;
    sc_ramp_set(&b->gain, SC_BTIN_Q15); sc_ramp_set(&b->duck, SC_Q15_ONE); sc_ramp_set(&b->fade, 0);
    b->last = 0; b->starved = 1; b->prefill = frames / 2u;    // nothing yet: silent, the first frames fade in
    sc_asrc_init(&b->src, frames / 2u, frames / 4u);          // fill target half the ring, full trim a quarter off
    sc_vcancel_init(&b->vc);                                  // B6: off
    return 1;
}

uint32_t sc_btin_avail(const sc_btin *b) { return b->wr - b->rd; }

uint32_t sc_btin_write(sc_btin *b, const int16_t *lr, uint32_t n)
{
    uint32_t w = b->wr, room = b->mask + 1u - (w - b->rd), i;
    if (n > room) { b->overruns += n - room; n = room; }
    for (i = 0; i < n; i++, w++) { uint32_t j = (w & b->mask) * 2u; b->buf[j] = lr[2u * i]; b->buf[j + 1u] = lr[2u * i + 1u]; }
    SC_BTIN_BARRIER(); b->wr = w;                     // the frames are in before the reader sees them
    return n;
}

void sc_btin_duck(sc_btin *b, int on)
{
    const int16_t g = on == SC_BTIN_HOLD ? 0 : on == SC_BTIN_SCRUB ? SC_SCRUB_DUCK_Q15 : SC_Q15_ONE;
    if (b->duck.target != g)                          // down fast into a scrub, a drop faded out, back up slowly
        sc_ramp_to(&b->duck, g, g == 0 || g > b->duck.target ? SC_BTIN_HOLD_LEN : SC_BTIN_DUCK_IN);
}

void sc_btin_rate(sc_btin *b, uint32_t hz)   // writer side, the reader excluded (its IRQ off): a stream (re)configured
{
    b->src.base = hz == 48000u ? SC_ASRC_48K : 0u;
}

void sc_btin_panic(sc_btin *b)
{
    sc_ramp_to(&b->gain, 0, SC_RAMP_LEN);
    sc_ramp_set(&b->duck, SC_Q15_ONE);
    b->rd = b->wr;                                    // buffered audio goes (rd: the reader's own index)
}

_Static_assert(SC_SCRUB_DUCK_Q15 > 0 && SC_SCRUB_DUCK_Q15 < SC_Q15_ONE, "the scrub duck: down, not off");

void sc_btin_open(sc_btin *b) { sc_ramp_to(&b->gain, SC_BTIN_Q15, SC_RAMP_LEN); }

static int16_t fold(sc_btin *b, uint32_t r)            // mono fold, 32-bit, saturated; B6's cancel in it (off: (L + R) >> 1)
{
    uint32_t j = (r & b->mask) * 2u;
    return sc_sat16(sc_vcancel_fold(&b->vc, (int32_t)b->buf[j] * 256, (int32_t)b->buf[j + 1u] * 256) >> 8);
}

void sc_btin_mix(sc_btin *b, int16_t *dry, uint32_t n, uint32_t *clips)
{
    uint32_t r = b->rd, avail = b->wr - r;
    SC_BTIN_BARRIER();                                // the index before the frames it covers
    if (b->starved && avail < b->prefill) avail = 0;  // starved: wait for the cushion before resuming
    if (!avail && sc_btin_quiet(b)) { b->hush = b->hush + n < b->hush ? 0xFFFFFFFFu : b->hush + n; return; }   // faded out: skip the math
    if (!b->starved) sc_asrc_servo(&b->src, avail);  // the fill at block start: drift trim (low-pass, per block)
    int16_t pk = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (b->starved) {
            if (avail) {                              // resume: history primed with the first frame (no edge), fade in
                sc_asrc_prime(&b->src, fold(b, r)); r++; avail--;
                b->last = sc_asrc_out(&b->src);
                b->starved = 0; sc_ramp_to(&b->fade, SC_Q15_ONE, SC_BTIN_FADE);
            }
        } else {
            uint32_t frac, need = sc_asrc_need(&b->src, &frac);   // 0, 1 or 2 frames: 1 + trim on average
            if (need <= avail) {
                for (; need; need--, r++, avail--) sc_asrc_push(&b->src, fold(b, r));
                b->src.frac = frac; b->last = sc_asrc_out(&b->src);
            } else {
                b->starved = 1; b->underruns++;
                sc_ramp_to(&b->fade, 0, SC_BTIN_FADE);    // hold the last sample, fade it out: no click
            }
        }
        const int16_t a = b->last < 0 ? (int16_t)-(b->last + 1) : b->last; if (a > pk) pk = a;
        int16_t g = sc_ramp_next(&b->gain), c = sc_ramp_next(&b->duck);
        sc_add_sat(&dry[i], sc_mul_q15(sc_mul_q15(b->last, sc_ramp_next(&b->fade)), g < c ? g : c), clips);
    }
    b->hush = pk >= SC_BTIN_HUSH_LSB ? 0 : b->hush + n < b->hush ? 0xFFFFFFFFu : b->hush + n;
    SC_BTIN_BARRIER(); b->rd = r;                     // the frames are read before the writer reuses them
}
