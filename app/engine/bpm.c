// SPDX-License-Identifier: MPL-2.0
#include "bpm.h"
#include "hot.h"

static inline __attribute__((always_inline)) uint32_t udiff(uint32_t a, uint32_t b) { return a > b ? a - b : b - a; }
static inline __attribute__((always_inline)) int near_pct(uint32_t a, uint32_t ref, uint32_t pct) { return ref && udiff(a, ref) * 100u <= ref * pct; }

void sc_bpm_reset(sc_bpm *b)
{
    const uint8_t mode = b->mode; const uint32_t rate = b->rate;
    uint8_t *p = (uint8_t *)b;
    for (uint32_t i = 0; i < sizeof *b; i++) p[i] = 0;
    b->mode = mode; b->rate = rate;
    const uint32_t hop = SC_BPM_HOP_BLOCKS * 32u;               // SC_BLOCK (voice_bus.h)
    b->k_x100 = 6000u * (rate / hop) + 6000u * (rate % hop) / hop;   // frames a minute, x100
    uint32_t lo = b->k_x100 / SC_BPM_MAX_X100, hi = b->k_x100 / SC_BPM_MIN_X100 + 2u;
    lo = lo > 2u ? lo - 1u : 1u;
    if (hi - lo > SC_BPM_NLAG) hi = lo + SC_BPM_NLAG;
    if (hi + 1u >= SC_BPM_WIN / 2u) hi = SC_BPM_WIN / 2u - 1u;
    b->lag_lo = (uint8_t)lo; b->nlag = (uint8_t)(hi - lo);
}
void sc_bpm_restart(sc_bpm *b)
{
    b->fill = b->since = 0; b->acc = b->peak = b->prev = 0; b->blocks = 0; b->quiet = 0;
    b->due = b->busy = 0; b->lag_i = 0; b->state = SC_BPM_SEARCH; b->misses = b->n_hist = b->h_w = 0;
    b->lock_x100 = b->est_x100 = b->raw_x100 = 0; b->conf = 0;
    b->restarts++;
}
void sc_bpm_init(sc_bpm *b, uint32_t rate) { b->mode = SC_BPM_DISPLAY; b->rate = rate ? rate : 44100u; sc_bpm_reset(b); }

int sc_bpm_feed(sc_bpm *b, uint32_t energy, uint32_t n, uint8_t hold)
{
    b->now += n;
    b->hold = hold;
    if (hold) { b->acc = 0; b->blocks = 0; return 0; }   // frozen: no frame, the history and lock kept
    b->acc += energy;
    if (++b->blocks < SC_BPM_HOP_BLOCKS) return 0;
    const uint32_t m = b->acc / (SC_BPM_HOP_BLOCKS * 32u), f = m > b->prev ? m - b->prev : 0;
    b->prev = m; b->acc = 0; b->blocks = 0;
    if (m < SC_BPM_QUIET) { if (++b->quiet >= SC_BPM_GAP_FRAMES) { sc_bpm_restart(b); return 0; } }   // a gap: a new track
    else b->quiet = 0;
    b->peak -= b->peak >> 8;
    if (f > b->peak) b->peak = f;
    const uint16_t v = (uint16_t)(b->peak ? f * 1023u / b->peak : 0u);
    b->ring[b->w++ & (SC_BPM_RING - 1u)] = v;
    if (b->fill < SC_BPM_WIN) b->fill++;
    if (++b->since >= SC_BPM_EVERY && b->fill >= SC_BPM_WARM && !b->busy) { b->since = 0; b->due = 1; b->end = b->w; b->lag_i = 0; b->win = b->fill;
        b->ref = b->state == SC_BPM_LOCKED ? b->lock_x100 : b->clk; }
    return v >= 512u;   // half the recent peak: an onset (the phase telemetry's)
}
int sc_bpm_wants_work(const sc_bpm *b) { return b->due || b->busy; }

