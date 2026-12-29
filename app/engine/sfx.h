// SPDX-License-Identifier: MPL-2.0
// One-shot sfx for tricks, combos and callout cues: a preset is a short list of steps, each a tone (Hz, sine /
// triangle / saw on the shared oscillators, osc.h), noise, or a rest, held for a time. A step may glide its pitch
// (hz to to_hz, linear across the step) and its level (SC_SFX_FADE: from where it is to to_lvl across the step);
// otherwise a level change glides over SC_RAMP_LEN, as do a rest, the start and the end, so nothing clicks. A tone
// change keeps the phase (no jump). A preset may add a second oscillator (the same wave, ratio2/4096 of the pitch:
// a horn's octave, a slight detune), mixed with the first (mix1, mix2 of 255); a pulse wave's width is the preset's
// (duty1, duty2 of 256); and a resonant low-pass (fc Hz, its Q as q8/256; fc 0: none). A re-fire starts over from the
// level now. Peak <= SC_SFX_PEAK (-17 dBFS, as the dub siren). No heap or logging; 32-bit only (a step's increments and
// length are worked out once, as it starts).
#ifndef SC_SFX_H
#define SC_SFX_H
#include <stdint.h>
#include "adpcm.h"
#include "ramp.h"
#include "osc.h"
#define SC_SFX_PEAK     4600      // -17 dBFS
#define SC_SFX_MAXSTEPS 12u
#define SC_SFX_NOISE    3u        // a step's wave: white noise (after osc.h's SC_WAVE_SINE / _TRI / _SAW)
#define SC_SFX_PULSE    4u        // ...a pulse (two band-limited saws a width apart: the preset's duty1, duty2)
#define SC_SFX_FADE     1u        // a step's flag: its level glides to to_lvl across the whole step
enum { SC_SFX_NONE = 0, SC_SFX_BUSY = 1, SC_SFX_AIRHORN = 2, SC_SFX_RICOCHET = 3, SC_SFX_SLAM = 4, SC_SFX_BLIP = 5, SC_SFX_GO = 6, SC_SFX_STAMP = 7, SC_SFX_JUMP = 8, SC_SFX_COUNT };   // CC 42's value picks one (0 stops)
typedef struct { uint16_t hz, to_hz, ms; uint8_t wave, lvl, to_lvl, flags; } sc_sfx_step;   // hz 0: a rest; to_hz 0: held;
                                           // lvl (or with SC_SFX_FADE, to_lvl): of SC_SFX_PEAK, /255
typedef struct { uint8_t n, mix1, mix2, duty1, duty2; uint16_t ratio2, fc, q8; sc_sfx_step s[SC_SFX_MAXSTEPS]; } sc_sfx_preset;
                                           // ratio2 0: one oscillator
extern const sc_sfx_preset sc_sfx_presets[SC_SFX_COUNT];
typedef struct {
    uint32_t phase, inc, left, rate, per_hz;   // per_hz: 2^32 / rate (the increment of 1 Hz)
    int32_t  dinc;                             // the pitch glide: inc's change a sample
    uint32_t phase2, noise;                    // the second oscillator's phase; the noise's state
    int32_t  lp, bp, f14, d14;                 // the low-pass (state-variable): its states; 2 pi fc / rate and 1/Q, Q14
    sc_ramp  env, level;                       // level: the sfx bus (ramped); default unity
    const sc_sfx_preset *p;
    uint8_t  step, wave, stopping;
    uint32_t hits;
    // the one-shot sample voice (sc_sfx_sample: the pull-up's backspin, the bong), beside the synth: 8-bit PCM or 4-bit
    // IMA ADPCM (adpcm.h; decoded as it plays, forward only) read from flash, linear interpolation, 16.16 position; its
    // own ramp (stop: faded); none: smp 0
    const void *smp;
    uint32_t spos, sinc, slen;           // position and step (16.16), length (samples)
    sc_adpcm sdec;                       // ADPCM: the decoder; the two samples either side of the position (sdk: sb's)
    int32_t  sa, sb;
    uint32_t sdk;
    uint8_t  sfmt;                       // 0 8-bit PCM, 1 ADPCM
    sc_ramp  senv;
    uint8_t  sstop;
    uint32_t shots;
} sc_sfx;
void sc_sfx_init(sc_sfx *s, uint32_t rate);
void sc_sfx_fire(sc_sfx *s, uint8_t id);         // 0 or out of range: ignored
void sc_sfx_stop(sc_sfx *s);                     // out in SC_RAMP_LEN x 4
void sc_sfx_silence(sc_sfx *s);                  // panic: off at gain 0, now
void sc_sfx_set_level(sc_sfx *s, int16_t q15);
int  sc_sfx_quiet(const sc_sfx *s);
void sc_sfx_sample(sc_sfx *s, const int8_t *pcm, uint32_t len, uint32_t hz);   // a sample one-shot, from its start
void sc_sfx_sample_adpcm(sc_sfx *s, const uint8_t *z, uint32_t len, uint32_t hz);   // ...4-bit IMA ADPCM (len: samples)
void sc_sfx_render(sc_sfx *s, int32_t *acc, uint32_t n);   // adds into acc (32-bit): the synth, then the sample
#endif
