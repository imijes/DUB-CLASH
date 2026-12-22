// SPDX-License-Identifier: MPL-2.0
// The crate: Clash mode's riddim pulls. The bank's loop entries (SC_BANK_LOOP), dealt in a shuffled order with no
// repeat until every one has been pulled; then reshuffled, never opening with the riddim that closed the last deal
// (when there are two or more). xorshift32 from a seed: the same seed and pulls give the same order (host tests).
// Audio thread (the engine's clash cues) or before the audio starts; no heap, no log.
#ifndef SC_CRATE_H
#define SC_CRATE_H
#include <stdint.h>
#include "bank.h"
#define SC_CRATE_MAX 64u            // loop entries the crate holds (more: the first 64; counted in skipped)
#define SC_CRATE_NONE 0xFFu
typedef struct {
    uint8_t  idx[SC_CRATE_MAX];     // the bank indices, in deal order
    uint8_t  n, pos;                // how many; the next to pull
    uint8_t  last;                  // the last pulled (SC_CRATE_NONE: none yet)
    uint8_t  skipped;               // loop entries past SC_CRATE_MAX
    uint32_t rng;                   // xorshift32 state (never 0)
    uint32_t deals;                 // shuffles dealt
} sc_crate;

void    sc_crate_fill(sc_crate *c, const sc_bank *bank, uint32_t seed);   // the bank's loops, shuffled
void    sc_crate_seed(sc_crate *c, uint32_t seed);   // reshuffle now from seed (the order restarts)
uint8_t sc_crate_pull(sc_crate *c);                  // the next riddim; SC_CRATE_NONE when the crate is empty
// Clash mode round lock: round k (from 0) plays deal slot k, wrapping past n; SC_CRATE_NONE when empty (the caller
// keeps its riddim). Both sides of a round share it. Sets last (the next reshuffle avoids it); pos unchanged.
uint8_t sc_crate_slot(sc_crate *c, uint32_t k);
static inline uint8_t sc_crate_left(const sc_crate *c) { return (uint8_t)(c->n - c->pos); }
#endif
