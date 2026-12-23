// SPDX-License-Identifier: MPL-2.0
// BPM from the BT / USB audio, for the internal clock (clocksrc.h's tempo seam). Two halves, never at once:
//  feed (CPU0, render, after the FX job is back): the dry pre-FX external sum (before the HPFs, echo, reverb,
//    sweep, phaser) as one mean-|x| frame each SC_BPM_HOP_BLOCKS blocks, its positive flux kept in a 512-frame ring
//    (~5.2 s), scaled 0..1023 by a decaying peak. A hold (SC_BPM_HOLD_*, CPU2 off too) feeds nothing: frozen.
//  work (CPU2, beside the FX job; never on CPU0: no CPU2, no estimate): every SC_BPM_EVERY frames an
//    autocorrelation over the 60..180 BPM lags, SC_BPM_STEP_LAGS lags a block; the peak, parabolic-refined, its
//    x2 / x0.5 octave picked nearest the lock (else the clock), folded onto a lock; a median of 5, confidence-gated.
// The clock moves only at a bar line (sc_bpm_bar): a tap tempo, or the lock when ARMed (once) or FOLLOW, past the
// hysteresis. DISPLAY (default) never moves it.
// Cores, as fm1-base names them (plat.h): CPU0 runs the render and the main loop; CPU2 is "the second core"
// (fm1.toml cpu2, plat_cpu2_run / _wait; felucca-bsp's chip file is fm1_cpu1.h, its hardware index, not a name used
// here). sc_bpm_work is a CPU2 job: RAM code (SC_HOT), run only inside the FX job handed over by plat_cpu2_run. 32-bit integer only; no heap, locks, logging or store writes.
#ifndef SC_BPM_H
#define SC_BPM_H
#include <stdint.h>

#define SC_BPM_RING       512u    // frames (power of two)
#define SC_BPM_WIN        448u    // frames one analysis reads (the ring may advance 64 frames while it runs)
#define SC_BPM_NLAG       72u     // lags held (60..180 BPM at ~98 frames/s, plus a neighbour each side)
#define SC_BPM_HOP_BLOCKS 14u     // render blocks a frame (14 x 32 = 448 samples: ~98.4 frames/s at 44.1 kHz)
#define SC_BPM_EVERY      48u     // frames between analyses (~0.5 s)
#define SC_BPM_STEP_LAGS  6u      // lags a work call (~2.2 k multiply-adds on CPU2)
#define SC_BPM_MIN_X100   6000u
#define SC_BPM_MAX_X100   18000u
#define SC_BPM_CONF_MIN   35u     // % peak over the lags' mean: below it the estimate is not counted
#define SC_BPM_HYST_X100  50u     // a lock or nudge moves only past 0.5 BPM (tap / ARM; the echo's gate)
#define SC_BPM_FOLLOW_HYST_X100 150u   // FOLLOW / AUTO: the clock moves only past 1.5 BPM
#define SC_BPM_SLEW_X100  100u    // a lock moves at most 1 BPM an analysis (~0.5 s)
#define SC_BPM_TOL_PCT    2u      // a candidate within 2 % of the median / lock agrees with it
#define SC_BPM_OCT_PCT    4u      // within 4 % of x2 / x0.5 / x3/2 / x2/3 the lock (octaves, the skank's triplet flip): folded onto it
#define SC_BPM_LOCK_N     4u      // agreeing estimates (of the last 5) to lock
#define SC_BPM_MISS_N     6u      // disagreeing estimates in a row to lose a lock (~3 s)
#define SC_BPM_HIST       5u      // the median's estimates
#define SC_BPM_TAPS       4u      // tap intervals averaged
#define SC_BPM_FELT_LO    6000u   // estimates folded by octaves into the felt window [60, 120] BPM, before and after
#define SC_BPM_FELT_HI    12000u  //   the lock guards (the one-drop at its felt ~60-90: Real Situation ~65, not 130)
#define SC_BPM_WARM       296u    // frames before the first analysis (~3 s; it reads what it has, up to SC_BPM_WIN)
#define SC_BPM_QUIET      8u      // a frame's mean |high-passed x| below this: quiet
#define SC_BPM_GAP_FRAMES 148u    // ~1.5 s of quiet frames: a gap between tracks, the detector restarts

enum { SC_BPM_DISPLAY = 0, SC_BPM_ARM, SC_BPM_FOLLOW, SC_BPM_MODES };                // clock modes
enum { SC_BPM_SEARCH = 0, SC_BPM_LOCKED };                                          // lock state
enum { SC_BPM_HOLD_NONE = 0, SC_BPM_HOLD_NOSTREAM, SC_BPM_HOLD_USB_OFF, SC_BPM_HOLD_LIVE,   // hold reasons
       SC_BPM_HOLD_REWIND, SC_BPM_HOLD_PULLUP, SC_BPM_HOLD_JUDGE, SC_BPM_HOLD_NO_CPU2 };
