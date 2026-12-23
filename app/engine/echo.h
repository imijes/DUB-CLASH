// SPDX-License-Identifier: MPL-2.0
// Stage B1: the Space Echo on the echo send: Bass Something 2's Space Something 201 (bs2_se.c, MPL-2.0, ported 1:1;
// CREDITS.md), a Roland RE-201's tape. One loop of int16 tape at 44.1 kHz (the dub send's pool line), one record
// head, three playback heads at 1 : 1.91 : 2.88 of head 1's time (measured), summed into one recovery preamp through
// the tape's filters (an 85 Hz low cut, and a high cut that falls with the speed: 7.5 kHz fast, 2.5 kHz slow), so
// every repeat is darker. That sum goes back to the record head through INTENSITY, summed with the input and
// saturated as tape does (a transistor's even harmonic, then a tanh with its knee at 20000), and out through ECHO
// VOLUME and the BASS / TREBLE shelves (outside the loop). REPEAT RATE is the motor: head 1 175 ms (slow) to 60 ms
// (fast), followed as a first-order lag (0.33 s), so turning it bends the pitch; WOW wobbles the speed (slow wow and
// faster flutter, filtered noise). The RE-201's own spring tank sits beside the tape (REVERB VOLUME, 0 off): three
// springs at half rate, fed the input only (the echoes never reach it, as on the unit). Levels in int16 units.
// Soundclash's own around it: the send (Q15, ramped), PUSH (send to unity in 10 ms, the loop's gain to 1.05 over
// 150 ms), HOLD (the record head copies the longest head's tap, crossfaded in 10 ms: the tape repeats what it holds),
// tempo sync (the division's time folded into the motor's range), release (JUDGE / ABORT: PUSH and HOLD let go, the
// tails ring) and panic (send and intensity 0 at once, the tape cleared a block at a time while the master is shut).
// At rest (no send, the tape and the spring asleep) it outputs exact zeros.
#ifndef SC_ECHO_H
#define SC_ECHO_H
#include <stdint.h>
#include "fmath.h"
#include "tank.h"
#include "ramp.h"

#define SC_ECHO_FS       44100.0f
#define SC_ECHO_HEAD2    1.91f     // heads 2 and 3, in head 1's times
#define SC_ECHO_HEAD3    2.88f
#define SC_ECHO_SLOW_MS  175.0f    // head 1 at REPEAT RATE 0 and 127
#define SC_ECHO_FAST_MS  60.0f
#define SC_ECHO_MOTOR_S  0.33f     // the motor's lag, a time constant
#define SC_ECHO_SAT      20000.0f  // the tape's saturation, a tanh's knee
#define SC_ECHO_ASYM     0.067f    // the input transistor's lean: x + this |x|, an H2 at -31 dB
#define SC_ECHO_LOW_HZ   85.0f     // the tape's low cut: two one-poles
#define SC_ECHO_SHELF_DB 12.0f     // BASS / TREBLE's range at the shelves' corners
#define SC_ECHO_BASS_HZ  200.0f
#define SC_ECHO_TREB_HZ  2500.0f
#define SC_ECHO_WOW_U    0.176f    // WOW 127's depths on the slow band's and the flutter's filtered noise
#define SC_ECHO_FLUT_U   0.0282f
#define SC_ECHO_WOW_MAX  0.04f     // the speed's wobble at most
#define SC_ECHO_MIN_LEN  23120u    // the tape at least: head 3 at its slowest (504 ms), WOW's 4 %, the interpolation's
#define SC_ECHO_STEP     32u       // the motor, the wobble and the filters worked out every this many samples
#define SC_ECHO_SP_FLOATS SC_TANK_FLOATS   // its spring's pool lines (tank.h)
#define SC_ECHO_FB_ONE   16384     // the loop's gain is Q14: 1.0
#define SC_ECHO_FB_MAX   22938     // INTENSITY 127: 1.4 (unity near 90: the tape's filters lose the rest)
#define SC_ECHO_FB_SPACE (88 * SC_ECHO_FB_MAX / 127)   // SPACE's INTENSITY top: 88, just under unity: tails drift, then die (test_space_wash)
#define SC_ECHO_FB_PUSH  17203     // 1.05
#define SC_ECHO_RAMP     441u      // samples: 10 ms (the send, INTENSITY, HOLD's crossfade)
#define SC_ECHO_FB_GLIDE 6615u     // samples: 150 ms (PUSH's intensity)
#define SC_ECHO_CLEAR    32u       // tape samples cleared per output sample after a panic
enum { SC_ECHO_FREE, SC_ECHO_D16, SC_ECHO_D8, SC_ECHO_D8D, SC_ECHO_D4, SC_ECHO_D4D, SC_ECHO_D2, SC_ECHO_NSYNC };

