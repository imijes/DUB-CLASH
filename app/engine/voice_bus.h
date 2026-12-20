// SPDX-License-Identifier: MPL-2.0
// Shared voice-bus contract: every source (synth, MC bank, dub send) renders int16 mono into a
// caller-owned block and the bus sums at 32 bits, then a DC blocker, an optional insert (the preamp, preamp.h), and
// one cubic soft clip (the one saturation point), with health counters and meters before and after the clip.
#ifndef SC_VOICE_BUS_H
#define SC_VOICE_BUS_H
#include <stdint.h>
#include "fx.h"
#define SC_BLOCK 32u            // samples per render block
#define SC_BUS_MAX_SRC 4u

typedef void (*sc_render_fn)(void *ctx, int16_t *out, uint32_t n);   // must not allocate, log or block
typedef struct { sc_render_fn render; void *ctx; int16_t gain_q15; } sc_bus_src;
typedef void (*sc_insert_fn)(void *ctx, int32_t *acc, uint32_t n);   // in place on the 32-bit sum; same rules

typedef struct {
    sc_bus_src src[SC_BUS_MAX_SRC];
    uint32_t nsrc;
    sc_lp1   dc;       // the output DC blocker's low-pass (fx.h sc_dc_block)
    uint32_t clips;    // samples past the soft clip's range: hard full scale (fx.h sc_softclip)
    uint32_t soft;     // samples inside the soft clip's knee (above -1.6 dBFS)
    uint32_t xruns;    // blocks the driver reported late (sc_bus_note_xrun)
    uint32_t post_clips;   // samples saturated adding after the clip (the engine's panic declick tail)
    sc_insert_fn insert; void *ictx;   // NULL: none (the sum goes to the clip as is)
    sc_meter pre, post;    // pre: the sum into the clip (after the insert); post: the engine's output (sc_bus_meter_out)
    int16_t  last;     // last output sample, for declick on fallback
} sc_bus;

void sc_bus_init(sc_bus *b);
int  sc_bus_add(sc_bus *b, sc_render_fn fn, void *ctx, int16_t gain_q15);   // 0 when full
void sc_bus_render(sc_bus *b, int16_t *out, uint32_t n);                    // n <= SC_BLOCK
void sc_bus_note_xrun(sc_bus *b);
void sc_bus_set_insert(sc_bus *b, sc_insert_fn fn, void *ctx);
void sc_bus_meter_out(sc_bus *b, const int16_t *out, uint32_t n);   // the final block (after master and tail)
#endif
