// SPDX-License-Identifier: MPL-2.0
// DUB SATTA (satta.h): the pre-kill feed (audio thread), the bass follower and the key (main loop), the judge and
// the crew's melodica lines (main loop). Our own: YIN after de Cheveigne & Kawahara (2002), as speaker.h's.
#include "satta.h"
#include "fmath.h"

#define LP_A 115                 // the feed's one-poles: ~200 Hz at 44.1 kHz (Q12), three in a row before the decimation
                                 // (a 1 kHz tone at -12 dBFS lands under the -50 dB gate: no false bass from the top)
#define YIN_TH 0.2f              // a dip under it: a note heard
#define TUNE_AP 0.12f            // ...this clean: the tuning offset learns from it
#define TUNE_RATE 0.01f
#define DECAY 0.997f             // the pitch classes' memory a hop (~7.7 s)
#define MIN_TOTAL 20.0f          // ~0.5 s of stable bass before the first key
#define MARGIN 0.10f             // a challenger's lead (of the score) to count
#define THIRD_MIN 0.04f          // a third heard under this share: R+5 (both allowed)
#define EVAL_HOPS 4u

static const uint16_t FAM_MASK[SC_SATTA_NFAM] = {0x081, 0xAB5, 0x6B5, 0x6AD, 0x5AD};   // bit i: i semitones over the root
static const uint8_t FAM_ORDER[4] = {SC_SATTA_DORIAN, SC_SATTA_MINOR, SC_SATTA_MIXO, SC_SATTA_MAJOR};   // a tie: the first

void sc_satta_init(sc_satta *s)
{
    uint8_t *p = (uint8_t *)s;
    for (uint32_t i = 0; i < sizeof *s; i++) p[i] = 0;
    s->cand = s->bass = -1;
}

void sc_satta_feed(sc_satta *s, const int16_t *x, uint32_t n)
{
    if (!s->on) return;
    if (s->hold_eng | s->hold_app) { s->fresh = 0; s->acc = 0; s->ph = 0; return; }   // frozen: nothing; fresh again after
    int32_t a = s->lp[0], b = s->lp[1], c = s->lp[2], acc = s->acc;
    uint32_t ph = s->ph, wr = s->wr, fr = s->fresh;
    for (uint32_t i = 0; i < n; i++) {
        a += ((((int32_t)x[i] << 4) - a) * LP_A) >> 12;
        b += ((a - b) * LP_A) >> 12;
        c += ((b - c) * LP_A) >> 12;
        acc += c;
        if (++ph == SC_SATTA_DEC) {
            int32_t v = acc >> 9;    // (32 samples, x16)
            v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
            s->ring[wr & (SC_SATTA_RING - 1u)] = (int16_t)v;
            wr++;
            if (fr < 0xFFFFu) fr++;
            ph = 0; acc = 0;
        }
    }
    s->lp[0] = a; s->lp[1] = b; s->lp[2] = c; s->acc = acc; s->ph = ph;
    s->wr = wr; s->fresh = fr;
    s->fed++;
}

float sc_satta_pitch(sc_satta *s, const float *x, float *aper)
{
    float d[SC_SATTA_TMAX + 2u], sum = 0.0f, en = 0.0f;
    uint32_t tau, j;
    (void)s;
    *aper = 1.0f;
    for (j = 0; j < SC_SATTA_W; j++) en += x[j] * x[j];
    if (en < 1e-5f * (float)SC_SATTA_W) return 0.0f;   // under ~-50 dBFS: no note
    d[0] = 1.0f;
    for (tau = 1u; tau <= SC_SATTA_TMAX + 1u; tau++) {   // the difference function, cumulative-mean normalised
        float q = 0.0f;
        for (j = 0; j < SC_SATTA_W; j++) { const float e = x[j] - x[j + tau]; q += e * e; }
        sum += q;
        d[tau] = sum > 1e-12f ? q * (float)tau / sum : 1.0f;
    }
    for (tau = SC_SATTA_TMIN; tau <= SC_SATTA_TMAX; tau++)
        if (d[tau] < YIN_TH) break;
    if (tau > SC_SATTA_TMAX) return 0.0f;
    while (tau < SC_SATTA_TMAX && d[tau + 1u] < d[tau]) tau++;   // down to the dip's floor
    {   // the 3-point parabolic fit: the dip between lags
        const float a = d[tau - 1u], b = d[tau], c = d[tau + 1u], den = a - 2.0f * b + c;
        const float off = den > 1e-9f ? fm_clampf(0.5f * (a - c) / den, -0.5f, 0.5f) : 0.0f;
        const float f = (44100.0f / (float)SC_SATTA_DEC) / ((float)tau + off);
        *aper = b;
        return 69.0f + 12.0f * fm_log2f(f * (1.0f / 440.0f));
    }
}

