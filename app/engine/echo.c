// SPDX-License-Identifier: MPL-2.0
// The Space Echo: Bass Something 2's bs2_se.c (MPL-2.0, its own author's), ported 1:1 onto a struct (echo.h).
#include "echo.h"
#include "hot.h"

#define SP_RATE (0.5f * SC_ECHO_FS)   // the spring's own rate: all it says is under 2 kHz, so half
static const uint16_t SP_D[SC_ECHO_SPRINGS] = {832, 849, 870};   // the springs' round trips (37.7 .. 39.5 ms)
static const uint16_t SP_T[SC_ECHO_SPRINGS] = {150, 260, 350};   // where each is first heard (7, 12, 16 ms)
static const uint8_t SE_HEADS[SC_ECHO_MODES] = {1, 2, 4, 6, 1, 2, 4, 3, 6, 5, 7, 0};   // the modes' heads (bs2_se.c)
static const uint8_t DIV_N[SC_ECHO_NSYNC] = {0, 1, 1, 3, 1, 3, 2}, DIV_D[SC_ECHO_NSYNC] = {1, 4, 2, 4, 1, 2, 1};   // beats

// RBJ's cookbook (fmath.h's kinds); RAM code, as the tape's ticks redesign its filters
SC_HOT void sc_bq_set(sc_bq *q, int kind, float hz, float qf, float g, float rate)
{
    const float w0 = 6.2831853f * hz / rate, cs = fm_cosf(w0), sn = fm_sinf(w0);
    float a0, al = sn / (2.0f * qf);
    if (kind == SC_BQ_HP) {
        a0 = 1.0f + al;
        q->b0 = 0.5f * (1.0f + cs), q->b1 = -(1.0f + cs), q->b2 = q->b0;
        q->a1 = -2.0f * cs, q->a2 = 1.0f - al;
    } else if (kind < SC_BQ_LSHELF) {
        const int bp = kind == SC_BQ_BP;
        a0 = 1.0f + al;
        q->b0 = bp ? al : 0.5f * (1.0f - cs), q->b1 = bp ? 0.0f : 1.0f - cs, q->b2 = bp ? -al : q->b0;
        q->a1 = -2.0f * cs, q->a2 = 1.0f - al;
    } else {
        const float A = fm_db2lin(0.5f * g), s = 2.0f * fm_sqrtf(A) * sn * 0.70710678f, p = A + 1.0f, n = A - 1.0f;
        const float sg = kind == SC_BQ_LSHELF ? 1.0f : -1.0f;
        a0 = p + sg * n * cs + s;
        q->b0 = A * (p - sg * n * cs + s), q->b1 = sg * 2.0f * A * (n - sg * p * cs), q->b2 = A * (p - sg * n * cs - s);
        q->a1 = -sg * 2.0f * (n + sg * p * cs), q->a2 = p + sg * n * cs - s;
    }
    a0 = 1.0f / a0;
    q->b0 *= a0, q->b1 *= a0, q->b2 *= a0, q->a1 *= a0, q->a2 *= a0;
}
SC_HOT __attribute__((noinline)) static float bq(sc_bq *q, float x) { return sc_bq_tick(q, x); }   // one copy (RAM)

