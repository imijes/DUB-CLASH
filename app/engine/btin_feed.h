// SPDX-License-Identifier: MPL-2.0
// The Bluetooth audio-in writer: btin.h's one writer, CPU2/CPU0 aware. A decoded-PCM source (the platform's SBC
// decoder, or the host simulator's tone below) is pulled by whichever core owns the decode now: CPU2 while sc_cpu2
// is RUNNING, CPU0's main loop on OFF / STARTING / FALLBACK / BARRED (the deterministic fallback: same frames, more
// CPU0). Pulls only what the ring has room for, so the feeder itself never overruns (the source keeps the rest).
// Handoff rules (one writer at a time): sc_cpu2_poll and the CPU0 feed run on the same thread (app_frame), so the
// state never changes inside a CPU0 write; on FALLBACK the platform stops CPU2's decode job before CPU0 takes over.
// No heap, logging, waits or store writes; the chunk buffer is on the caller's stack (SC_BTIN_FEED_CHUNK frames).
#ifndef SC_BTIN_FEED_H
#define SC_BTIN_FEED_H
#include <stdint.h>
#include "btin.h"
#include "cpu2.h"
#define SC_BTIN_FEED_CHUNK 128u     // stereo frames per pull: one SBC frame (16 blocks x 8 subbands), 512 B stack
typedef uint32_t (*sc_btin_pull)(void *ctx, int16_t *lr, uint32_t max);   // up to max stereo frames; returns frames
typedef enum { SC_BTIN_CPU0, SC_BTIN_CPU2 } sc_btin_core;
typedef struct {
    sc_btin *ring;
    const sc_cpu2 *cpu2;            // NULL: CPU0 always
    sc_btin_pull pull; void *ctx;   // pull NULL: nothing fed (detached source)
    uint8_t owner;                  // sc_btin_core that fed last
    uint32_t frames, handoffs;      // frames written; owner changes
} sc_btin_feed;

void     sc_btin_feed_init(sc_btin_feed *f, sc_btin *ring, const sc_cpu2 *cpu2, sc_btin_pull pull, void *ctx);
sc_btin_core sc_btin_feed_owner(const sc_btin_feed *f);                 // who should feed now
uint32_t sc_btin_feed_poll(sc_btin_feed *f, sc_btin_core core);         // from that core's loop: 0 if not the owner

// A deterministic test source (host simulator, tests): a triangle, period 100 frames (441 Hz at 44.1 kHz), L at amp,
// R at amp / 2; frames are released by sc_btin_tone_pace (a stream's real-time rate), never more.
typedef struct { int16_t amp; uint32_t phase, budget; } sc_btin_tone;
void     sc_btin_tone_pace(sc_btin_tone *t, uint32_t frames);           // frames the "radio" has delivered
uint32_t sc_btin_tone_pull(void *ctx, int16_t *lr, uint32_t max);       // an sc_btin_pull
#endif
