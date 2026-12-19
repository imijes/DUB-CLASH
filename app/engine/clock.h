// SPDX-License-Identifier: MPL-2.0
// Deterministic tick clock: advances by whole sample blocks with an integer remainder, so tick
// positions depend only on (rate, bpm, samples rendered), never on wall time.
#ifndef SC_CLOCK_H
#define SC_CLOCK_H
#include <stdint.h>
#define SC_PPQN 24u   // MIDI clock resolution

typedef struct {
    uint32_t rate;      // samples per second
    uint32_t bpm_x100;  // tempo, hundredths of a BPM
    uint32_t acc;       // remainder, units of 1/(bpm_x100*PPQN) sample
    uint32_t tick;      // ticks since start
} sc_clock;

void     sc_clock_init(sc_clock *c, uint32_t rate, uint32_t bpm_x100);
void     sc_clock_set_bpm(sc_clock *c, uint32_t bpm_x100);   // keeps tick, resets phase
uint32_t sc_clock_advance(sc_clock *c, uint32_t samples);    // returns ticks crossed
#endif
