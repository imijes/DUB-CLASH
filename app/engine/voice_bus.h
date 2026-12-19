// SPDX-License-Identifier: MPL-2.0
// Shared voice-bus contract: every source (synth, MC bank, dub send) renders int16 mono into a
// caller-owned block and the bus sums at 32 bits with one saturation point and health counters.
#ifndef SC_VOICE_BUS_H
#define SC_VOICE_BUS_H
#include <stdint.h>
#define SC_BLOCK 32u            // samples per render block
#define SC_BUS_MAX_SRC 4u

typedef void (*sc_render_fn)(void *ctx, int16_t *out, uint32_t n);   // must not allocate, log or block
typedef struct { sc_render_fn render; void *ctx; int16_t gain_q15; } sc_bus_src;

typedef struct {
    sc_bus_src src[SC_BUS_MAX_SRC];
    uint32_t nsrc;
    uint32_t clips;    // samples saturated at the bus output
    uint32_t xruns;    // blocks the driver reported late (sc_bus_note_xrun)
    int16_t  last;     // last output sample, for declick on fallback
} sc_bus;

void sc_bus_init(sc_bus *b);
int  sc_bus_add(sc_bus *b, sc_render_fn fn, void *ctx, int16_t gain_q15);   // 0 when full
void sc_bus_render(sc_bus *b, int16_t *out, uint32_t n);                    // n <= SC_BLOCK
void sc_bus_note_xrun(sc_bus *b);
#endif