void sc_satta_step(sc_satta *s)
{
    const uint8_t hold = s->hold_eng | s->hold_app;
    s->frozen = hold != 0;
    if (!s->on || hold) { s->run = 0; s->cand = -1; return; }   // (the key, the bass held as they were)
    const uint32_t w = s->wr;
    if (s->fresh < SC_SATTA_SPAN || w - s->rd < SC_SATTA_HOP) return;
    s->rd = w;
    float x[SC_SATTA_SPAN], ap;
    for (uint32_t j = 0; j < SC_SATTA_SPAN; j++) x[j] = (float)s->ring[(w - SC_SATTA_SPAN + j) & (SC_SATTA_RING - 1u)] * (1.0f / 32768.0f);
    const float m = sc_satta_pitch(s, x, &ap);
    int note = -1;
    if (m > 0.0f) {
        const float t = m - s->tune;
        const int r = (int)fm_floorf(t + 0.5f);
        s->pitches++;
        if (ap < TUNE_AP) s->tune = fm_clampf(s->tune + TUNE_RATE * (t - (float)r), -0.5f, 0.5f);   // the tuning offset
        note = r > 0 && r < 128 ? r : -1;
    }
    if (note >= 0 && note == s->cand) { if (s->run < 255u) s->run++; }
    else { s->cand = (int8_t)note; s->run = 1; }
    sc_satta_hop(s, s->run >= 3u && s->cand >= 0 ? s->cand : -1);
}

static float fit(const float *h, float total, uint32_t r, uint32_t f, float *in)
{
    const uint32_t mk = FAM_MASK[f];
    float sc = 0.0f, ins = 0.0f;
    for (uint32_t i = 0; i < 12u; i++) {
        const float v = h[(r + i) % 12u];
        if (mk >> i & 1u) { sc += v * (i == 0u ? 2.0f : i == 7u ? 1.5f : 1.0f); ins += v; }
        else sc -= v;
    }
    if (in) *in = ins / total;
    return sc / total;
}

static void evaluate(sc_satta *s)
{
    float best_r[12], bs = -1e9f;
    uint32_t br = 0, bf = SC_SATTA_DORIAN;
    for (uint32_t r = 0; r < 12u; r++) {
        best_r[r] = -1e9f;
        for (uint32_t k = 0; k < 4u; k++) {
            const float v = fit(s->h, s->total, r, FAM_ORDER[k], 0);
            if (v > best_r[r]) best_r[r] = v;
            if (v > bs) { bs = v; br = r; bf = FAM_ORDER[k]; }
        }
    }
    if (!s->locked) { s->locked = 1; s->root = (uint8_t)br; s->fam3 = (uint8_t)bf; s->chal_n = 0; }
    else {
        const float cs = fit(s->h, s->total, s->root, s->fam3, 0);
        if ((br != s->root || bf != s->fam3) && bs > cs + MARGIN) {   // hysteresis: a lead held ~1.5 s, never one hop's
            if (br == s->chal_root && bf == s->chal_fam) s->chal_n++;
            else { s->chal_root = (uint8_t)br; s->chal_fam = (uint8_t)bf; s->chal_n = 1; }
            if (s->chal_n >= SC_SATTA_SWITCH) { s->root = (uint8_t)br; s->fam3 = (uint8_t)bf; s->chal_n = 0; s->switches++; }
        } else s->chal_n = 0;
    }
    {
        float in, other = -1e9f;
        const float cs = fit(s->h, s->total, s->root, s->fam3, &in);
        for (uint32_t r = 0; r < 12u; r++) if (r != s->root && best_r[r] > other) other = best_r[r];
        const float c = fm_clampf((cs - other) * 50.0f + in * 50.0f, 0.0f, 100.0f);
        const float t3 = s->h[(s->root + 3u) % 12u] + s->h[(s->root + 4u) % 12u];
        s->conf = (uint8_t)(c + 0.5f);
        s->fam = t3 < THIRD_MIN * s->total ? (uint8_t)SC_SATTA_R5 : s->fam3;   // no third heard: R+5 (the skank's)
    }
}

