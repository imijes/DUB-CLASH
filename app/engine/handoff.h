// SPDX-License-Identifier: MPL-2.0
// Clash mode v2, turn handoff: when the engine may ask the Bluetooth source for its next track (AVRCP NEXT). The
// local crate pulls a riddim at every chained volley boundary (engine.c clash_cues); with the stream as the tune the
// same boundary asks for NEXT instead, and only there, or on an explicit re-pull between volleys. Never mid-volley,
// in a reload (pull-up), or while a fallback / hand-back fade is running.
// Sources by priority: USB audio in, then the Bluetooth stream, then the local synth / bank (SC_SRC_SYNTH). NEXT only
// ever goes to the Bluetooth source. Audio thread: counters only; the main loop sends one NEXT for each change of req
// (coalesced), through the AVRCP queue's room check. No heap, logging, waits or store writes.
#ifndef SC_HANDOFF_H
#define SC_HANDOFF_H
#include <stdint.h>
enum { SC_SRC_SYNTH, SC_SRC_BT, SC_SRC_USB };
// gate verdicts: OK, or why a NEXT was held back (counted per reason)
// LIVE: a DAW is playing in (midi_route.h live passthrough): no NEXT / BACK / REWIND under it (engine.c gate)
enum { SC_HO_OK, SC_HO_NOT_BT, SC_HO_MIDVOLLEY, SC_HO_RELOAD, SC_HO_FADE, SC_HO_LIVE, SC_HO_NREASONS };
typedef struct {
    volatile uint32_t req;               // NEXT requests (free running; audio thread writes, main loop reads)
    uint32_t repulls;                    // of those, explicit re-pulls
    uint32_t held[SC_HO_NREASONS];       // requests held back, by verdict ([SC_HO_OK] unused)
    uint8_t  why;                        // the last verdict
} sc_handoff;

static inline uint8_t sc_src_pick(int usb_ok, int bt_ok) { return usb_ok ? SC_SRC_USB : bt_ok ? SC_SRC_BT : SC_SRC_SYNTH; }
// reload first (a pull-up is never a handoff), then a running fade, then the boundary itself, then the source
static inline uint8_t sc_handoff_gate(int reload, int fading, int boundary, uint8_t src)
{
    return reload ? SC_HO_RELOAD : fading ? SC_HO_FADE : !boundary ? SC_HO_MIDVOLLEY : src != SC_SRC_BT ? SC_HO_NOT_BT : SC_HO_OK;
}
static inline int sc_handoff_try(sc_handoff *h, uint8_t why, int repull)
{
    h->why = why;
    if (why != SC_HO_OK) { h->held[why]++; return 0; }
    h->repulls += (uint32_t)(repull != 0);
    h->req = h->req + 1u;                // one 32-bit store publishes
    return 1;
}
#endif
