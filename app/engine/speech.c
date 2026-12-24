// SPDX-License-Identifier: MPL-2.0
#include "speech.h"
#include "hot.h"

#ifdef SC_SPEECH_HDR
#include SC_SPEECH_HDR      // a local bake: sc_call_clips[SC_CALL_N] (sc_speech_call, designated by id) and SC_CALL_BYTES
#else
static const sc_speech_call sc_call_clips[SC_CALL_N];   // none baked: every callout a no-op
#define SC_CALL_BYTES 0u
#endif
_Static_assert(SC_CALL_BYTES <= SC_SPEECH_ROM_CAP, "baked callouts exceed SC_SPEECH_ROM_CAP");
_Static_assert(sizeof sc_call_clips / sizeof sc_call_clips[0] == SC_CALL_N, "callout table: one entry an id");
#ifdef SC_SPEECH_TEST
static const sc_speech_call *sp_calls = sc_call_clips;    // host tests only: a fixture bound for a test, then unbound
void sc_speech_test_table(const sc_speech_call *t) { sp_calls = t ? t : sc_call_clips; }
#define SP_CALLS sp_calls
#else
#define SP_CALLS sc_call_clips
#endif

// The TMS5220's coding tables, from MAME src/devices/sound/tms5110r.hxx (BSD-3-Clause; copyright-holders Frank
// Palazzolo, Couriersud, Jonathan Gevaryahu): energy, pitch period (8 kHz samples), K1..K10 (Q9), the voiced
// excitation's chirp (its nonzero head; the rest of the period is 0).
static const uint8_t SP_ENERGY[16] = { 0, 1, 2, 3, 4, 6, 8, 11, 16, 23, 33, 47, 63, 85, 114, 0 };
static const uint8_t SP_PITCH[64] = {
      0,  15,  16,  17,  18,  19,  20,  21,  22,  23,  24,  25,  26,  27,  28,  29,
     30,  31,  32,  33,  34,  35,  36,  37,  38,  39,  40,  41,  42,  44,  46,  48,
     50,  52,  53,  56,  58,  60,  62,  65,  68,  70,  72,  76,  78,  80,  84,  86,
     91,  94,  98, 101, 105, 109, 114, 118, 122, 127, 132, 137, 142, 148, 153, 159 };
static const uint8_t SP_KBITS[SC_SPEECH_K] = { 5, 5, 4, 4, 4, 4, 4, 3, 3, 3 };
static const uint8_t SP_KOFF[SC_SPEECH_K]  = { 0, 32, 64, 80, 96, 112, 128, 144, 152, 160 };
static const int16_t SP_KTAB[168] = {
    -501, -498, -497, -495, -493, -491, -488, -482, -478, -474, -469, -464, -459, -452, -445, -437,   // K1
    -412, -380, -339, -288, -227, -158,  -81,   -1,   80,  157,  226,  287,  337,  379,  411,  436,
    -328, -303, -274, -244, -211, -175, -138,  -99,  -59,  -18,   24,   64,  105,  143,  180,  215,   // K2
     248,  278,  306,  331,  354,  374,  392,  408,  422,  435,  445,  455,  463,  470,  476,  506,
    -441, -387, -333, -279, -225, -171, -117,  -63,   -9,   45,   98,  152,  206,  260,  314,  368,   // K3
    -328, -273, -217, -161, -106,  -50,    5,   61,  116,  172,  228,  283,  339,  394,  450,  506,   // K4
    -328, -282, -235, -189, -142,  -96,  -50,   -3,   43,   90,  136,  182,  229,  275,  322,  368,   // K5
    -256, -212, -168, -123,  -79,  -35,   10,   54,   98,  143,  187,  232,  276,  320,  365,  409,   // K6
    -308, -260, -212, -164, -117,  -69,  -21,   27,   75,  122,  170,  218,  266,  314,  361,  409,   // K7
    -256, -161,  -66,   29,  124,  219,  314,  409,                                                   // K8
    -256, -176,  -96,  -15,   65,  146,  226,  307,                                                   // K9
    -205, -132,  -59,   14,   87,  160,  234,  307 };                                                 // K10
#define SP_CHIRP_N 21u
static const int8_t SP_CHIRP[SP_CHIRP_N] = {
    0x00, 0x03, 0x0f, 0x28, 0x4c, 0x6c, 0x71, 0x50, 0x25, 0x26, 0x4c, 0x44, 0x1a, 0x32, 0x3b, 0x13,
    0x37, 0x1a, 0x25, 0x1f, 0x1d };
#define SP_STEP_LEN (SC_SPEECH_FRAME / SC_SPEECH_SUB)   // 8 kHz samples a glide step
#define SP_DC_R     32604                               // Q15: the DC blocker's pole (~0.995, ~6 Hz at 8 kHz)

