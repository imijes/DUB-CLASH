// SPDX-License-Identifier: MPL-2.0
// The engine clock's source. INT (the default): the deterministic sample clock (clock.h). Or MIDI clock from ONE
// chosen port (USB, TRS or BLE): each F8 there is one engine tick (MIDI's 24 PPQN = SC_PPQN), Start / Continue /
// Stop followed (Stop holds the clock; Start also lands on a bar line). A port that never sends transport: its
// ticks alone run the clock. Clock and transport from any other port are
// counted and ignored (source-port filtering). A chosen port that goes quiet holds the clock where it is (counted
// once as lost); the engine never switches source by itself.
// The seam for a later tempo source (BPM from audio in, BT / USB): sc_clocksrc_tempo, posted to the engine as
// SC_EV_TEMPO, sets the internal clock's tempo. v1 posts it only from tests. Audio thread only; no heap, no log.
#ifndef SC_CLOCKSRC_H
#define SC_CLOCKSRC_H
#include <stdint.h>
#include "clock.h"
enum { SC_CLK_INT = 0, SC_CLK_USB, SC_CLK_UART, SC_CLK_BLE, SC_CLK_COUNT };   // external: SC_PORT_* + 1
#define SC_CLK_BAR_TICKS (4u * SC_PPQN)   // 4/4: Start lands the clock on the next multiple of this
typedef struct {
    uint8_t  src;                 // SC_CLK_*
    uint8_t  running;             // external transport running (Start / Continue); INT: always 1
    uint8_t  quiet;               // the chosen port has gone quiet (counted once in lost)
    uint8_t  beat_n;              // ticks into the current beat (the tempo readout)
    uint8_t  transport;           // the chosen port has sent Start / Continue / Stop (then Stop holds the clock)
    uint8_t  primed;              // a beat start seen since Start / a quiet spell: the next one measures
    uint32_t idle;                // samples since the chosen port's last tick
    uint32_t ticks, ignored, lost;   // ticks taken; clock / transport from other ports; quiet spells
    uint32_t beat_samples;        // samples counted since the beat's first tick
    uint32_t bpm_x100;            // the external tempo, measured once a beat (0: not yet); for display only
} sc_clocksrc;

void sc_clocksrc_init(sc_clocksrc *s);                       // INT
void sc_clocksrc_set(sc_clocksrc *s, uint8_t src);           // clamped; a change stops the external transport
// One block of n samples: advances an INT clock (returns ticks crossed); an external one only counts the idle time
uint32_t sc_clocksrc_block(sc_clocksrc *s, sc_clock *c, uint32_t n);
// A realtime message (0xF8 / 0xFA / 0xFB / 0xFC) from port (SC_PORT_*): 1 if it moved the clock or the transport
int  sc_clocksrc_rt(sc_clocksrc *s, sc_clock *c, uint8_t status, uint8_t port);
// The tempo seam: INT only (an external source keeps its own tempo); bpm_x100 clamped 2000..30000
void sc_clocksrc_tempo(sc_clocksrc *s, sc_clock *c, uint32_t bpm_x100);
// CC 117 (one-shot track's channel): 0..31 INT, 32..63 USB, 64..95 TRS, 96..127 BLE
static inline uint8_t sc_clocksrc_cc(uint8_t v) { return (uint8_t)(v >> 5); }
#define SC_CC_CLOCK_SRC 117
#endif