float sc_echo_target(const sc_echo *e)
{
    return (e->sync_ms > 0.0f ? e->sync_ms : SC_ECHO_SLOW_MS + (SC_ECHO_FAST_MS - SC_ECHO_SLOW_MS) * e->rate)
           * (SC_ECHO_FS / 1000.0f);
}
SC_HOT static float target(const sc_echo *e)   // (the RAM code's copy)
{
    return (e->sync_ms > 0.0f ? e->sync_ms : SC_ECHO_SLOW_MS + (SC_ECHO_FAST_MS - SC_ECHO_SLOW_MS) * e->rate)
           * (SC_ECHO_FS / 1000.0f);
}
SC_HOT static void lp_set(sc_echo *e, float m)   // the tape's high cut for head 1 at m samples (60, 118, 175 ms measured)
{
    const float ms = m * (1000.0f / SC_ECHO_FS);
    const float hz = 7050.0f + (ms > 118.0f ? 71.0f : 80.0f) * (118.0f - ms);
    const float q = 0.41f + (ms > 118.0f ? 0.0028f : 0.00155f) * (ms - 118.0f);
    sc_bq_set(&e->lp, SC_BQ_LP, fm_clampf(hz, 1500.0f, 14000.0f), q, 0.0f, SC_ECHO_FS);
    e->lp_m = m;
}
SC_HOT static void sync_set(sc_echo *e)   // TEMPO SYNC: the division's time folded into the motor's range
{
    e->sync_ms = 0.0f;
    if (e->sync == SC_ECHO_FREE || !e->bpm_x100) return;
    float ms = 6000000.0f / (float)e->bpm_x100 * (float)DIV_N[e->sync] / (float)DIV_D[e->sync];
    while (ms > SC_ECHO_SLOW_MS) ms *= 0.5f;
    while (ms < SC_ECHO_FAST_MS) ms *= 2.0f;
    e->sync_ms = ms;
}
SC_HOT static void rest(sc_echo *e)   // the filters' and the spring's states to 0, the motor where it's set
{
    e->h1 = e->h2 = e->hx = e->hx2 = 0.0f;
    e->lp.s1 = e->lp.s2 = e->lo.s1 = e->lo.s2 = e->hi.s1 = e->hi.s2 = 0.0f;
    e->m = e->d = target(e), e->dv = 0.0f;
    lp_set(e, e->m);
    for (uint32_t i = 0; i < SC_ECHO_SP_AP; i++) e->ap[i] = 0.0f;
    for (uint32_t i = 0; i < SC_ECHO_SPRINGS; i++)
        e->lap[i][0] = e->lap[i][1] = e->damp[i] = e->low[i] = e->lowx[i] = 0.0f;
    if (e->sp) for (uint32_t i = 0; i < SC_ECHO_SP_FLOATS; i++) e->sp[i] = 0.0f;
    e->shp.s1 = e->shp.s2 = e->slp.s1 = e->slp.s2 = e->sohp.s1 = e->sohp.s2 = e->solp.s1 = e->solp.s2 = 0.0f;
    e->sw = 0, e->sidle = SC_ECHO_SP_IDLE, e->sodd = 0, e->sx0 = e->sy0 = 0.0f;
}

int sc_echo_init(sc_echo *e, int16_t *buf, uint32_t len, uint32_t cap_bytes)
{
    if (!buf || len < 64u || len * 2u > cap_bytes) return 0;
    *e = (sc_echo){0};
    e->tape = buf; e->len = len;
    for (uint32_t i = 0; i < len; i++) buf[i] = 0;
    e->rate = 0.5f, e->vol = 0.5f, e->bass = 0.5f, e->treble = 0.5f, e->wow = 0.1f, e->spring = 0.5f, e->ig = 1.0f;
    e->heads = 1u; e->tone = 64u; e->sync = SC_ECHO_FREE; e->bpm_x100 = 12000u;
    e->send_set = 0; e->fb_set = SC_ECHO_FB_MAX / 2;   // INTENSITY 0.5 (bs2_se.c's)
    sc_ramp_set(&e->send, 0); sc_ramp_set(&e->fb, e->fb_set); sc_ramp_set(&e->hold, 0);
    SC_FAR(sc_bq_set)(&e->shp, SC_BQ_HP, 500.0f, 0.7f, 0.0f, SP_RATE);
    SC_FAR(sc_bq_set)(&e->slp, SC_BQ_LP, 1600.0f, 0.7f, 0.0f, SP_RATE);
    SC_FAR(sc_bq_set)(&e->sohp, SC_BQ_HP, 500.0f, 0.7f, 0.0f, SP_RATE);
    SC_FAR(sc_bq_set)(&e->solp, SC_BQ_LP, 1600.0f, 0.7f, 0.0f, SP_RATE);
    e->bass_at = e->treble_at = -1.0f;
    const float tr = SC_ECHO_FS / (float)SC_ECHO_STEP;   // the slow wow's noise and the flutter's
    SC_FAR(sc_bq_set)(&e->nw, SC_BQ_BP, 1.5f, 0.7f, 0.0f, tr);
    SC_FAR(sc_bq_set)(&e->nf, SC_BQ_BP, 7.0f, 1.0f, 0.0f, tr);
    SC_FAR(sc_bq_set)(&e->nw2, SC_BQ_LP, 3.0f, 0.7f, 0.0f, tr);
    SC_FAR(sc_bq_set)(&e->nf2, SC_BQ_LP, 14.0f, 0.7f, 0.0f, tr);
    e->rng = 22222u; e->quiet = 0xFFFFFFFFu;
    SC_FAR(rest)(e);
    e->asleep = 1;
    return 1;
}
void sc_echo_attach_spring(sc_echo *e, float *lines) { e->sp = lines; SC_FAR(rest)(e); }

