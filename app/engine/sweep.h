// SPDX-License-Identifier: MPL-2.0
// Stage B4: the sweep filter, an optional band-pass / notch on the bus after the preamp (the bus insert, before the
// soft clip). One TPT state-variable filter (fx.h sc_svf_*) in Q8: BAND-PASS k bp (unity at the centre), NOTCH
// x - k bp. Centre 200 Hz .. 5 kHz and Q 0.7 .. 4, both logarithmic over a CC's 0..127 (17-point tables, read
// linearly); a new setting glides there a block at a time (an eighth of the way each block, ~6 ms), one coefficient
// design a block. OFF by default and bit-exact while off (no work); engaging, releasing or changing between the two
// fades the wet in or out over 10 ms (441 samples). JUDGE / ABORT fade it off; a panic snaps it off. 32-bit only.
#ifndef SC_SWEEP_H
#define SC_SWEEP_H
#include <stdint.h>
#include "fx.h"
#include "ramp.h"

#define SC_SWEEP_FADE 441u      // samples: 10 ms
enum { SC_SWEEP_OFF, SC_SWEEP_BP, SC_SWEEP_NOTCH };
// One-shot channel CCs (engine.c clash_cc): 14 mode (0-42 off, 43-85 BAND-PASS, 86-127 NOTCH), 15 centre, 16 Q
enum { SC_CC_SWEEP_MODE = 14, SC_CC_SWEEP_FREQ = 15, SC_CC_SWEEP_Q = 16 };

typedef struct {
    sc_svf_k k;                 // the design now
    sc_svf   s;
    sc_ramp  mix;               // Q15 wet, per sample
    int32_t  g, kq, g_to, kq_to;   // tan(pi f / fs) and 1 / Q (Q15): now and where they glide
    uint8_t  mode, pend, on, freq, q;   // pend: the mode after a fade out (SC_SWEEP_OFF: off)
} sc_sweep;

void sc_sweep_init(sc_sweep *w);
void sc_sweep_set_mode(sc_sweep *w, uint8_t mode);
void sc_sweep_set_freq(sc_sweep *w, uint8_t v);    // 0 (200 Hz) .. 127 (5 kHz)
void sc_sweep_set_q(sc_sweep *w, uint8_t v);       // 0 (0.7) .. 127 (4)
void sc_sweep_panic(sc_sweep *w);                  // off now (the master is shut)
int  sc_sweep_cc(sc_sweep *w, uint8_t cc, uint8_t v);
void sc_sweep_process(sc_sweep *w, int32_t *acc, uint32_t n);   // in place on the bus sum (after the preamp)
SC_AI int sc_sweep_idle(const sc_sweep *w) { return !w->on; }
SC_AI uint8_t sc_sweep_target(const sc_sweep *w) { return w->on ? w->pend : SC_SWEEP_OFF; }   // where it is going
#endif