// One-shot channel CCs (engine.c clash_cc), after the preamp's 20-25: 26 send, 27 REPEAT RATE (0 slow .. 127 fast),
// 28 INTENSITY (0 .. 1.4), 29 heads (v >> 4: bit 0 head 1, bit 1 head 2, bit 2 head 3; 0 none), 30 PUSH (>= 64
// held), 31 HOLD (>= 64 on), 85 sync (0-15 free, then 1/16 1/8 1/8. 1/4 1/4. 1/2 over the rest); the RE-201's other
// knobs (sound controllers 6-10, then 80): 75 ECHO VOLUME, 76 INPUT (-12 .. +12 dB), 77 BASS, 78 TREBLE (64 flat),
// 79 WOBBLE DEPTH (the wow and flutter together), 80 REVERB VOLUME (its spring's level), 83 MODE (v * 12 / 128: the RE-201's selector, as Bass Something
// 2's: 1-4 a head each or 2 + 3 with no spring, 5-11 heads with the spring, 12 the spring alone; it sets CC 29's heads).
enum { SC_CC_ECHO_SEND = 26, SC_CC_ECHO_RATE, SC_CC_ECHO_FB, SC_CC_ECHO_HEADS, SC_CC_ECHO_PUSH, SC_CC_ECHO_HOLD };
#define SC_CC_ECHO_SYNC 85
enum { SC_CC_ECHO_VOL = 75, SC_CC_ECHO_INPUT, SC_CC_ECHO_BASS, SC_CC_ECHO_TREBLE, SC_CC_ECHO_DEPTH, SC_CC_ECHO_SPRING };
#define SC_CC_ECHO_MODE 83
#define SC_CC_ECHO_BPQ 59        // the send's band-pass (fmath.h sc_sbp): its Q (0 off), its centre
#define SC_CC_ECHO_BPF 60
#define SC_CC_ECHO_MULTI 48       // ECHO VOICE (BS2's): MULTI-HEAD, the loop x 0.5 .. 1.5 while two or more heads play
#define SC_CC_ECHO_SAT 49         // ...SATURATION, the tape's knee x 0.25 .. 4 (64 as modelled)
#define SC_CC_ECHO_SP_DRIP 50     // ...the spring's DRIP (dispersion) and DECAY (RT60), as the reverb's SPRING (tank.h)
#define SC_CC_ECHO_SP_DECAY 51
#define SC_CC_ECHO_FEEDBACK 8    // BS2 ECHO VOICE's FEEDBACK: the loop gain x 0.5 .. 1.5 (64 x 1: as modelled)
#define SC_CC_ECHO_WOW_AMT 58    // WOW: the slow wow's share x 0 .. 2 (64 x 1, as modelled; MIXER SENDS PRESET)
#define SC_CC_ECHO_FLUT_AMT 88   // (54-57: the preamp's band levels; 88 the reverb's gap) FLUTTER: the fast flutter's share x 0 .. 2 (64 x 1; MIXER SENDS ALGO); DEPTH scales both
#define SC_ECHO_MODES 12u

typedef struct {
    int16_t *tape; uint32_t len, w;   // the tape (pool, 44.1 kHz), the record head
    float    rate, vol, bass, treble, wow, spring, ig;   // the knobs 0..1 (bs2_se.c's), INPUT's gain
    sc_sbp   bp;                      // the send's band-pass, before the tape
    float    fbk, ww, wf;
    float    multi, knee;             // ECHO VOICE: MULTI-HEAD's scale, the tape's knee (SATURATION)
    uint32_t sp_idle;                 // ...its sleep, samples after its input stops (with its RT60)
    uint8_t  sp_drip, sp_dec;         // ...the spring's DRIP, DECAY (CC scale)             // FEEDBACK's scale; WOW / FLUTTER's scales of the wow and the flutter
    uint8_t  heads, sync, push, held, clearing, asleep;
    uint8_t  mode, sp_on;             // MODE 0..11 (1..12 shown); the spring in it (modes 5..12)
    uint8_t  tone;                    // TREBLE's CC value (the SPACE macro's echo tone)
    float    m, d, dv;                // the motor (head 1's time, samples); with the wobble, now and a sample's step
    float    lp_m, bass_at, treble_at, sync_ms;   // what the filters were worked out for; TEMPO SYNC's head 1 (0 free)
    float    h1, h2, hx, hx2;         // the low cut's two one-poles and their inputs' last
    sc_bq    lp, lo, hi, nw, nf, nw2, nf2;   // the tape's high cut; BASS, TREBLE; the wobble's two noises
    uint32_t step, rng, quiet;        // samples to the next tick; the noise; samples since the tape last took anything
    sc_tank  sp;                      // its spring (tank.h; lines from the pool, 0: none)
    uint32_t sidle;                   // samples since the spring's input
    sc_ramp  send;                    // Q15, per sample
    sc_ramp  fb;                      // Q14 loop gain, per sample
    sc_ramp  hold;                    // Q15 record crossfade: 0 records, full copies
    int16_t  send_set, fb_set;        // as set (PUSH returns to them)
    uint32_t bpm_x100;                // the tempo (sync), set by the engine before each block
    uint32_t clr;                     // panic: tape samples cleared
} sc_echo;