void sc_echo_set_send(sc_echo *e, int16_t q15)
{
    e->send_set = (int16_t)sc_clamp32(q15, 0, SC_Q15_ONE);
    if (!e->push && e->send.target != e->send_set) sc_ramp_to(&e->send, e->send_set, SC_ECHO_RAMP);
}
void sc_echo_set_fb(sc_echo *e, int16_t q14)
{
    e->fb_set = (int16_t)sc_clamp32(q14, 0, SC_ECHO_FB_MAX);
    int16_t to = e->push && e->fb_set < SC_ECHO_FB_PUSH ? SC_ECHO_FB_PUSH : e->fb_set;
    if (e->fb.target != to) sc_ramp_to(&e->fb, to, SC_ECHO_RAMP);
}
void sc_echo_set_rate(sc_echo *e, uint8_t v) { e->rate = (float)(v & 127u) * (1.0f / 127.0f); }
void sc_echo_set_tone(sc_echo *e, uint8_t v) { e->tone = v & 127u; e->treble = (float)e->tone * (1.0f / 127.0f); }
void sc_echo_set_heads(sc_echo *e, uint8_t mask) { e->heads = mask & 7u; }
void sc_echo_set_mode(sc_echo *e, uint8_t mode)
{
    e->mode = mode < SC_ECHO_MODES ? mode : 0u;
    e->heads = SE_HEADS[e->mode]; e->sp_on = e->mode >= 4u;
}
void sc_echo_set_sync(sc_echo *e, uint8_t div) { e->sync = div < SC_ECHO_NSYNC ? div : SC_ECHO_FREE; SC_FAR(sync_set)(e); }
void sc_echo_push(sc_echo *e, int on)
{
    on = on != 0;
    if (on == e->push) return;
    e->push = (uint8_t)on;
    sc_ramp_to(&e->send, on ? SC_Q15_ONE : e->send_set, SC_ECHO_RAMP);
    sc_ramp_to(&e->fb, on && e->fb_set < SC_ECHO_FB_PUSH ? SC_ECHO_FB_PUSH : e->fb_set, SC_ECHO_FB_GLIDE);
}
void sc_echo_hold(sc_echo *e, int on)
{
    on = on != 0;
    if (on == e->held) return;
    e->held = (uint8_t)on;
    sc_ramp_to(&e->hold, on ? SC_Q15_ONE : 0, SC_ECHO_RAMP);
}
void sc_echo_release(sc_echo *e) { sc_echo_push(e, 0); sc_echo_hold(e, 0); }
void sc_echo_panic(sc_echo *e)
{
    e->push = e->held = 0; e->send_set = e->fb_set = 0;
    sc_ramp_set(&e->send, 0); sc_ramp_set(&e->fb, 0); sc_ramp_set(&e->hold, 0);
    e->clearing = 1; e->clr = 0; e->asleep = 0;
}
uint32_t sc_echo_clear_samples(const sc_echo *e) { return (e->len + SC_ECHO_CLEAR - 1u) / SC_ECHO_CLEAR + 32u; }
int sc_echo_cc(sc_echo *e, uint8_t cc, uint8_t v)
{
    const float u = (float)(v & 127u) * (1.0f / 127.0f);
    if (cc == SC_CC_ECHO_SEND) sc_echo_set_send(e, (int16_t)(v * 258));
    else if (cc == SC_CC_ECHO_RATE) sc_echo_set_rate(e, v);
    else if (cc == SC_CC_ECHO_FB) sc_echo_set_fb(e, (int16_t)(v * SC_ECHO_FB_MAX / 127));
    else if (cc == SC_CC_ECHO_HEADS) sc_echo_set_heads(e, (uint8_t)(v >> 4));
    else if (cc == SC_CC_ECHO_PUSH) sc_echo_push(e, v >= 64u);
    else if (cc == SC_CC_ECHO_HOLD) sc_echo_hold(e, v >= 64u);
    else if (cc == SC_CC_ECHO_SYNC) sc_echo_set_sync(e, (uint8_t)(v < 16u ? SC_ECHO_FREE : 1u + (v - 16u) * 6u / 112u));
    else if (cc == SC_CC_ECHO_VOL) e->vol = u;
    else if (cc == SC_CC_ECHO_INPUT) e->ig = fm_exp2f(4.0f * u - 2.0f);
    else if (cc == SC_CC_ECHO_BASS) e->bass = u;
    else if (cc == SC_CC_ECHO_TREBLE) sc_echo_set_tone(e, v);
    else if (cc == SC_CC_ECHO_WOW) e->wow = u;
    else if (cc == SC_CC_ECHO_SPRING) e->spring = u;
    else if (cc == SC_CC_ECHO_MODE) sc_echo_set_mode(e, (uint8_t)((v & 127u) * SC_ECHO_MODES >> 7));
    else return 0;
    return 1;
}

