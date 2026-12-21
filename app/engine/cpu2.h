// SPDX-License-Identifier: MPL-2.0
// CPU2 (fm1_cpu1) DSP worker behind a mockable adapter. The engine only sees this state machine;
// the firmware binds ops to fm1-base's CPU1 API, host tests bind mocks.
#ifndef SC_CPU2_H
#define SC_CPU2_H
#include <stdint.h>

typedef enum { SC_CPU2_OFF, SC_CPU2_STARTING, SC_CPU2_RUNNING, SC_CPU2_FALLBACK, SC_CPU2_BARRED } sc_cpu2_state;

typedef struct {
    int (*start)(void *ctx);   // nonzero: started
    int (*alive)(void *ctx);   // nonzero: heartbeat seen since last poll (non-blocking)
    void *ctx;
    // optional, both or neither (the render's job handoff, fm1-base plat_cpu2_run / plat_cpu2_wait): run hands
    // job(arg) to CPU2 (1) or refuses (0: do it on CPU0); wait blocks until it is back (0) or reports it dropped
    // (-1: given up, cpu2_fallback; redo it on CPU0). Render-thread only; the job must not touch CPU0's buffers.
    int (*run)(void (*job)(void *arg), void *arg, void *ctx);
    int (*wait)(void *ctx);
} sc_cpu2_ops;

typedef struct {
    sc_cpu2_ops ops;
    sc_cpu2_state state;
    uint8_t misses, failures;
} sc_cpu2;

#define SC_CPU2_MISS_LIMIT 3u   // polls without heartbeat before falling back to CPU0 rendering
#define SC_CPU2_FAIL_LIMIT 2u   // fallbacks before CPU2 is barred until reboot

void          sc_cpu2_init(sc_cpu2 *c, const sc_cpu2_ops *ops);   // ops may be NULL: barred
sc_cpu2_state sc_cpu2_poll(sc_cpu2 *c);                           // call once per control tick
static inline int sc_cpu2_offloaded(const sc_cpu2 *c) { return c->state == SC_CPU2_RUNNING; }
// render: hand job(arg) to CPU2 when it runs and takes it (1), else 0 (the caller runs it on CPU0)
static inline int sc_cpu2_run(const sc_cpu2 *c, void (*job)(void *), void *arg)
{
    return c && c->state == SC_CPU2_RUNNING && c->ops.run && c->ops.run(job, arg, c->ops.ctx);
}
static inline int sc_cpu2_wait(const sc_cpu2 *c) { return c->ops.wait(c->ops.ctx); }   // after sc_cpu2_run's 1 only
#endif
