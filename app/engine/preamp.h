// SPDX-License-Identifier: MPL-2.0
// Stage A preamp: the 4-band isolator (Linkwitz-Riley 4th-order crossovers at 90 / 300 / 3000 Hz, all-pass
// compensated so the open bands sum flat) on the mixer's dry block before the sends (sc_preamp_iso_dry), and the
// stepped high-pass (sc_hpf: an 11-position dub-studio HPF, Flat + 10 corners, 18 dB/oct), one in front of each send
// (engine.c: the Space Echo's is the preamp's own, CC 25; the spring's the engine's, CC 91). Every change is ramped
// over ~10 ms (SC_PRE_RAMP); with an HPF Flat and every band open (ramps done) each returns untouched: bit-exact.
// Coefficients are for 44.1 kHz. 32-bit fixed point (fx.h), no heap, no calls out. Original work (CREDITS.md).
#ifndef SC_PREAMP_H
#define SC_PREAMP_H
#include <stdint.h>
#include "fx.h"
#include "ramp.h"

enum { SC_ISO_SUB, SC_ISO_BASS, SC_ISO_MIDS, SC_ISO_TOPS, SC_ISO_BANDS };
enum { SC_ISO_MOMENTARY, SC_ISO_LATCH, SC_ISO_SOLO };   // a band key: kill while held / toggle a kill / toggle a solo
#define SC_HPF_STEPS 11u        // 0 = Flat, then 70, 100, 150, 250, 500, 1k, 2k, 3k, 5k, 7.5k Hz
#define SC_PRE_RAMP  441u       // samples: 10 ms at 44.1 kHz (kills, solos, the HPF's wet mix)
#define SC_HPF_GLIDE 14u        // blocks of 32 (~10 ms): a corner change glides g once per block
#define SC_PRE_LIMIT ((1 << 17) - 1)   // insert input clamp (+12 dBFS; counted): keeps the Q8 states inside 2^31

// Clash channel CCs (engine.c clash_cc): 20-23 a band key (>= 64 press, < 64 release), 24 the key mode
// (0-42 MOMENTARY, 43-85 LATCH, 86-127 SOLO; a change opens every band), 25 the HPF position (v * 11 / 128, 0 Flat).
enum { SC_CC_ISO_SUB = 20, SC_CC_ISO_BASS, SC_CC_ISO_MIDS, SC_CC_ISO_TOPS, SC_CC_ISO_MODE, SC_CC_HPF };
// the bands' EQ levels (the PREAMP page's EQ LEVELS, K1..K4): CC 54-57 SUB, BASS, MIDS, TOPS; 0 off, 1 -40 dB .. 64
// 0 dB (as before, bit for bit while every band is there and none killed) .. 127 +6 dB; a kill still cuts the band
#define SC_CC_ISO_LVL 54u
#define SC_ISO_UNITY  16384     // a band's level at 0 dB (Q14)
#define SC_ISO_HUSH   2         // LSB (-84 dBFS): a silent input's tail this small is cut (no fixed-point residue rings on)
SC_AI int32_t sc_iso_db10(uint8_t v) { v &= 127u; return v >= 64u ? ((int32_t)v - 64) * 60 / 63 : ((int32_t)v - 64) * 400 / 63; }   // dB x 10 (v > 0)

typedef struct {                // a stepped HPF: one in front of each send
    sc_svf_k hk;                // its 2-pole section (k = 1), at the glide's current g
    sc_svf   hs;
    int32_t  hz, hG;            // its 1-pole state and coefficient
    int32_t  g, g_to, g_step;   // the corner's glide (Q15 g)
    uint16_t glide;             // blocks left
    sc_ramp  mix;               // dry -> high-passed
    uint8_t  step, on;          // position (0 Flat); processing (else bypassed, states clear)
} sc_hpf;
void sc_hpf_init(sc_hpf *h);
void sc_hpf_clear(sc_hpf *h);                    // snapped to rest (Flat, states clear)
void sc_hpf_set(sc_hpf *h, uint8_t step);        // 0 Flat .. SC_HPF_STEPS - 1 (ramped, the corner glides)
SC_AI uint8_t sc_hpf_step_of(uint8_t v) { return (uint8_t)((v * SC_HPF_STEPS) >> 7); }   // a CC value's position
void sc_hpf_run(sc_hpf *h, const int16_t *in, int16_t *out, uint32_t n);   // engaged only (h->on): n <= SC_BLOCK

typedef struct {
    sc_svf   iso[11];           // the crossover tree's states (preamp.c)
    sc_ramp  band[SC_ISO_BANDS];   // per-band gain (Q14: SC_ISO_UNITY 0 dB, to +6 dB)
    int16_t  lvl[SC_ISO_BANDS];    // ...each band's EQ level (Q14), the gain an open band ramps to
    sc_ramp  iso_mix;           // dry -> isolated (engaged while any band is killed)
    uint8_t  mode, held, latch, solo;   // solo: a band, or SC_ISO_BANDS for none
    uint8_t  kill;              // bands killed now (bit per band)
    uint8_t  active;            // a band killed or off 0 dB: the isolator engaged
    uint8_t  hush;              // ...silent input, its tail under SC_ISO_HUSH: states cleared, silence out exactly
    uint8_t  iso_on;            // processing (else bypassed, states clear)
    sc_hpf   hpf;               // the Space Echo send's HPF (CC 25)
    uint32_t clamps;            // insert samples clamped at SC_PRE_LIMIT
} sc_preamp;

void sc_preamp_restore(sc_preamp *p, uint8_t held, uint8_t latch, uint8_t solo, const int16_t *lvl);   // the keys and EQ as a snapshot had them (TUBBY DROP)
void sc_preamp_init(sc_preamp *p);
void sc_preamp_insert(void *ctx, int32_t *acc, uint32_t n);   // both stages (HPF, then the isolator): n <= SC_BLOCK
// The mixer (engine.c): the isolator (the band kills) on the dry block, before the sends; the HPF on the echo's send
void sc_preamp_iso_dry(sc_preamp *p, int16_t *dry, uint32_t n, uint32_t *clips);   // the isolator alone, int16 in place
void sc_preamp_band(sc_preamp *p, uint8_t band, int down);    // a band key, by the current mode
void sc_preamp_mode(sc_preamp *p, uint8_t mode);
void sc_preamp_level(sc_preamp *p, uint8_t band, uint8_t v);   // a band's EQ level (CC scale, 64 0 dB)
void sc_preamp_hpf(sc_preamp *p, uint8_t step);               // 0 Flat .. SC_HPF_STEPS - 1
void sc_preamp_reset(sc_preamp *p, int hpf);   // every band open (ramped); hpf: the HPF to Flat too (panic)
void sc_preamp_clear(sc_preamp *p);            // the output is shut (a panic's hold): states and ramps snap to rest
int  sc_preamp_cc(sc_preamp *p, uint8_t cc, uint8_t v);       // 1 when cc was the preamp's
SC_AI int sc_preamp_idle(const sc_preamp *p) { return !p->iso_on && !p->hpf.on; }
#endif