// a playback head d samples behind the record head: straight between the tape's two samples
SC_HOT __attribute__((noinline)) static float head(const sc_echo *e, float d)
{
    float p = (float)e->w - d;
    if (p < 0.0f) p += (float)e->len;
    const uint32_t b = (uint32_t)(int32_t)p, c = b + 1u >= e->len ? b + 1u - e->len : b + 1u;
    const float f = p - (float)b;
    return (float)e->tape[b] + f * (float)(e->tape[c] - e->tape[b]);
}
// every SC_ECHO_STEP samples: the motor, the wobble, and the filters the motor and knobs move
SC_HOT static void tick(sc_echo *e)
{
    e->m += (target(e) - e->m) * (1.0f - fm_expf(-(float)SC_ECHO_STEP / (SC_ECHO_MOTOR_S * SC_ECHO_FS)));
    e->rng = e->rng * 1664525u + 1013904223u;
    const float n = (float)(int32_t)e->rng * (1.0f / 2147483648.0f);
    const float u = e->wow * e->wow * (SC_ECHO_WOW_U * bq(&e->nw2, bq(&e->nw, n)) + SC_ECHO_FLUT_U * bq(&e->nf2, bq(&e->nf, n)));
    e->dv = (e->m * (1.0f + fm_clampf(u, -SC_ECHO_WOW_MAX, SC_ECHO_WOW_MAX)) - e->d) * (1.0f / (float)SC_ECHO_STEP);
    if (fm_fabsf(e->m - e->lp_m) > 0.0002f * SC_ECHO_FS) lp_set(e, e->m);   // a fifth of a millisecond's move
    if (e->bass != e->bass_at)
        sc_bq_set(&e->lo, SC_BQ_LSHELF, SC_ECHO_BASS_HZ, 0.0f, (2.0f * e->bass - 1.0f) * SC_ECHO_SHELF_DB, SC_ECHO_FS), e->bass_at = e->bass;
    if (e->treble != e->treble_at)
        sc_bq_set(&e->hi, SC_BQ_HSHELF, SC_ECHO_TREB_HZ, 0.0f, (2.0f * e->treble - 1.0f) * SC_ECHO_SHELF_DB, SC_ECHO_FS), e->treble_at = e->treble;
    sc_bq_flush(&e->lp); sc_bq_flush(&e->lo); sc_bq_flush(&e->hi);
    e->h1 = fm_flush(e->h1), e->h2 = fm_flush(e->h2);
}
// the spring's states flushed (no denormals as its tail dies): every SC_ECHO_STEP samples while it plays
SC_HOT static void sp_flush(sc_echo *e)
{
    for (uint32_t k = 0; k < SC_ECHO_SP_AP; k++) e->ap[k] = fm_flush(e->ap[k]);
    for (uint32_t k = 0; k < SC_ECHO_SPRINGS; k++) {
        e->damp[k] = fm_flush(e->damp[k]), e->low[k] = fm_flush(e->low[k]);
        e->lap[k][0] = fm_flush(e->lap[k][0]), e->lap[k][1] = fm_flush(e->lap[k][1]);
    }
    sc_bq_flush(&e->shp); sc_bq_flush(&e->slp); sc_bq_flush(&e->sohp); sc_bq_flush(&e->solp);
}
// (a + z^-1) / (1 + a z^-1) at the spring's rate: z^-2 at the tape's
SC_AI float sp_ap(float *r, float x) { const float o = *r, v = x - SC_ECHO_SP_A * o; *r = v; return SC_ECHO_SP_A * v + o; }
// The RE-201's three-spring tank, a sample at its rate: each spring a loop of SP_D samples, heard first at SP_T and
// then each time round; two stretched all-passes in each loop and a chain of them before smear every pass into the
// spring's chirp (Valimaki, Parker and Abel 2010), a one-pole in each loop its damping, band passes in and out
// (500 Hz .. 2 kHz, measured)
SC_HOT static float sp_run(sc_echo *e, float x)
{
    const float la = 1.0f / (1.0f + 6.2831853f * SC_ECHO_SP_LOW_HZ / SP_RATE);
    float out = 0.0f;
    x = bq(&e->slp, bq(&e->shp, x));
    for (uint32_t k = 0; k < SC_ECHO_SP_AP; k++) x = sp_ap(&e->ap[k], x);
    for (uint32_t k = 0; k < SC_ECHO_SPRINGS; k++) {
        float *l = e->sp + k * SC_ECHO_SP_LEN;
        const uint32_t w = e->sw, rd = w >= SP_D[k] ? w - SP_D[k] : w + SC_ECHO_SP_LEN - SP_D[k];
        const uint32_t t = w >= SP_T[k] ? w - SP_T[k] : w + SC_ECHO_SP_LEN - SP_T[k];
        const float fb = sp_ap(&e->lap[k][1], sp_ap(&e->lap[k][0], l[rd]));
        e->damp[k] += (fb - e->damp[k]) * SC_ECHO_SP_DAMP;
        e->low[k] = la * (e->low[k] + e->damp[k] - e->lowx[k]), e->lowx[k] = e->damp[k];
        l[w] = x + SC_ECHO_SP_G * e->low[k];
        out += l[t];
    }
    e->sw = e->sw + 1u >= SC_ECHO_SP_LEN ? 0u : e->sw + 1u;
    if (!(e->sw & (SC_ECHO_STEP - 1u))) sp_flush(e);
    return bq(&e->solp, bq(&e->sohp, out));
}
// the spring's next sample: a pair's average in at half the rate, straight lines between its outputs
SC_AI float sp_next(sc_echo *e, float x)
{
    if ((e->sodd ^= 1u) != 0u) { e->sx0 = x; return e->sy0; }
    const float y = sp_run(e, 0.5f * (e->sx0 + x)), o = 0.5f * (e->sy0 + y);
    e->sy0 = y;
    return o;
}
// the tape's next sample from the input x: the heads, the loop (fb: its gain), the record (hg: HOLD's crossfade)
SC_HOT static float tape_next(sc_echo *e, float x, float fb, int16_t hg)
{
    const float a = 1.0f / (1.0f + 6.2831853f * SC_ECHO_LOW_HZ / SC_ECHO_FS);
    const uint32_t heads = e->heads;
    const float lim = (float)(e->len - 3u);                  // (a tape under SC_ECHO_MIN_LEN: the heads held on it)
    float sum = 0.0f, dmax;
    if (!e->step--) tick(e), e->step = SC_ECHO_STEP - 1u;
    e->d += e->dv;
    dmax = fm_minf(e->d, lim);
    if (heads & 1u) sum += head(e, dmax);
    if (heads & 2u) sum += head(e, dmax = fm_minf(e->d * SC_ECHO_HEAD2, lim));
    if (heads & 4u) sum += head(e, dmax = fm_minf(e->d * SC_ECHO_HEAD3, lim));
    e->h1 = a * (e->h1 + sum - e->hx), e->hx = sum;          // the tape's low cut,
    e->h2 = a * (e->h2 + e->h1 - e->hx2), e->hx2 = e->h1;
    sum = bq(&e->lp, e->h2);                                 // and its high cut
    x += SC_ECHO_ASYM * fm_fabsf(x);
    float rec = SC_ECHO_SAT * fm_tanhf((x + sum * fb) * (1.0f / SC_ECHO_SAT));
    e->quiet = fm_fabsf(rec) < 0.5f ? e->quiet + 1u : 0u;
    int16_t r = sc_f16(rec);
    if (hg) {                                                // HOLD: the record head copies the longest tap
        uint32_t back = (uint32_t)dmax, at = e->w >= back ? e->w - back : e->w + e->len - back;
        const int16_t copy = e->tape[at];
        r = hg >= SC_Q15_ONE ? copy : (int16_t)(r + (((int32_t)copy - r) * hg >> 15));
        if (copy) e->quiet = 0;
    }
    e->tape[e->w] = r;
    e->w = e->w + 1u >= e->len ? 0u : e->w + 1u;
    sum *= 3.5f * e->vol * e->vol;                           // ECHO VOLUME: 64 puts a head 2.4 dB under the dry
    return bq(&e->hi, bq(&e->lo, sum));
}