void sc_satta_hop(sc_satta *s, int note)
{
    s->total *= DECAY;
    for (uint32_t i = 0; i < 12u; i++) s->h[i] *= DECAY;
    if (note >= 0) {
        s->h[note % 12] += 1.0f; s->total += 1.0f;
        if (note != s->bass) s->notes++;
        s->bass = (int8_t)note;
    }
    if (++s->evals < EVAL_HOPS) return;
    s->evals = 0;
    if (s->total >= MIN_TOTAL) evaluate(s);
}

static uint32_t rot(uint32_t mk, uint32_t r) { return ((mk << r) | (mk >> (12u - r))) & 0xFFFu; }
uint32_t sc_satta_mask(const sc_satta *s)
{
    if (!s->locked) return 0xFFFu;
    return rot(FAM_MASK[s->fam3] | (s->fam == SC_SATTA_R5 ? 0x018u : 0u), s->root % 12u);
}
const char *sc_satta_fam_name(uint8_t fam)
{
    static const char *const N[SC_SATTA_NFAM] = {"R+5", "MAJOR", "MIXO", "DORIAN", "MINOR"};
    return fam < SC_SATTA_NFAM ? N[fam] : "?";
}
const char *sc_satta_pc_name(uint8_t pc)
{
    static const char *const N[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
    return N[pc % 12u];
}

// the judge
static uint32_t slot(const uint8_t *on, const uint32_t *at)   // a free slot, else the oldest
{
    uint32_t k, old = 0;
    for (k = 0; k < 4u; k++) if (!on[k]) return k;
    for (k = 1; k < 4u; k++) if ((int32_t)(at[k] - at[old]) < 0) old = k;
    return old;
}
static void held_add(sc_satta *s, uint8_t note, uint32_t now)
{
    const uint32_t k = slot(s->held, s->held_at);
    s->held[k] = note ? note : 1u; s->held_at[k] = now;
}
static int chord_ok(const sc_satta *s, uint32_t now, uint32_t mk, int *size)
{
    uint8_t n[4]; uint32_t c = 0, lo = 255, ivs = 0;
    for (uint32_t k = 0; k < 4u; k++)
        if (s->held[k] && now - s->held_at[k] <= SC_SATTA_CHORD_MS) { n[c++] = s->held[k]; if (s->held[k] < lo) lo = s->held[k]; }
    *size = (int)c;
    if (c < 2u || !(mk >> (lo % 12u) & 1u)) return 0;   // (its bottom off the key: no skank)
    for (uint32_t k = 0; k < c; k++) if (n[k] != lo) ivs |= 1u << ((n[k] - lo) % 24u);
    if (!(ivs & ~(1u << 7 | 1u << 12 | 1u << 19))) return 1;   // R+5th, R+8ve, R+5th+8ve: the melodica's skank
    for (uint32_t k = 0; k < c; k++) if (!(mk >> (n[k] % 12u) & 1u)) return 0;
    return c == 3u;                                    // a triad (or its inversion) in the key
}

uint8_t sc_satta_note_on(sc_satta *s, uint8_t note, uint32_t now)
{
    const uint32_t mk = sc_satta_mask(s), pc = note % 12u;
    int size;
    held_add(s, note, now);
    if (!s->locked || s->frozen) { s->graces++; s->pts += 1u; return SC_SATTA_GRACE; }   // no key, or frozen: no miss
    if (chord_ok(s, now, mk, &size)) { s->skanks++; s->hits++; s->pts += 4u; return SC_SATTA_SKANK; }
    {
        const uint32_t r = s->root % 12u, b = s->bass >= 0 ? (uint32_t)s->bass % 12u : r;
        if (pc == r || pc == (r + 7u) % 12u || pc == b || pc == (b + 7u) % 12u) { s->hits++; s->pts += 3u; return SC_SATTA_STRONG; }
        if (mk >> pc & 1u) { s->hits++; s->pts += 2u; return SC_SATTA_SCALE; }
    }
    {   // off the key: a passing tone, graded at its let-go
        const uint32_t k = slot(s->pend, s->pend_at);
        s->pend[k] = note ? note : 1u; s->pend_at[k] = now;
    }
    return SC_SATTA_PEND;
}

uint8_t sc_satta_note_off(sc_satta *s, uint8_t note, uint32_t now)
{
    const uint8_t v = note ? note : 1u;
    for (uint32_t k = 0; k < 4u; k++) if (s->held[k] == v) s->held[k] = 0;
    for (uint32_t k = 0; k < 4u; k++)
        if (s->pend[k] == v) {
            s->pend[k] = 0;
            if (now - s->pend_at[k] < SC_SATTA_PASS_MS) { s->graces++; s->pts += 1u; return SC_SATTA_GRACE; }
            s->misses++;
            return SC_SATTA_MISS;
        }
    return SC_SATTA_PEND;
}

// the crew
int sc_satta_npc_call(uint8_t style, uint32_t step16)
{
    const uint32_t bar = step16 / 16u;
    return style == SC_SATTA_PROF ? (bar & 1u) == 0u : (bar / 2u & 1u) == 0u;
}
static uint32_t rnd(uint32_t *r) { uint32_t x = *r ? *r : 0x9E3779B9u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return *r = x; }

// the crew's phrases: composed whole at a call's start (main loop), played on the 16th grid (sc_satta_play)
static uint32_t rnd(uint32_t *r);
uint32_t sc_satta_call_bars(uint32_t *rng) { return SC_SATTA_BARS_MIN + rnd(rng) % (SC_SATTA_BARS_MAX - SC_SATTA_BARS_MIN + 1u); }

typedef struct { uint8_t at, len, fl; } tmpl_n;            // a solo rhythm's note: its 16th, length, flags
#define T_END 0xFFu
#define HOLD 0x80u                                          // (template only: the phrase's last, held note)
static const tmpl_n SOLO_T[SC_SATTA_NSTYLE][2][10] = {
    {   // TUBBY-BOT: sparse, long notes, a pickup or two (2 bars)
        {{2, 2, SC_SATTA_F_STACC}, {4, 4, SC_SATTA_F_LEGATO}, {8, 6, 0}, {18, 2, SC_SATTA_F_STACC}, {20, 8, HOLD}, {T_END, 0, 0}},
        {{4, 3, SC_SATTA_F_LEGATO}, {7, 1, SC_SATTA_F_STACC}, {8, 8, 0}, {20, 2, SC_SATTA_F_LEGATO}, {22, 6, HOLD}, {T_END, 0, 0}} },
    {   // ARK-201: wider, slurred runs, the last thrown (2 bars)
        {{0, 3, SC_SATTA_F_LEGATO}, {3, 1, SC_SATTA_F_STACC}, {4, 4, SC_SATTA_F_LEGATO}, {8, 2, 0}, {10, 4, SC_SATTA_F_LEGATO},
         {14, 2, SC_SATTA_F_STACC}, {16, 4, SC_SATTA_F_LEGATO}, {20, 2, 0}, {22, 6, HOLD | SC_SATTA_F_THROW}, {T_END, 0, 0}},
        {{2, 2, 0}, {4, 6, SC_SATTA_F_LEGATO}, {10, 2, SC_SATTA_F_STACC}, {12, 4, 0}, {18, 3, SC_SATTA_F_LEGATO},
         {21, 1, SC_SATTA_F_STACC}, {22, 6, HOLD | SC_SATTA_F_THROW}, {T_END, 0, 0}} },
    {   // PROF-SCI: tight 16ths, a turn, held to the bar's end (1 bar)
        {{0, 1, SC_SATTA_F_STACC}, {1, 1, SC_SATTA_F_STACC}, {2, 2, SC_SATTA_F_LEGATO}, {4, 2, SC_SATTA_F_LEGATO}, {6, 1, SC_SATTA_F_STACC},
         {8, 3, SC_SATTA_F_LEGATO}, {11, 1, SC_SATTA_F_STACC}, {12, 2, HOLD}, {T_END, 0, 0}},
        {{2, 1, SC_SATTA_F_STACC}, {3, 1, SC_SATTA_F_LEGATO}, {4, 3, SC_SATTA_F_LEGATO}, {7, 1, SC_SATTA_F_STACC},
         {8, 2, SC_SATTA_F_LEGATO}, {10, 4, HOLD}, {T_END, 0, 0}} },
};

static uint32_t degs(const sc_satta *s, uint8_t *deg)       // the key's scale degrees (R+5: no third played)
{
    const uint32_t mk = FAM_MASK[s->fam3] & (s->fam == SC_SATTA_R5 ? ~0x018u : 0xFFFu);
    uint32_t nd = 0;
    for (uint32_t i = 0; i < 12u; i++) if (mk >> i & 1u) deg[nd++] = (uint8_t)i;
    return nd;
}
static int low_of(uint32_t pc) { return (int)SC_SATTA_LO + (int)((pc + 7u) % 12u); }   // pc's lowest from F4
static int fold(int v) { while (v > (int)SC_SATTA_HI) v -= 12; while (v < (int)SC_SATTA_LO) v += 12; return v; }

static void skank(sc_satta_phrase *p, uint8_t style, uint32_t *rng)
{
    static const uint8_t AT[SC_SATTA_NSTYLE][4] = {{6, 14, 0, 0}, {2, 6, 10, 14}, {6, 14, 0, 0}};   // the off-beats a bar
    const uint32_t bars = p->bars, q = rnd(rng), na = style == SC_SATTA_ARK ? 4u : 2u;
    const uint8_t oct5 = style == SC_SATTA_PROF && (q & 1u);   // PROF-SCI: R+5th or R+8ve
    for (uint32_t b = 0; b < bars; b++)
        for (uint32_t k = 0; k < na && p->n < SC_SATTA_PH_MAX; k++) {
            sc_satta_ev *e = &p->ev[p->n];
            const int last = b + 1u == bars && k + 1u == na;
            e->at = (uint8_t)(b * 16u + AT[style][k]);
            if (last && bars > 1u) {                       // the last bar's last: pushed a 16th early, or dropped, now and
                                                           // then (a 1-bar skank keeps both: never a lone stab)
                const uint32_t v = q >> 4 & 3u;
                if (v == 1u) continue;
                if (v == 2u) e->at--;
            }
            e->n = style == SC_SATTA_ARK ? 3u : 2u;
            e->note[0] = 0; e->note[1] = oct5 ? 12u : 7u; e->note[2] = 12u;
            e->len16 = style == SC_SATTA_PROF ? 1u : 2u;   // a short gate: the reed's release, the echo, the rest
            e->flags = SC_SATTA_F_REL | (style == SC_SATTA_PROF ? SC_SATTA_F_STACC : 0u);
            e->vel = style == SC_SATTA_TUBBY ? 74u : 84u;
            if (style == SC_SATTA_ARK && (AT[style][k] == 6u || AT[style][k] == 14u)) { e->vel = 104u; e->flags |= SC_SATTA_F_ACCENT; }
            if (style == SC_SATTA_ARK && last) e->flags |= SC_SATTA_F_THROW;
            p->n++;
        }
    if (style == SC_SATTA_PROF && (q >> 8 & 1u) && p->n < SC_SATTA_PH_MAX) {   // PROF-SCI: a pickup into the answer
        sc_satta_ev *e = &p->ev[p->n++];
        e->at = 15; e->n = 1; e->note[0] = 7; e->len16 = 1; e->vel = 70; e->flags = SC_SATTA_F_REL | SC_SATTA_F_STACC;
    }
}

static void solo(const sc_satta *s, sc_satta_phrase *p, uint8_t style, uint32_t *rng)
{
    uint8_t deg[7];
    const uint32_t nd = degs(s, deg), q = rnd(rng), span = p->bars * 16u, cell = style == SC_SATTA_PROF ? 16u : 32u;
    tmpl_n t[SC_SATTA_PH_MAX];
    uint8_t cs[SC_SATTA_PH_MAX];                           // each note's cell (its own arc: up, turned ~60 % in)
    const int lo = low_of(s->root % 12u);                  // degree index 0: the root's lowest from F4
    int imax = 0, i, dir, peak, n = 0, k, recover = 0, c0 = 0, cn = 0;
#define PITCH(x) (lo + deg[(uint32_t)(x) % nd] + 12 * ((x) / (int)nd))
    while (PITCH(imax + 1) <= (int)SC_SATTA_HI) imax++;
    for (uint32_t base = 0, c = 0; base < span; base += cell, c++) {   // the style's rhythm cells, one after another
        const tmpl_n *tc = SOLO_T[style][(q >> (c % 16u)) & 1u];       // (the two, mixed)
        for (uint32_t j = 0; tc[j].at != T_END && n < (int)SC_SATTA_PH_MAX; j++) {
            if (base + tc[j].at + 2u > span) break;        // (a breath kept at the phrase's end)
            t[n] = tc[j]; t[n].at = (uint8_t)(base + tc[j].at); t[n].fl &= (uint8_t)~HOLD; cs[n] = (uint8_t)c; n++;
        }
    }
    if (!n) return;
    t[n - 1].fl |= HOLD;                                   // the phrase's last: held home, inside the span
    if (t[n - 1].at + t[n - 1].len + 1u > span) t[n - 1].len = (uint8_t)(span - 1u - t[n - 1].at);
    {   // the start: a chord tone or 1 / 5 / b7 / 2, low or (ARK-201's, PROF-SCI's) up an octave now and then
        int cand[8], nc = 0;
        for (k = 0; k < (int)nd; k++) if (deg[k] == 0u || deg[k] == 7u || deg[k] == 10u || deg[k] == 2u) cand[nc++] = k;
        i = cand[(q >> 1) % (uint32_t)nc];
        if (deg[i] == 10u && (q >> 5 & 1u)) i = 0;        // (b7 less often than 1 / 5)
        if (style != SC_SATTA_TUBBY && (q >> 6 & 3u) == 0u && i + (int)nd <= imax) i += (int)nd;
    }
    dir = i + 3 <= imax && ((q >> 8 & 3u) != 0u || i < 2) ? 1 : -1;   // an arc: mostly up first
    for (cn = 0; cn < n && cs[cn] == cs[0]; cn++) {}
    peak = cn * 3 / 5;                                     // ...its turn ~60 % into its cell
    for (k = 0; k < n && p->n < SC_SATTA_PH_MAX; k++) {
        sc_satta_ev *e = &p->ev[p->n++];
        const uint32_t r = rnd(rng);
        if (k > 0 && cs[k] != cs[k - 1]) {                 // a new cell: its own arc, away from the end of the range it is near
            c0 = k;
            for (cn = k; cn < n && cs[cn] == cs[k]; cn++) {}
            peak = c0 + (cn - c0) * 3 / 5;
            dir = i * 2 < imax ? 1 : -1;
        }
        if (k > 0) {
            if (k == peak && k != c0) dir = -dir;
            if (recover) { i -= recover; recover = 0; }    // after a leap, a step back the other way
            else if (r % (style == SC_SATTA_ARK ? 5u : style == SC_SATTA_PROF ? 6u : 9u) == 0u && k + 1 < n) {
                const int want = (r >> 4 & 1u) ? 12 : 7;   // a leap: an octave, or a 5th (the degree a 5th / 8ve away)
                int j = -1;
                for (int x = 0; x <= imax; x++) if (PITCH(x) - PITCH(i) == dir * want) j = x;
                if (j < 0) for (int x = 0; x <= imax; x++) if (PITCH(x) - PITCH(i) == dir * (19 - want)) j = x;
                if (j >= 0) { i = j; recover = dir; } else i += dir;
            } else if ((r >> 8 & 7u) == 0u) i -= dir;     // a neighbour turn now and then
            else i += dir;
            if (i < 0) { i = 1; dir = 1; }
            if (i > imax) { i = imax - 1; dir = -1; }
        }
        {   const int prevn = k > 0 ? p->ev[p->n - 2u].note[0] : -1;   // (never the note just played: a new one, slurred)
            if (t[k].fl & HOLD) {                          // the end: home on the root or the 5th, the nearest
                int best = i, bd = 99;
                for (int j = 0; j <= imax; j++)
                    if ((deg[(uint32_t)j % nd] == 0u || deg[(uint32_t)j % nd] == 7u) && fold(PITCH(j)) != prevn
                        && (j > i ? j - i : i - j) < bd) { bd = j > i ? j - i : i - j; best = j; }
                i = best;
            } else if (fold(PITCH(i)) == prevn) i += i + 1 <= imax ? 1 : -1;
        }
        e->at = t[k].at; e->len16 = t[k].len; e->n = 1;
        e->note[0] = (uint8_t)fold(PITCH(i));
        e->flags = (uint8_t)(t[k].fl & ~HOLD);
        e->vel = (uint8_t)((style == SC_SATTA_TUBBY ? 84 : style == SC_SATTA_ARK ? 92 : 96) + (t[k].at % 4u == 0u ? 8 : 0)
                           - (e->flags & SC_SATTA_F_STACC ? 6 : 0) - (t[k].fl & HOLD ? 14 : 0));   // the end tapered
    }
#undef PITCH
}

int sc_satta_compose(const sc_satta *s, uint8_t style, uint8_t kind, uint32_t *rng, sc_satta_phrase *p)
{
    p->n = p->i = 0; p->kind = kind; style %= SC_SATTA_NSTYLE; p->bars = (uint8_t)sc_satta_call_bars(rng);
    if (!s->locked || s->frozen || s->conf <= SC_SATTA_CONF_MIN) return 0;   /* (unsure of the key: the crew lays out) */
    if (kind == SC_SATTA_PH_SKANK) skank(p, style, rng); else solo(s, p, style, rng);
    return p->n != 0;
}

int sc_satta_play(const sc_satta *s, sc_satta_phrase *p, uint32_t rel16, sc_satta_hit *h)
{
    while (p->i < p->n && p->ev[p->i].at < rel16) p->i++;   // (a step missed: dropped, never played late)
    if (s->frozen || p->i >= p->n || p->ev[p->i].at != rel16) return 0;
    {
        const sc_satta_ev *e = &p->ev[p->i++];
        h->n = e->n; h->vel = e->vel; h->len16 = e->len16; h->flags = e->flags;
        if (e->flags & SC_SATTA_F_REL) {                   // a skank: on the chord now (the bass's root, if in the key)
            const uint32_t r = s->root % 12u, mk = sc_satta_mask(s);
            const uint32_t cr = s->bass >= 0 && (mk >> (s->bass % 12) & 1u) ? (uint32_t)(s->bass % 12) : r;
            const int b = low_of(cr);                  // (F4..E5: its octave still under G6)
            for (uint32_t i = 0; i < e->n; i++) h->note[i] = (uint8_t)fold(b + e->note[i]);
        } else
            for (uint32_t i = 0; i < e->n; i++) h->note[i] = e->note[i];
    }
    return 1;
}
uint32_t sc_satta_guide_step(sc_satta_guide *g, const sc_satta *s, uint32_t now_ms)
{
    const uint32_t lim = g->shown ? SC_SATTA_GUIDE_OFF : SC_SATTA_GUIDE_ON;   /* (on: kept down to OFF; off: lit from ON) */
    const uint16_t want = (uint16_t)(s->locked && s->conf >= lim ? sc_satta_mask(s) & 0xFFFu : 0u);
    if (want == g->shown) { g->cand = want; g->cand_at = now_ms; return g->shown; }
    if (want != g->cand) { g->cand = want; g->cand_at = now_ms; return g->shown; }   /* (a new one: from now) */
    if (now_ms - g->cand_at >= SC_SATTA_GUIDE_MS) g->shown = want;
    return g->shown;
}
uint8_t sc_satta_grind(uint8_t g, uint8_t grade)
{
    static const uint8_t ADD[SC_SATTA_PEND] = {0, 0, 1, 2, 3};   /* MISS (halved, below), GRACE, SCALE, STRONG, SKANK */
    uint32_t n = g;
    if (grade == SC_SATTA_MISS) return (uint8_t)(g / 2u);
    if (grade < SC_SATTA_PEND) n += ADD[grade];
    return (uint8_t)(n > SC_SATTA_GRIND_MAX ? SC_SATTA_GRIND_MAX : n);
}
uint32_t sc_satta_grind_pts(uint32_t pts, uint8_t g)
{
    if (g > SC_SATTA_GRIND_MAX) g = SC_SATTA_GRIND_MAX;
    return pts * (16u + g) / 16u;
}
uint32_t sc_satta_grind_note_pts(uint8_t grade, uint8_t g)
{
    const uint32_t base = grade == SC_SATTA_SKANK ? 4u : grade == SC_SATTA_STRONG ? 2u : grade == SC_SATTA_SCALE ? 1u : 0u;
    return sc_satta_grind_pts(base * SC_SATTA_GRIND_SCALE, g);
}
