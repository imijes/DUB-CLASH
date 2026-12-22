// SPDX-License-Identifier: MPL-2.0
// The RE-201's spring tank: Bass Something 2's se_spring_run / se_spring_next (bs2_se.c), ported onto a struct.
#include "tank.h"
#include "hot.h"

static const uint16_t SP_D[SC_TANK_SPRINGS] = {832, 849, 870};   // the springs' round trips
static const uint16_t SP_T[SC_TANK_SPRINGS] = {150, 260, 350};   // where each is first heard

SC_HOT void sc_tank_clear(sc_tank *t)
{
    for (uint32_t i = 0; i < SC_TANK_AP; i++) t->ap[i] = 0.0f;
    for (uint32_t i = 0; i < SC_TANK_SPRINGS; i++) t->lap[i][0] = t->lap[i][1] = t->damp[i] = t->low[i] = t->lowx[i] = 0.0f;
    if (t->l) for (uint32_t i = 0; i < SC_TANK_FLOATS; i++) t->l[i] = 0.0f;
    t->hp.s1 = t->hp.s2 = t->lp.s1 = t->lp.s2 = t->ohp.s1 = t->ohp.s2 = t->olp.s1 = t->olp.s2 = 0.0f;
    t->w = t->odd = 0; t->x0 = t->y0 = 0.0f;
}
void sc_tank_voice(sc_tank *t, float a, float g, float tone_hz)
{
    t->a = a; t->g = g;
    SC_FAR(sc_bq_set)(&t->olp, SC_BQ_LP, tone_hz, 0.7f, 0.0f, SC_TANK_FS);
}
void sc_tank_init(sc_tank *t, float *lines)
{
    t->l = lines;
    SC_FAR(sc_bq_set)(&t->hp, SC_BQ_HP, 500.0f, 0.7f, 0.0f, SC_TANK_FS);
    SC_FAR(sc_bq_set)(&t->lp, SC_BQ_LP, 1600.0f, 0.7f, 0.0f, SC_TANK_FS);
    SC_FAR(sc_bq_set)(&t->ohp, SC_BQ_HP, 500.0f, 0.7f, 0.0f, SC_TANK_FS);
    sc_tank_voice(t, SC_TANK_A, SC_TANK_G, SC_TANK_TONE_HZ);
    SC_FAR(sc_tank_clear)(t);
}
SC_HOT __attribute__((noinline)) static float bq(sc_bq *q, float x) { return sc_bq_tick(q, x); }   // one copy (RAM)
SC_HOT static void flush(sc_tank *t)   // no denormals as its tail dies: every 32 of its samples
{
    for (uint32_t k = 0; k < SC_TANK_AP; k++) t->ap[k] = fm_flush(t->ap[k]);
    for (uint32_t k = 0; k < SC_TANK_SPRINGS; k++) {
        t->damp[k] = fm_flush(t->damp[k]), t->low[k] = fm_flush(t->low[k]);
        t->lap[k][0] = fm_flush(t->lap[k][0]), t->lap[k][1] = fm_flush(t->lap[k][1]);
    }
    sc_bq_flush(&t->hp); sc_bq_flush(&t->lp); sc_bq_flush(&t->ohp); sc_bq_flush(&t->olp);
}
// (a + z^-1) / (1 + a z^-1) at its rate: z^-2 at the app's
FM_AI float ap1(float a, float *r, float x) { const float o = *r, v = x - a * o; *r = v; return a * v + o; }
SC_HOT static float run(sc_tank *t, float x)   // a sample at its rate
{
    const float la = 1.0f / (1.0f + 6.2831853f * SC_TANK_LOW_HZ / SC_TANK_FS), a = t->a;
    float out = 0.0f;
    x = bq(&t->lp, bq(&t->hp, x));
    for (uint32_t k = 0; k < SC_TANK_AP; k++) x = ap1(a, &t->ap[k], x);
    for (uint32_t k = 0; k < SC_TANK_SPRINGS; k++) {
        float *l = t->l + k * SC_TANK_LEN;
        const uint32_t w = t->w, rd = w >= SP_D[k] ? w - SP_D[k] : w + SC_TANK_LEN - SP_D[k];
        const uint32_t tp = w >= SP_T[k] ? w - SP_T[k] : w + SC_TANK_LEN - SP_T[k];
        const float fb = ap1(a, &t->lap[k][1], ap1(a, &t->lap[k][0], l[rd]));
        t->damp[k] += (fb - t->damp[k]) * SC_TANK_DAMP;
        t->low[k] = la * (t->low[k] + t->damp[k] - t->lowx[k]), t->lowx[k] = t->damp[k];
        l[w] = x + t->g * t->low[k];
        out += l[tp];
    }
    t->w = t->w + 1u >= SC_TANK_LEN ? 0u : t->w + 1u;
    if (!(t->w & 31u)) flush(t);
    return bq(&t->olp, bq(&t->ohp, out));
}
SC_HOT float sc_tank_next(sc_tank *t, float x)
{
    if ((t->odd ^= 1u) != 0u) { t->x0 = x; return t->y0; }
    const float y = run(t, 0.5f * (t->x0 + x)), o = 0.5f * (t->y0 + y);
    t->y0 = y;
    return o;
}
