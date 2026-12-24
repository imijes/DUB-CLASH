// SPDX-License-Identifier: MPL-2.0
// Host checks for speech.c (the LPC callout voice): frames written here by hand, no baked words.
#include <stdio.h>
#include <string.h>
#include "../engine/speech.h"

static int fails;
#define CHECK(name, cond) do { if (cond) printf("ok %s\n", name); else { printf("FAIL %s (%s:%d)\n", name, __FILE__, __LINE__); fails++; } } while (0)
#define RATE 44100u
#define BLK  64u
#define MAXN 60000u

typedef struct { uint8_t b[600]; uint16_t n; } bw;
static void put(bw *w, uint32_t v, uint32_t nb) { while (nb--) { if ((v >> nb) & 1u) w->b[w->n >> 3] |= (uint8_t)(0x80u >> (w->n & 7u)); w->n++; } }
static const uint8_t KB[10] = { 5, 5, 4, 4, 4, 4, 4, 3, 3, 3 };
static void fv(bw *w, uint32_t e, uint32_t p, const uint8_t *k) { put(w, e, 4); put(w, 0, 1); put(w, p, 6); for (int i = 0; i < 10; i++) put(w, k[i], KB[i]); }
static void fu(bw *w, uint32_t e, const uint8_t *k) { put(w, e, 4); put(w, 0, 1); put(w, 0, 6); for (int i = 0; i < 4; i++) put(w, k[i], KB[i]); }
static void fr(bw *w, uint32_t e, uint32_t p) { put(w, e, 4); put(w, 1, 1); put(w, p, 6); }

static const uint8_t KV[10] = { 20, 18, 7, 9, 8, 6, 8, 3, 4, 3 };    // a vowel-ish filter
static const uint8_t KU[4]  = { 25, 10, 8, 8 };                       // a hiss
static const uint8_t KMAX[10] = { 31, 31, 15, 15, 15, 15, 15, 7, 7, 7 };
static const uint8_t KMIN[10] = { 0 };

static int16_t o[MAXN];
static uint32_t run(sc_speech *s, uint32_t maxn)   // render until quiet (or maxn); o[] holds it
{
    int32_t acc[BLK]; uint32_t n = 0;
    while (n < maxn && !sc_speech_quiet(s)) {
        memset(acc, 0, sizeof acc); sc_speech_render(s, acc, BLK);
        for (uint32_t i = 0; i < BLK && n < MAXN; i++) o[n++] = (int16_t)acc[i];
    }
    return n;
}
static int32_t peak(uint32_t a, uint32_t b) { int32_t m = 0; for (uint32_t i = a; i < b; i++) { int32_t v = o[i] < 0 ? -o[i] : o[i]; if (v > m) m = v; } return m; }
static int32_t maxstep(uint32_t a, uint32_t b) { int32_t m = 0; for (uint32_t i = a + 1; i < b; i++) { int32_t d = o[i] - o[i - 1]; d = d < 0 ? -d : d; if (d > m) m = d; } return m; }
static uint32_t fnv(uint32_t n) { uint32_t h = 2166136261u; for (uint32_t i = 0; i < n; i++) { h ^= (uint16_t)o[i]; h *= 16777619u; } return h; }

