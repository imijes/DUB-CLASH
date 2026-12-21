// SPDX-License-Identifier: MPL-2.0
#include "cpu2.h"
#include <stddef.h>

void sc_cpu2_init(sc_cpu2 *c, const sc_cpu2_ops *ops)
{
    c->misses = c->failures = 0;
    if (!ops || !ops->start || !ops->alive || !ops->run != !ops->wait) { c->state = SC_CPU2_BARRED; return; }
    c->ops = *ops;
    c->state = SC_CPU2_OFF;
}

static void miss(sc_cpu2 *c)
{
    if (++c->misses < SC_CPU2_MISS_LIMIT) return;
    c->misses = 0;
    c->state = ++c->failures >= SC_CPU2_FAIL_LIMIT ? SC_CPU2_BARRED : SC_CPU2_FALLBACK;
}

sc_cpu2_state sc_cpu2_poll(sc_cpu2 *c)
{
    switch (c->state) {
    case SC_CPU2_OFF:
    case SC_CPU2_FALLBACK:     // retry from fallback; audio keeps rendering on CPU0 meanwhile
        if (c->ops.start(c->ops.ctx)) { c->state = SC_CPU2_STARTING; c->misses = 0; }
        else miss(c);
        break;
    case SC_CPU2_STARTING:
    case SC_CPU2_RUNNING:
        if (c->ops.alive(c->ops.ctx)) { c->state = SC_CPU2_RUNNING; c->misses = 0; }
        else miss(c);
        break;
    case SC_CPU2_BARRED:
        break;
    }
    return c->state;
}