int  sc_echo_init(sc_echo *e, int16_t *buf, uint32_t len, uint32_t cap_bytes);   // 0: under 64 samples or over the cap
                                                     // (under SC_ECHO_MIN_LEN the longest heads are held on the tape)
void sc_echo_attach_spring(sc_echo *e, float *lines);   // SC_ECHO_SP_FLOATS (0: none)
void sc_echo_process(sc_echo *e, const int16_t *dry, int16_t *wet, uint32_t n);  // the send in, the return out
void sc_echo_set_send(sc_echo *e, int16_t q15);
void sc_echo_set_rate(sc_echo *e, uint8_t v);        // 0 slow (175 ms) .. 127 fast (60 ms)
void sc_echo_set_fb(sc_echo *e, int16_t q14);        // 0 .. SC_ECHO_FB_MAX
void sc_echo_set_heads(sc_echo *e, uint8_t mask);    // bits 0-2
void sc_echo_set_mode(sc_echo *e, uint8_t mode);     // 0..11: the heads and the spring (SC_ECHO_MODES)
SC_AI uint8_t sc_echo_mode_cc(uint8_t mode) { return (uint8_t)((mode * 128u + 64u) / SC_ECHO_MODES); }   // its CC value
void sc_echo_set_sync(sc_echo *e, uint8_t div);      // SC_ECHO_FREE or a division
void sc_echo_set_tone(sc_echo *e, uint8_t v);        // TREBLE: 0 dark .. 64 flat .. 127 bright (the SPACE macro)
void sc_echo_push(sc_echo *e, int on);
void sc_echo_hold(sc_echo *e, int on);
void sc_echo_release(sc_echo *e);                    // JUDGE / ABORT: PUSH and HOLD off, the tails ring
void sc_echo_panic(sc_echo *e);
// The loop's worst gain (its comb peak, the heads summed in phase), in percent: heads (1..3) x INTENSITY's 1.4 / 127
// x FEEDBACK (0.5 + v / 128) x MULTI-HEAD (0.5 + v / 128, two heads or more). Under 100 the echo dies away. And the
// INTENSITY that puts that peak at pct (FEEDBACK and MULTI-HEAD as they are). 32-bit, main loop (the NPC's ride).
static inline uint32_t sc_echo_loop_pct(uint32_t intens, uint32_t heads, uint32_t fbk, uint32_t multi)
{
    const uint32_t mh = heads > 1u ? 64u + (multi & 127u) : 128u;
    return intens * 140u * heads * (64u + (fbk & 127u)) * mh / (127u * 16384u);
}
static inline uint8_t sc_echo_intens_for(uint32_t pct, uint32_t heads, uint32_t fbk, uint32_t multi)
{
    const uint32_t mh = heads > 1u ? 64u + (multi & 127u) : 128u, n = heads ? heads : 1u;
    const uint32_t v = pct * 127u * 16384u / (140u * n * (64u + (fbk & 127u)) * mh);
    return (uint8_t)(v > 127u ? 127u : v);
}                      // send and intensity 0 now, the tape cleared over the next blocks
uint32_t sc_echo_clear_samples(const sc_echo *e);    // output samples a panic's clear takes (the master's hold)
float sc_echo_target(const sc_echo *e);              // head 1's time the motor heads for, samples
int  sc_echo_cc(sc_echo *e, uint8_t cc, uint8_t v);  // 1 when cc was the echo's
SC_AI int sc_echo_spring_idle(const sc_echo *e) { return !e->sp.l || !e->sp_on || e->spring <= 0.0f || e->sidle >= e->sp_idle; }
SC_AI int sc_echo_tape_idle(const sc_echo *e) { return !e->heads || e->quiet >= e->len; }
SC_AI int sc_echo_idle(const sc_echo *e) { return e->asleep; }
// Silent: asleep, or awake with a send but the tape and the spring both asleep (the engine's quiet: no tail rings)
SC_AI int sc_echo_silent(const sc_echo *e) { return e->asleep || (!e->clearing && sc_echo_tape_idle(e) && sc_echo_spring_idle(e)); }
#endif