SC_HOT static uint32_t felt(sc_bpm *b, uint32_t v)   // by octaves into [SC_BPM_FELT_LO, SC_BPM_FELT_HI]
{
    while (v > SC_BPM_FELT_HI) { v /= 2u; b->folds++; }
    while (v && v < SC_BPM_FELT_LO) { v *= 2u; b->folds++; }
    return v;
}
SC_HOT static uint32_t median(const uint32_t *h, uint32_t n)
{
    uint32_t s[SC_BPM_HIST];
    for (uint32_t i = 0; i < n; i++) { uint32_t v = h[i], j = i; for (; j && s[j - 1] > v; j--) s[j] = s[j - 1]; s[j] = v; }
    return s[n / 2u];
}

SC_HOT static void conclude(sc_bpm *b)
{
    uint32_t bi = 0, sum = 0;
    for (uint32_t i = 0; i < b->nlag; i++) { sum += b->acf[i] >> 6; if (b->acf[i] > b->acf[bi]) bi = i; }
    const uint32_t pk = b->acf[bi], mean = (sum / b->nlag) << 6;
    b->analyses++;
    b->conf = (uint8_t)(pk && pk > mean ? (pk - mean) / (pk / 100u ? pk / 100u : 1u) : 0u);
    if (b->conf > 100u) b->conf = 100u;
    if (b->conf < SC_BPM_CONF_MIN || bi == 0 || bi + 1u >= b->nlag) { b->lowconf++; return; }
    // parabolic refine (Q8 lag), on acf >> 8 to stay in 32 bits
    const int32_t a = (int32_t)(b->acf[bi - 1u] >> 8), c0 = (int32_t)(pk >> 8), c = (int32_t)(b->acf[bi + 1u] >> 8), den = a - 2 * c0 + c;
    int32_t off = den < 0 ? 128 * (a - c) / den : 0;
    off = off > 128 ? 128 : off < -128 ? -128 : off;
    const uint32_t lq8 = (uint32_t)((int32_t)((b->lag_lo + bi) << 8) + off);
    uint32_t cand = (b->k_x100 << 8) / lq8;   // k < 2^20 at <= 48 kHz: 32 bits
    b->raw_x100 = cand;
    cand = felt(b, cand);   // the felt window, by octaves
    // the guards against a lock (in the window too): x2 / x0.5 at its edges, 3:2 / 2:3 the skank's flip
    const uint32_t ref = b->ref;
    if (ref) {
        uint32_t pick = cand;
        if (b->state == SC_BPM_LOCKED) {   // the guard: x2 / x0.5 the lock folds onto it
            if (near_pct(pick, ref * 2u, SC_BPM_OCT_PCT)) pick /= 2u;
            else if (near_pct(pick * 2u, ref, SC_BPM_OCT_PCT)) pick *= 2u;
            else if (near_pct(pick * 2u, ref * 3u, SC_BPM_OCT_PCT)) pick = pick * 2u / 3u;   // 3:2 (70 locked, 105 heard)
            else if (near_pct(pick * 3u, ref * 2u, SC_BPM_OCT_PCT)) pick = pick * 3u / 2u;   // 2:3 (105 locked, 70 heard)
        }
        if (pick != cand) b->folds++;
        cand = felt(b, pick);   // again: a guard may land past the window's edge (130 off a ~65 lock)
    }
    if (cand < SC_BPM_MIN_X100 || cand > SC_BPM_MAX_X100) { b->lowconf++; return; }
    b->hist[b->h_w] = cand; b->h_w = (uint8_t)((b->h_w + 1u) % SC_BPM_HIST);
    if (b->n_hist < SC_BPM_HIST) b->n_hist++;
    const uint32_t med = median(b->hist, b->n_hist);
    b->est_x100 = med;
    if (b->state == SC_BPM_SEARCH) {
        uint32_t agree = 0;
        for (uint32_t i = 0; i < SC_BPM_LOCK_N && i < b->n_hist; i++)
            agree += (uint32_t)near_pct(b->hist[(b->h_w + SC_BPM_HIST - 1u - i) % SC_BPM_HIST], med, SC_BPM_TOL_PCT);
        if (agree >= SC_BPM_LOCK_N) { b->state = SC_BPM_LOCKED; b->lock_x100 = med; b->misses = 0; }
    } else if (near_pct(cand, b->lock_x100, SC_BPM_TOL_PCT)) {
        b->misses = 0;
        if (udiff(med, b->lock_x100) >= SC_BPM_HYST_X100 && near_pct(med, b->lock_x100, SC_BPM_TOL_PCT))   // slewed
            b->lock_x100 = med > b->lock_x100 ? b->lock_x100 + (med - b->lock_x100 > SC_BPM_SLEW_X100 ? SC_BPM_SLEW_X100 : med - b->lock_x100)
                                              : b->lock_x100 - (b->lock_x100 - med > SC_BPM_SLEW_X100 ? SC_BPM_SLEW_X100 : b->lock_x100 - med);
    } else if (++b->misses >= SC_BPM_MISS_N) { b->state = SC_BPM_SEARCH; b->misses = 0; }
}