enum { SC_BPM_CMD_MODE = 1, SC_BPM_CMD_ARM, SC_BPM_CMD_TAP, SC_BPM_CMD_RESET,         // SC_EV_BPM d1 (d2: MODE's)
       SC_BPM_CMD_AUTO };   // d2 1 / 0: the clock source picked by itself (clkauto.h), the engine's

typedef struct {
    // feed side (CPU0)
    uint16_t ring[SC_BPM_RING];
    uint32_t w;                   // frames written (free running)
    uint32_t fill;                // frames since the last reset (warm-up: SC_BPM_WIN)
    uint32_t since;               // frames since the last analysis started
    uint32_t acc, peak, prev;     // the frame's |x| sum, the flux peak, the last frame's mean
    uint8_t  blocks, hold, mode, state;
    uint32_t now;                 // samples seen (the tap clock)
    uint32_t tap_last, tap_iv[SC_BPM_TAPS];
    uint8_t  taps, tap_w, misses, n_hist, h_w;
    uint32_t tap_x100, pending;   // the tap tempo; one to set at the next bar (0: none)
    uint32_t bar, clk;            // the bar the clock was last seen in, its tempo (the octave reference unlocked)
    uint32_t nudges, folds, analyses, lowconf;
    uint32_t quiet, restarts;     // quiet frames in a row; restarts (a skip taken, a gap)
    // shared, partitioned in time: the feed sets due, the worker clears it
    uint8_t  due, busy;
    uint8_t  conf;                // the last analysis's confidence (%)
    uint8_t  lag_lo, nlag;        // the lag range (from the rate)
    uint32_t k_x100;              // bpm_x100 = k_x100 / lag (frames)
    uint32_t end, lag_i, ref, win;   // the analysis in flight: its last frame, next lag, lock reference, frames read
    uint32_t acf[SC_BPM_NLAG];
    uint32_t hist[SC_BPM_HIST];
    uint32_t raw_x100, est_x100;  // the last analysis's peak (unfolded) and the median
    uint32_t lock_x100;           // the locked tempo (0: none yet)
    uint32_t rate;
} sc_bpm;

void     sc_bpm_init(sc_bpm *b, uint32_t rate);
void     sc_bpm_reset(sc_bpm *b);   // history and lock cleared (mode kept)
// a new track (a skip taken, a gap): warm-up, history and lock again; mode, taps, the bar and counters kept. CPU0,
// after the FX job is back (the worker idle)
void     sc_bpm_restart(sc_bpm *b);
// the tap's energy: sum of |x| of a block (n <= SC_BLOCK), after a 2-pole high-pass (~880 Hz, 12 dB/oct at 44.1 kHz:
// the skank and hi-hats over the sub and bass). st: 2 int32 states (Q8) the caller keeps; 32-bit only
static inline uint32_t sc_bpm_energy(int32_t *st, const int16_t *x, uint32_t n)
{
    uint32_t s = 0;
    int32_t a = st[0], b = st[1];
    for (uint32_t i = 0; i < n; i++) {
        const int32_t v = (int32_t)x[i] * 256, h1 = v - a;
        a += h1 / 8;
        const int32_t h2 = h1 - b;
        b += h2 / 8;
        s += (uint32_t)(h2 < 0 ? -h2 : h2) >> 8;
    }
    st[0] = a; st[1] = b;
    return s;
}
int      sc_bpm_feed(sc_bpm *b, uint32_t energy, uint32_t n, uint8_t hold);   // CPU0, once a block: 1 a strong onset
void     sc_bpm_work(sc_bpm *b);                                              // CPU2, once a block
int      sc_bpm_wants_work(const sc_bpm *b);                                  // CPU0: hand the worker over
void     sc_bpm_cmd(sc_bpm *b, uint8_t cmd, uint8_t arg);                      // SC_EV_BPM
// at each block, the clock's tick and tempo: a bar line crossed and a tempo due, that tempo (0: leave it)
// (follow: FOLLOW for this call whatever the mode, the clock source's AUDIO tier: clkauto.h)
uint32_t sc_bpm_bar_ex(sc_bpm *b, uint32_t tick, uint32_t bar_ticks, uint32_t clock_x100, int follow);
static inline uint32_t sc_bpm_bar(sc_bpm *b, uint32_t tick, uint32_t bar_ticks, uint32_t clock_x100) { return sc_bpm_bar_ex(b, tick, bar_ticks, clock_x100, 0); }
#endif