SC_HOT void sc_echo_process(sc_echo *e, const int16_t *dry, int16_t *wet, uint32_t n)
{
    if (e->clearing) {                                       // a panic: the tape cleared, nothing out
        for (uint32_t k = 0; k < n * SC_ECHO_CLEAR && e->clr < e->len; k++) e->tape[e->clr++] = 0;
        if (e->clr >= e->len) { e->clearing = 0; e->quiet = 0xFFFFFFFFu; rest(e); e->asleep = 1; }
        for (uint32_t i = 0; i < n; i++) wet[i] = 0;
        return;
    }
    sync_set(e);                                             // the tempo may have moved
    const int still = !e->send.target && sc_ramp_done(&e->send) && !e->push && !e->held && sc_ramp_done(&e->hold);
    if (e->asleep) {
        if (still) { e->m = e->d = target(e), e->dv = 0.0f; for (uint32_t i = 0; i < n; i++) wet[i] = 0; return; }
        e->asleep = 0;
    }
    for (uint32_t i = 0; i < n; i++) {
        const float x = (float)dry[i] * (float)sc_ramp_next(&e->send) * (1.0f / 32768.0f) * e->ig;
        const float fb = (float)sc_ramp_next(&e->fb) * (1.0f / (float)SC_ECHO_FB_ONE);
        const int16_t hg = sc_ramp_next(&e->hold);
        const int on = fm_fabsf(x) >= 0.5f;
        float out = 0.0f;
        if (e->heads && (on || e->quiet < e->len || hg)) out = tape_next(e, x, fb, hg);
        else e->m = e->d = target(e), e->dv = 0.0f;         // the tape asleep (or stopped): the motor where it's set
        if (e->sp && e->sp_on && e->spring > 0.0f) {
            e->sidle = on ? 0u : e->sidle + (e->sidle < SC_ECHO_SP_IDLE);
            if (e->sidle < SC_ECHO_SP_IDLE) out += sp_next(e, x) * (SC_ECHO_SP_GAIN * e->spring * e->spring);
        }
        wet[i] = sc_f16(out);
    }
    if (still && sc_echo_tape_idle(e) && sc_echo_spring_idle(e)) e->asleep = 1;   // silent: asleep (exact zeros)
}