int main(void)
{
    static sc_speech s; bw a = { 0 }, x = { 0 }, y = { 0 };
    for (int i = 0; i < 20; i++) fv(&a, 12, 40, KV);
    for (int i = 0; i < 3; i++) fr(&a, 11, 42);
    for (int i = 0; i < 10; i++) fu(&a, 10, KU);
    put(&a, 0, 4); put(&a, 0, 4);                          // two silent frames
    for (int i = 0; i < 10; i++) fv(&a, 13, 30, KV);
    put(&a, 15, 4);                                        // stop
    const sc_speech_clip ca = { a.b, a.n, 0 };
    for (int i = 0; i < 10; i++) fv(&x, 14, 1, KMAX);       // the loudest, shortest period, the most resonant
    for (int i = 0; i < 10; i++) fv(&x, 14, 63, KMIN);
    put(&x, 15, 4);
    const sc_speech_clip cx = { x.b, x.n, 0 };
    fv(&y, 12, 40, KV); fv(&y, 12, 40, KV);
    const sc_speech_clip ct = { y.b, (uint16_t)(y.n - 5), 0 }; // cut mid-K, no stop frame

    sc_speech_init(&s, RATE);
    const sc_speech_clip c0 = { a.b, 0, 0 };
    sc_speech_say(&s, 0); sc_speech_say(&s, &c0);
    CHECK("speech: idle quiet, null / empty clip ignored", sc_speech_quiet(&s) && !s.hits);
    { int32_t acc[BLK]; for (uint32_t i = 0; i < BLK; i++) acc[i] = 100; sc_speech_render(&s, acc, BLK);
      int same = 1; for (uint32_t i = 0; i < BLK; i++) same &= acc[i] == 100;
      CHECK("speech: idle render leaves the bus alone", same); }

    sc_speech_say(&s, &ca);
    uint32_t n = run(&s, MAXN);
    uint32_t want = 45u * RATE / 100u;                     // 45 frames of 10 ms
    printf("     clip: %u samples (%u wanted), peak %d, max step %d\n", n, want, peak(0, n), maxstep(0, n));
    CHECK("speech: the clip ends by itself at its stop frame", sc_speech_quiet(&s) && n >= want && n <= want + 4u * SC_RAMP_LEN + 2u * BLK + 600u);
    CHECK("speech: audible, under the -11 dBFS cap", peak(0, n) > 1000 && peak(0, n) <= SC_SPEECH_PEAK);
    CHECK("speech: starts and ends without a click", (o[0] < 0 ? -o[0] : o[0]) < 64 && (o[n - 1] < 0 ? -o[n - 1] : o[n - 1]) < 64);
    CHECK("speech: no jumps (declicked, low-passed)", maxstep(0, n) < 2400);
    { int32_t sum = 0; uint32_t a0 = 2000u, a1 = 8000u; for (uint32_t i = a0; i < a1; i++) sum += o[i];
      int32_t mean = sum / (int32_t)(a1 - a0); printf("     voiced mean %d\n", mean);
      CHECK("speech: DC blocked", mean > -150 && mean < 150); }
    uint32_t h1 = fnv(n);
    sc_speech_init(&s, RATE); sc_speech_say(&s, &ca);
    CHECK("speech: deterministic (the same clip, the same samples)", run(&s, MAXN) == n && fnv(n) == h1);

    sc_speech_init(&s, RATE); sc_speech_say(&s, &ca);
    uint32_t m = run(&s, 4410u); sc_speech_stop(&s);
    uint32_t t = run(&s, MAXN);
    CHECK("speech: stop mid-word fades out quickly", sc_speech_quiet(&s) && t <= 4u * SC_RAMP_LEN + BLK);
    CHECK("speech: stop mid-word does not click", maxstep(0, t) < 2400 && (o[t - 1] < 0 ? -o[t - 1] : o[t - 1]) < 64);
    (void)m;

    sc_speech_init(&s, RATE); sc_speech_say(&s, &ca); run(&s, 4410u);
    int16_t last = o[4409]; sc_speech_say(&s, &ca); t = run(&s, 2000u);
    { int32_t d = o[0] - last; d = d < 0 ? -d : d;
      CHECK("speech: a re-say mid-word restarts without a click", s.hits == 2 && d < 2400 && maxstep(0, t) < 2400); }

    sc_speech_init(&s, RATE); sc_speech_say(&s, &ct); t = run(&s, MAXN);
    CHECK("speech: a cut clip (no stop frame) ends cleanly", sc_speech_quiet(&s) && t < 6000u && (o[t - 1] < 0 ? -o[t - 1] : o[t - 1]) < 64);

    sc_speech_init(&s, RATE); sc_speech_say(&s, &cx); t = run(&s, MAXN);
    printf("     extremes: peak %d, max step %d\n", peak(0, t), maxstep(0, t));
    CHECK("speech: extreme frames stay capped and end", sc_speech_quiet(&s) && peak(0, t) <= SC_SPEECH_PEAK);

    sc_speech_init(&s, RATE); sc_speech_say(&s, &ca); run(&s, 2000u); sc_speech_silence(&s);
    { int32_t acc[BLK] = { 0 }; sc_speech_render(&s, acc, BLK); int z = 1; for (uint32_t i = 0; i < BLK; i++) z &= !acc[i];
      CHECK("speech: silence is off now", sc_speech_quiet(&s) && z); }

    sc_speech_init(&s, RATE); sc_speech_set_level(&s, 0); sc_speech_say(&s, &ca); run(&s, 4000u);
    CHECK("speech: level 0 mutes (after its ramp)", peak(BLK, 4000u) == 0);

    {   /* a phrase's gain (the bake's level match): 1.5x is 1.5x the level, under the cap */
        sc_speech_init(&s, RATE); sc_speech_say(&s, &ca); uint32_t n1 = run(&s, MAXN); int32_t p1 = peak(0, n1);
        const sc_speech_clip cg = { a.b, a.n, 6144 };
        sc_speech_init(&s, RATE); sc_speech_say(&s, &cg); uint32_t n2 = run(&s, MAXN); int32_t p2 = peak(0, n2);
        printf("     gain 1.5: peak %d -> %d\n", p1, p2);
        CHECK("speech: a phrase's gain scales it (0 is unity), still capped", n1 == n2 && p2 * 100 >= p1 * 145 && p2 * 100 <= p1 * 155 && p2 <= SC_SPEECH_PEAK);
    }
    sc_speech_init(&s, 0); sc_speech_say(&s, &ca);
    CHECK("speech: no rate, nothing said", sc_speech_quiet(&s));
    printf(fails ? "speech: %d FAILED\n" : "speech: all ok\n", fails);
    return fails != 0;
}
