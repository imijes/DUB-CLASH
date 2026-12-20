// SPDX-License-Identifier: MPL-2.0
#include "evq.h"
#include "fx.h"
_Static_assert((SC_EVQ_LEN & (SC_EVQ_LEN - 1)) == 0, "SC_EVQ_LEN must be a power of two");
_Static_assert((SC_EVQ_OUT_LEN & (SC_EVQ_OUT_LEN - 1)) == 0, "SC_EVQ_OUT_LEN must be a power of two");

uint32_t sc_ring_count(const sc_evq_hdr *h) { return h->head - h->tail; }

int sc_ring_push(sc_evq_hdr *h, sc_event *buf, uint32_t len, const sc_event *e)
{
    if (sc_ring_count(h) >= len) { h->dropped++; return 0; }
    buf[h->head & (len - 1u)] = *e;
    h->head++;
    return 1;
}

int sc_ring_pop(sc_evq_hdr *h, const sc_event *buf, uint32_t len, sc_event *e)
{
    if (!sc_ring_count(h)) return 0;
    *e = buf[h->tail & (len - 1u)];
    h->tail++;
    return 1;
}

void sc_evq_init(sc_evq *q) { q->h.head = q->h.tail = q->h.dropped = 0; }
uint32_t sc_evq_count(const sc_evq *q) { return sc_ring_count(&q->h); }
uint32_t sc_evq_room(const sc_evq *q) { return SC_EVQ_LEN - sc_ring_count(&q->h); }
int sc_evq_push(sc_evq *q, const sc_event *e) { return sc_ring_push(&q->h, q->buf, SC_EVQ_LEN, e); }
int sc_evq_pop(sc_evq *q, sc_event *e) { return sc_ring_pop(&q->h, q->buf, SC_EVQ_LEN, e); }
const sc_event *sc_evq_peek(const sc_evq *q) { return sc_evq_count(q) ? &q->buf[q->h.tail & (SC_EVQ_LEN - 1u)] : 0; }
void sc_evq_drop(sc_evq *q) { if (sc_evq_count(q)) q->h.tail++; }
