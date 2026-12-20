// SPDX-License-Identifier: MPL-2.0
#include "btin_feed.h"

void sc_btin_feed_init(sc_btin_feed *f, sc_btin *ring, const sc_cpu2 *cpu2, sc_btin_pull pull, void *ctx)
{
    f->ring = ring; f->cpu2 = cpu2; f->pull = pull; f->ctx = ctx;
    f->owner = SC_BTIN_CPU0; f->frames = f->handoffs = 0;
}

sc_btin_core sc_btin_feed_owner(const sc_btin_feed *f)
{
    return (f->cpu2 && sc_cpu2_offloaded(f->cpu2)) ? SC_BTIN_CPU2 : SC_BTIN_CPU0;
}

uint32_t sc_btin_feed_poll(sc_btin_feed *f, sc_btin_core core)
{
    int16_t lr[2u * SC_BTIN_FEED_CHUNK];
    uint32_t got = 0, room, n;
    sc_btin_core own = sc_btin_feed_owner(f);
    if (core != own || !f->ring || !f->pull) return 0;
    if (own != f->owner) { f->owner = (uint8_t)own; f->handoffs++; }
    while ((room = f->ring->mask + 1u - sc_btin_avail(f->ring)) != 0u) {   // bounded: at most the ring per poll
        uint32_t want = room < SC_BTIN_FEED_CHUNK ? room : SC_BTIN_FEED_CHUNK;
        n = f->pull(f->ctx, lr, want);
        if (n > want) n = want;                       // a source that overreaches is clamped, never trusted
        if (!n) break;
        got += sc_btin_write(f->ring, lr, n);
        if (n < want) break;                          // the source is drained for now
    }
    f->frames += got;
    return got;
}

void sc_btin_tone_pace(sc_btin_tone *t, uint32_t frames) { t->budget += frames; }

uint32_t sc_btin_tone_pull(void *ctx, int16_t *lr, uint32_t max)
{
    sc_btin_tone *t = (sc_btin_tone *)ctx;
    uint32_t n = max < t->budget ? max : t->budget, i;
    for (i = 0; i < n; i++) {
        uint32_t p = t->phase;                        // 0..99: triangle -amp .. +amp, 32-bit math
        int32_t tri = p < 50u ? (int32_t)p * 4 - 100 : 300 - (int32_t)p * 4;   // -100 .. +100
        int16_t v = (int16_t)(tri * t->amp / 100);
        lr[2u * i] = v; lr[2u * i + 1u] = (int16_t)(v / 2);
        t->phase = p + 1u == 100u ? 0u : p + 1u;
    }
    t->budget -= n;
    return n;
}
