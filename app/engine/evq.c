// SPDX-License-Identifier: MPL-2.0
#include "evq.h"
#include "fx.h"
_Static_assert((SC_EVQ_LEN & (SC_EVQ_LEN - 1)) == 0, "SC_EVQ_LEN must be a power of two");

void sc_evq_init(sc_evq *q) { q->head = q->tail = q->dropped = 0; }
uint32_t sc_evq_count(const sc_evq *q) { return q->head - q->tail; }
uint32_t sc_evq_room(const sc_evq *q) { return SC_EVQ_LEN - sc_evq_count(q); }

int sc_evq_push(sc_evq *q, const sc_event *e)
{
    if (!sc_evq_room(q)) { q->dropped++; return 0; }
    q->buf[q->head & (SC_EVQ_LEN - 1)] = *e;
    q->head++;
    return 1;
}

int sc_evq_pop(sc_evq *q, sc_event *e)
{
    if (!sc_evq_count(q)) return 0;
    *e = q->buf[q->tail & (SC_EVQ_LEN - 1)];
    q->tail++;
    return 1;
}

const sc_event *sc_evq_peek(const sc_evq *q) { return sc_evq_count(q) ? &q->buf[q->tail & (SC_EVQ_LEN - 1)] : 0; }
void sc_evq_drop(sc_evq *q) { if (sc_evq_count(q)) q->tail++; }