SC_HOT void sc_bpm_work(sc_bpm *b)
{
    if (!b->due && !b->busy) return;
    b->due = 0; b->busy = 1;
    const uint32_t lo = b->lag_lo, cnt = b->win - (lo + b->nlag), base = b->end - b->win;   // win: WARM..WIN frames
    for (uint32_t s = 0; s < SC_BPM_STEP_LAGS && b->lag_i < b->nlag; s++, b->lag_i++) {
        const uint32_t lag = lo + b->lag_i;
        uint32_t sum = 0;
        for (uint32_t i = 0; i < cnt; i++)
            sum += (uint32_t)b->ring[(base + i) & (SC_BPM_RING - 1u)] * b->ring[(base + i + lag) & (SC_BPM_RING - 1u)];
        b->acf[b->lag_i] = sum;
    }
    if (b->lag_i >= b->nlag) { b->busy = 0; conclude(b); }   // RAM code too: a direct call, no ram_code_allow
}

void sc_bpm_cmd(sc_bpm *b, uint8_t cmd, uint8_t arg)
{
    if (cmd == SC_BPM_CMD_MODE) b->mode = arg < SC_BPM_MODES ? arg : SC_BPM_DISPLAY;
    else if (cmd == SC_BPM_CMD_ARM) b->mode = SC_BPM_ARM;
    else if (cmd == SC_BPM_CMD_RESET) sc_bpm_reset(b);
    else if (cmd == SC_BPM_CMD_TAP) {
        const uint32_t iv = b->now - b->tap_last;
        b->tap_last = b->now;
        if (!b->taps || iv > 2u * b->rate || iv < b->rate / 4u) { b->taps = 1; b->tap_w = 0; return; }   // > 2 s (or < 0.25 s): a fresh run
        b->tap_iv[b->tap_w] = iv; b->tap_w = (uint8_t)((b->tap_w + 1u) % SC_BPM_TAPS);
        if (b->taps < SC_BPM_TAPS + 1u) b->taps++;
        const uint32_t n = b->taps - 1u;   // intervals held (<= SC_BPM_TAPS)
        if (n < 2u) return;
        uint32_t s = 0; for (uint32_t i = 0; i < n; i++) s += b->tap_iv[i];
        uint32_t v = 6000u * b->rate / (s / n);
        b->tap_x100 = b->pending = v < SC_BPM_MIN_X100 ? SC_BPM_MIN_X100 : v > SC_BPM_MAX_X100 ? SC_BPM_MAX_X100 : v;
    }
}

uint32_t sc_bpm_bar_ex(sc_bpm *b, uint32_t tick, uint32_t bar_ticks, uint32_t clock_x100, int follow)
{
    const uint32_t bar = tick / bar_ticks;
    b->clk = clock_x100;
    if (bar == b->bar) return 0;
    b->bar = bar;
    uint32_t v = 0;
    if (b->pending) { v = b->pending; b->pending = 0; }
    else if ((follow || b->mode != SC_BPM_DISPLAY) && b->state == SC_BPM_LOCKED && !b->hold) {
        if (udiff(b->lock_x100, clock_x100) >= (follow || b->mode == SC_BPM_FOLLOW ? SC_BPM_FOLLOW_HYST_X100 : SC_BPM_HYST_X100)) v = b->lock_x100;
        if (b->mode == SC_BPM_ARM && !follow) b->mode = SC_BPM_DISPLAY;   // once: nudged, or already in step
    }
    if (v == clock_x100) v = 0;
    if (v) b->nudges++;
    return v;
}