SC_AI int32_t sp_clamp16(int32_t x) { return x > 32767 ? 32767 : x < -32767 ? -32767 : x; }

SC_HOT static int32_t sp_rd(sc_speech *s, uint32_t n)   // the next n bits, MSB first; -1 past the clip's end
{
    if (s->pos + n > s->c->nbits) return -1;
    int32_t v = 0;
    for (uint32_t i = 0; i < n; i++, s->pos++) v = (v << 1) | ((s->c->bits[s->pos >> 3] >> (7u - (s->pos & 7u))) & 1);
    return v;
}

SC_HOT static void sp_glide(sc_speech *s)   // the steps to the targets (set at a frame's start)
{
    for (uint32_t i = 0; i < SC_SPEECH_K; i++) s->kd[i] = (int16_t)((s->kt[i] - s->k[i]) / (int32_t)SC_SPEECH_SUB);
    s->ed = (int16_t)((s->et - s->e) / (int32_t)SC_SPEECH_SUB);
    s->pd = (int16_t)((s->pt - s->p) / (int32_t)SC_SPEECH_SUB);
}

SC_HOT static void sp_end(sc_speech *s, uint16_t len)   // no more frames: the energy glides out, the envelope too
{
    s->stopping = 1; s->et = 0; sp_glide(s);
    sc_ramp_to(&s->env, 0, len);
}

SC_HOT static void sp_frame(sc_speech *s)   // read the next frame and set its targets
{
    int32_t e = sp_rd(s, 4);
    if (e < 0 || e == 15) { sp_end(s, 4u * SC_RAMP_LEN); return; }
    if (e == 0) { s->et = 0; sp_glide(s); return; }   // silence: the filter and pitch held
    int32_t r = sp_rd(s, 1), p = sp_rd(s, 6);
    if (r < 0 || p < 0) { sp_end(s, 4u * SC_RAMP_LEN); return; }
    int jump = !s->et || (s->pt != 0) != (p != 0);    // out of silence or across a voicing change: no glide
    if (!r) {
        uint32_t nk = p ? SC_SPEECH_K : 4u;           // unvoiced: K1..K4 only
        for (uint32_t i = 0; i < SC_SPEECH_K; i++) {
            int32_t q = 0;
            if (i < nk) { q = sp_rd(s, SP_KBITS[i]); if (q < 0) { sp_end(s, 4u * SC_RAMP_LEN); return; } q = SP_KTAB[SP_KOFF[i] + q] * 64; }
            s->kt[i] = (int16_t)q;
        }
    }
    s->et = (int16_t)(SP_ENERGY[e] << 4); s->pt = (int16_t)(SP_PITCH[p] << 4);
    if (jump) { for (uint32_t i = 0; i < SC_SPEECH_K; i++) s->k[i] = s->kt[i]; s->p = s->pt; s->pcount = 0; }
    sp_glide(s);
}

SC_HOT static int32_t sp_next(sc_speech *s)   // one 8 kHz sample
{
    if (!s->left) {
        if (s->sub == SC_SPEECH_SUB) { if (!s->stopping) sp_frame(s); s->sub = 0; }
        if (++s->sub == SC_SPEECH_SUB) {   // the frame's last step lands exactly on its targets
            for (uint32_t i = 0; i < SC_SPEECH_K; i++) s->k[i] = s->kt[i];
            s->e = s->et; s->p = s->pt;
        } else {
            for (uint32_t i = 0; i < SC_SPEECH_K; i++) s->k[i] = (int16_t)(s->k[i] + s->kd[i]);
            s->e = (int16_t)(s->e + s->ed); s->p = (int16_t)(s->p + s->pd);
        }
        s->left = SP_STEP_LEN;
    }
    s->left--;
    int32_t x;
    if (s->p) {   // voiced: a chirp each period
        x = s->pcount < SP_CHIRP_N ? SP_CHIRP[s->pcount] : 0;
        if (++s->pcount >= (uint16_t)(s->p >> 4)) s->pcount = 0;
    } else {      // unvoiced: noise
        s->lfsr = (uint16_t)((s->lfsr >> 1) ^ ((s->lfsr & 1u) ? 0xB400u : 0u));
        x = (s->lfsr & 1u) ? 64 : -64;
    }
    int32_t u = (x * s->e) >> 4;   // |u| <= 127 * 1824 / 16 (14478): the lattice's headroom past it, clamped
    for (int i = (int)SC_SPEECH_K - 1; i >= 0; i--) {
        u = sp_clamp16(u - ((s->k[i] * s->b[i]) >> 15));
        if (i < (int)SC_SPEECH_K - 1) s->b[i + 1] = (int16_t)sp_clamp16(s->b[i] + ((s->k[i] * u) >> 15));
    }
    s->b[0] = (int16_t)u;
    int32_t y = sp_clamp16(u - s->dcx + ((SP_DC_R * s->dcy) >> 15));
    s->dcx = u; s->dcy = y;
    return y;
}

