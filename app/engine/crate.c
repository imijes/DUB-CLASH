// SPDX-License-Identifier: MPL-2.0
#include "crate.h"

static uint32_t rnd(sc_crate *c)
{
    uint32_t x = c->rng; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return c->rng = x;
}

static uint32_t below(sc_crate *c, uint32_t n)   // 0..n-1 by rejection (no modulo bias; no division by a variable)
{
    uint32_t m = 1; while (m < n) m <<= 1;
    for (;;) { uint32_t r = rnd(c) & (m - 1u); if (r < n) return r; }
}

static void deal(sc_crate *c)
{
    for (uint32_t i = c->n; i > 1u; i--) {         // Fisher-Yates
        uint32_t j = below(c, i); uint8_t t = c->idx[i - 1u]; c->idx[i - 1u] = c->idx[j]; c->idx[j] = t;
    }
    if (c->n > 1u && c->idx[0] == c->last) {       // no back-to-back repeat across a reshuffle
        uint32_t j = 1u + below(c, c->n - 1u); uint8_t t = c->idx[0]; c->idx[0] = c->idx[j]; c->idx[j] = t;
    }
    c->pos = 0; c->deals++;
}

void sc_crate_seed(sc_crate *c, uint32_t seed)
{
    c->rng = seed ? seed : 0x5C1A5Bu;
    deal(c);
}

void sc_crate_fill(sc_crate *c, const sc_bank *bank, uint32_t seed)
{
    sc_sample s;
    c->n = c->pos = c->skipped = 0; c->last = SC_CRATE_NONE; c->deals = 0;
    for (uint32_t i = 0; bank && i < bank->count && i < 255u; i++)
        if (sc_bank_get(bank, i, &s) && (s.flags & SC_BANK_LOOP)) {
            if (c->n < SC_CRATE_MAX) c->idx[c->n++] = (uint8_t)i;
            else if (c->skipped < 255u) c->skipped++;
        }
    sc_crate_seed(c, seed);
}

uint8_t sc_crate_pull(sc_crate *c)
{
    if (!c->n) return SC_CRATE_NONE;
    if (c->pos >= c->n) deal(c);                   // exhausted: reshuffle
    return c->last = c->idx[c->pos++];
}

uint8_t sc_crate_slot(sc_crate *c, uint32_t k)
{
    if (!c->n) return SC_CRATE_NONE;
    return c->last = c->idx[k % c->n];
}
