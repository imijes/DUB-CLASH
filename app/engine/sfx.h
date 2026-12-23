// SPDX-License-Identifier: MPL-2.0
// One-shot sfx for tricks and combos: a preset is a short list of steps, each a tone (Hz, sine / triangle / saw on the
// shared oscillators, osc.h) or a rest, held for a time. A tone change keeps the phase (no jump) and glides the level
// over SC_RAMP_LEN; a rest, the start and the end ramp too, so nothing clicks. A re-fire starts over from the level now.
// Peak <= SC_SFX_PEAK (-17 dBFS, as the dub siren). No heap or logging; 32-bit only in the render (a step's increment
// and length are worked out once, as it starts).
#ifndef SC_SFX_H
#define SC_SFX_H
#include <stdint.h>
#include "ramp.h"
#include "osc.h"
#define SC_SFX_PEAK     4600      // -17 dBFS
#define SC_SFX_MAXSTEPS 8u
enum { SC_SFX_NONE = 0, SC_SFX_BUSY = 1, SC_SFX_COUNT };   // CC 42's value picks one (0 stops)
typedef struct { uint16_t hz, ms; uint8_t wave, lvl; } sc_sfx_step;   // hz 0: a rest; lvl: of SC_SFX_PEAK, /255
typedef struct { uint8_t n; sc_sfx_step s[SC_SFX_MAXSTEPS]; } sc_sfx_preset;
extern const sc_sfx_preset sc_sfx_presets[SC_SFX_COUNT];
typedef struct {
    uint32_t phase, inc, left, rate, per_hz;   // per_hz: 2^32 / rate (the increment of 1 Hz)
    sc_ramp  env, level;                       // level: the sfx bus (ramped); default unity
    const sc_sfx_preset *p;
    uint8_t  step, wave, stopping;
    uint32_t hits;
} sc_sfx;
void sc_sfx_init(sc_sfx *s, uint32_t rate);
void sc_sfx_fire(sc_sfx *s, uint8_t id);         // 0 or out of range: ignored
void sc_sfx_stop(sc_sfx *s);                     // out in SC_RAMP_LEN x 4
void sc_sfx_silence(sc_sfx *s);                  // panic: off at gain 0, now
void sc_sfx_set_level(sc_sfx *s, int16_t q15);
int  sc_sfx_quiet(const sc_sfx *s);
void sc_sfx_render(sc_sfx *s, int32_t *acc, uint32_t n);   // adds into acc (32-bit)
#endif