void sc_speech_init(sc_speech *s, uint32_t rate)
{
    *s = (sc_speech){ .lfsr = 0xACE1u, .sub = SC_SPEECH_SUB };
    if (rate > SC_SPEECH_RATE) {
        s->step = (SC_SPEECH_RATE << 16) / rate;
        uint32_t w = 720604500u / rate;   // 2 pi 3500 Hz / rate, Q15: the low-pass a = w / (1 + w)
        s->lpa = (int32_t)(w * 32768u / (32768u + w));
    }
    sc_ramp_set(&s->env, 0); sc_ramp_set(&s->level, SC_Q15_ONE);
}

void sc_speech_say(sc_speech *s, const sc_speech_clip *c)
{
    if (!c || !c->bits || !c->nbits || !s->step) return;
    if (!s->c) { for (uint32_t i = 0; i < SC_SPEECH_K; i++) s->b[i] = s->k[i] = 0; s->e = s->et = 0; s->dcx = s->dcy = 0; }   // idle: from rest
    s->c = c; s->pos = 0; s->sub = SC_SPEECH_SUB; s->left = 0; s->stopping = 0; s->hits++;
    const int32_t g = ((int32_t)SC_SPEECH_GAIN * (c->gain ? c->gain : 4096)) >> 12;   // the phrase's own gain (still capped)
    sc_ramp_to(&s->env, (int16_t)(g > SC_Q15_ONE ? SC_Q15_ONE : g), SC_RAMP_LEN);   // from the level now: a re-say does not click
}
static uint32_t sp_phrases(uint8_t id)   // a callout's baked phrases (the first ones)
{
    uint32_t n = 0;
    if (id && id < SC_CALL_N) while (n < SC_CALL_VARIANTS && SP_CALLS[id][n].bits && SP_CALLS[id][n].nbits) n++;
    return n;
}
int sc_speech_baked(uint8_t id) { return sp_phrases(id) != 0; }
uint32_t sc_speech_phrases(uint8_t id) { return sp_phrases(id); }
int sc_speech_say_phrase(sc_speech *s, uint8_t id, uint32_t v)
{
    if (v >= sp_phrases(id) || !s->step) return 0;
    sc_speech_say(s, &SP_CALLS[id][v]); return 1;
}
int sc_speech_fire(sc_speech *s, uint8_t id)   // one phrase at random (the noise's LFSR: deterministic), not the last again
{
    const uint32_t n = sp_phrases(id);
    if (!n || !s->step) return 0;
    s->lfsr = (uint16_t)((s->lfsr >> 1) ^ ((s->lfsr & 1u) ? 0xB400u : 0u));
    uint32_t v = (uint32_t)(s->lfsr >> 3) % n;
    if (n > 1u && v + 1u == s->vlast[id]) v = (v + 1u) % n;
    s->vlast[id] = (uint8_t)(v + 1u);
    sc_speech_say(s, &SP_CALLS[id][v]); return 1;
}
void sc_speech_stop(sc_speech *s) { if (s->c && !s->stopping) SC_FAR(sp_end)(s, 4u * SC_RAMP_LEN); }   // cold XIP to RAM code: through SC_FAR
void sc_speech_silence(sc_speech *s) { sc_ramp_set(&s->env, 0); s->c = 0; s->stopping = 0; }
void sc_speech_set_level(sc_speech *s, int16_t q15) { sc_ramp_to(&s->level, q15 < 0 ? 0 : q15, SC_RAMP_LEN); }
int  sc_speech_quiet(const sc_speech *s) { return !s->c; }

SC_HOT void sc_speech_render(sc_speech *s, int32_t *acc, uint32_t n)
{
    if (!s->c) return;
    for (uint32_t i = 0; i < n; i++) {
        s->ph += s->step;
        if (s->ph >= 65536u) { s->ph -= 65536u; s->prev = s->cur; s->cur = sp_next(s); }
        int32_t y = s->prev + (((s->cur - s->prev) * (int32_t)(s->ph >> 1)) >> 15);
        s->lp += ((y - s->lp) * s->lpa) >> 15;
        int32_t v = (s->lp * sc_ramp_next(&s->env)) >> 15;
        v = v > SC_SPEECH_PEAK ? SC_SPEECH_PEAK : v < -SC_SPEECH_PEAK ? -SC_SPEECH_PEAK : v;
        acc[i] += (v * sc_ramp_next(&s->level)) >> 15;
        if (s->stopping && sc_ramp_done(&s->env)) { s->c = 0; s->prev = s->cur = s->lp = 0; break; }
    }
}
