// SPDX-License-Identifier: MPL-2.0
#include "siren.h"
#include "hot.h"

#define Q23 (32767 << 8)                  // the envelopes' full scale
#define FAST_LEN 64                       // samples: a stepped manual move (B, C, D), ~1.5 ms
#define GATE_LEN 88                       // samples: the key's edges (C's beeps, a tone change), ~2 ms
static const uint8_t  NOTE[SC_SIREN_TUNES] = SC_SIREN_NOTES;
static const uint16_t HZ100[SC_SIREN_LFOS] = SC_SIREN_HZ100;
static const uint8_t  SYNC_T[SC_SIREN_LFOS] = SC_SIREN_SYNC_TICKS;
static const int16_t  DEPTH[SC_SIREN_MODES] = {32767, 32767, 0, 16384};    // the swing at full LFO: an octave, a fifth
static const int16_t  DOWN[SC_SIREN_MODES]  = {-16384, 0, 0, -21845};      // MANUAL's DOWN (A, D): an octave / a fifth under
#define WOBBLE 6000                       // I's triangle wobble, Q15 of the pitch: about +-3 semitones
#define FALL_MS 1000u                     // I's octave fall
#define REL_MAX (Q23 / 8)                 // a lickshot level's fall, a control step at most (to 0 in ~3 ms: no click)
#define SQUEEZE 973u                      // a shot squeezed into 95 % of the LFO's cycle: (inc >> 6) x len / 973
// The lickshots' breakpoints: ms, the pitch (Q12 of TUNE's), the tone's and the noise's levels (/255), linear between
typedef struct { uint16_t ms, ratio; uint8_t tone, nz; } shot_pt;
typedef struct { uint16_t len, loop, hold; uint8_t n; shot_pt p[10]; } shot_def;   // loop: the table repeats (F's
                                          // shots) for len; hold: MANUAL holds the time here while the trigger is on
static const shot_def SHOT[4] = {
    { 180, 0, 0, 6, { {0, 16384, 255, 60}, {15, 11000, 255, 0}, {40, 6500, 230, 0}, {90, 3500, 170, 0},
                      {140, 2600, 90, 0}, {180, 2048, 0, 0} } },                                  // E LASER: 4 x -> 0.5 x
    { 400, 62, 0, 5, { {0, 4096, 255, 255}, {6, 3300, 230, 150}, {18, 2200, 150, 30}, {40, 1700, 50, 0},
                       {62, 1500, 0, 0} } },                                                     // F GUN: a shot, 16 /s
    { 1000, 0, 300, 7, { {0, 5660, 0, 0}, {20, 5551, 240, 0}, {130, 4581, 240, 0}, {250, 4096, 240, 0},
                         {300, 4096, 240, 0}, {880, 4096, 240, 0}, {1000, 4060, 0, 0} } },         // G HORN: 420/304 down
    { 1800, 0, 0, 10, { {0, 16425, 0, 255}, {20, 16425, 0, 0}, {60, 16384, 255, 0}, {100, 11305, 128, 0},
                        {200, 9503, 118, 0}, {500, 8602, 60, 0}, {1000, 7864, 42, 0}, {1250, 7373, 29, 0},
                        {1550, 6963, 16, 0}, {1800, 6799, 0, 0} } },                              // H RICO: 2 kHz at G4 + 4.25
};
#define HORN_RATIO2 8210u                 // G's second pulse: an octave up, a hair sharp (Q12)
#define HORN_LP 14000                     // G's one-pole low-pass, Q15 (~3 kHz)

static void retune(sc_siren *s)           // TUNE's note and FINE's quarter semitones: between two notes' increments
{
    const int32_t q = (int32_t)NOTE[s->tune] * 4 + s->fine;
    const uint32_t a = sc_pitch_inc(s->tab, (uint8_t)(q >> 2)), b = sc_pitch_inc(s->tab, (uint8_t)((q >> 2) + 1));
    s->base = a + (((b - a) * (uint32_t)(q & 3)) >> 2);
}

void sc_siren_init(sc_siren *s, const uint32_t *tab, uint32_t rate)
{
    *s = (sc_siren){ .tab = tab, .tune = SC_SIREN_MID, .mode = SC_SIREN_SINE1, .next = SC_SIREN_SINE1, .rate = SC_SIREN_MEDIUM };
    if (!rate) rate = 44100u;
    for (uint32_t i = 0; i < SC_SIREN_LFOS; i++) s->lfo_inc[i] = 0xFFFFFFFFu / rate * HZ100[i] / 100u;
    s->inc = s->lfo_inc[SC_SIREN_MEDIUM];
    s->st_glide = Q23 / (int32_t)(rate * 35u / 100u);   // 0.35 s end to end
    s->st_back = Q23 / (int32_t)(rate * 6u / 10u);      // 0.6 s
    s->ms_q16 = 65536000u / rate;
    s->fstep = 65536u / (rate * FALL_MS / 1000u) + 1u;
    s->noise = 0x9E3779B9u;
    retune(s);
    sc_ramp_set(&s->env, 0); sc_ramp_set(&s->level, SC_Q15_ONE);
}

void sc_siren_fire(sc_siren *s, uint8_t vel)
{
    if (!vel || vel > 127u) return;
    if (s->stage == SC_SIREN_IDLE) {             // from silence: the LFO from its start (a square's high half, a sine's
        s->mode = s->next;                       // bottom), the key from 0 (it opens with the attack)
        s->lfo = sc_siren_square_lfo(s->mode) ? 0u : 0xC0000000u;
        s->gate = 0;
        s->relock = 1;                           // (synced: onto the clock's grid)
        s->k_tone = s->k_nz = 0; s->k_inc = s->base; s->kc = 0; s->press = 0;
    }                                            // (phase kept: no jump)
    s->sq = 0; s->shot = 1; s->inv = 0; s->fq = 0;   // a lickshot from its start; I's fall from the top
    sc_ramp_to(&s->env, (int16_t)((int32_t)vel * SC_SIREN_PEAK / 127), SC_SIREN_ATTACK);
    s->stage = SC_SIREN_ON; s->hits++;
}

SC_HOT static void let_go(sc_siren *s, uint16_t len)
{
    s->man = 0;
    if (s->stage == SC_SIREN_IDLE) return;
    sc_ramp_to(&s->env, 0, len); s->stage = SC_SIREN_REL;
}
void sc_siren_release(sc_siren *s) { if (s->stage == SC_SIREN_ON) SC_FAR(let_go)(s, SC_SIREN_RELEASE); else s->man = 0; }
void sc_siren_stop(sc_siren *s) { SC_FAR(let_go)(s, 4u * SC_RAMP_LEN); }
void sc_siren_silence(sc_siren *s) { sc_ramp_set(&s->env, 0); s->stage = SC_SIREN_IDLE; s->man = 0; s->mode = s->next; }
void sc_siren_set_level(sc_siren *s, int16_t q15) { sc_ramp_to(&s->level, q15 < 0 ? 0 : q15, SC_RAMP_LEN); }
void sc_siren_set_tune(sc_siren *s, uint32_t t) { if (t < SC_SIREN_TUNES) { s->tune = (uint8_t)t; retune(s); } }
void sc_siren_set_fine(sc_siren *s, int32_t f)
{
    s->fine = (int8_t)(f < SC_SIREN_FINE_MIN ? SC_SIREN_FINE_MIN : f > SC_SIREN_FINE_MAX ? SC_SIREN_FINE_MAX : f);
    retune(s);
}
void sc_siren_set_mode(sc_siren *s, uint32_t m)
{
    if (m >= SC_SIREN_MODES) return;
    s->next = (uint8_t)m;
    if (s->stage == SC_SIREN_IDLE) s->mode = (uint8_t)m;   // (sounding: taken through silence, in the render)
}
void sc_siren_set_rate(sc_siren *s, uint32_t r)
{
    if (r >= SC_SIREN_RATES || r == s->rate) return;
    s->rate = (uint8_t)r; s->mod = 0;
    if (!s->sync && r < SC_SIREN_LFOS) s->inc = s->lfo_inc[r];   // (synced: the tempo's step kept)
    s->relock = 1;
}
void sc_siren_set_sync(sc_siren *s, int on)
{
    if (!on == !s->sync) return;
    s->sync = (uint8_t)(on != 0);
    if (!on && s->rate < SC_SIREN_LFOS) s->inc = s->lfo_inc[s->rate];   // off: RATE's speed back (the phase kept)
    s->relock = 1;
}
void sc_siren_sync(sc_siren *s, const sc_clock *c)
{
    if (!s->sync || s->rate >= SC_SIREN_LFOS || !c->bpm_x100 || !c->rate) return;
    const uint32_t t = SYNC_T[s->rate], q = 0xFFFFFFFFu / t;      // a tick's phase
    const float per = (float)c->rate * 6000.0f;                  // a tick in the clock's remainder units (clock.c)
    s->inc = (uint32_t)((float)q * (float)(c->bpm_x100 * SC_PPQN) / per);
    if (s->stage == SC_SIREN_IDLE) return;
    uint32_t to = (c->tick % t) * q + (uint32_t)((float)c->acc / per * (float)q);
    if (!sc_siren_square_lfo(s->mode)) to += 0xC0000000u;         // a sine's bottom on the beat (as from silence)
    const int32_t err = (int32_t)(to - s->lfo);
    if (s->relock || err > 0x20000000 || err < -0x20000000) s->lfo = to;   // a fire, a new division, or lost: snapped
    else s->lfo += (uint32_t)(err / 8);                          // else pulled in, an eighth a block
    s->relock = 0;
}
void sc_siren_manual(sc_siren *s, uint32_t sw, int on)
{
    sw &= SC_SIREN_MAN_DOWN | SC_SIREN_MAN_UP;
    if (on) s->press |= (uint8_t)(sw & ~s->man);   // (a press: a lickshot's next shot)
    s->man = (uint8_t)(on ? s->man | sw : s->man & ~sw);
}
int  sc_siren_quiet(const sc_siren *s) { return s->stage == SC_SIREN_IDLE; }

SC_AI int32_t slew(int32_t x, int32_t to, int32_t st) { return x < to ? (to - x < st ? to : x + st) : (x - to < st ? to : x - st); }

// a lickshot's control step: the LFO on a step (a cycle's wrap fires a shot) or MANUAL's presses, the shot's time on,
// its pitch and levels at the step's end (the samples between them stepped linearly)
SC_HOT static void shot_ctrl(sc_siren *s, uint32_t mode)
{
    const shot_def *d = &SHOT[mode - SC_SIREN_LASER];
    const uint32_t len = (uint32_t)d->len << 16;
    const int manual = s->rate == SC_SIREN_MANUAL;
    if (!manual) {
        const uint32_t was = s->lfo;
        s->lfo += s->inc * SC_SIREN_CTRL;
        if (s->lfo < was) s->sq = 0, s->shot = 1, s->inv = 0;
        const uint32_t sq = (s->inc >> 6) * d->len / SQUEEZE;
        s->sms = sq > s->ms_q16 ? sq : s->ms_q16;
    } else {
        s->sms = s->ms_q16;
        if (s->press) { s->sq = 0; s->shot = 1; s->inv = mode == SC_SIREN_LASER && !(s->press & SC_SIREN_MAN_UP); }
    }
    s->press = 0;
    if (s->shot) {
        s->sq += s->sms * SC_SIREN_CTRL;
        if (manual && d->hold && s->sq > (uint32_t)d->hold << 16) s->sq = (uint32_t)d->hold << 16;   // G: held
        if (s->sq >= len) {
            if (manual && mode == SC_SIREN_GUN && (s->man & SC_SIREN_MAN_UP)) s->sq -= len;   // F held: rapid fire
            else s->shot = 0;
        }
    }
    int32_t tone = 0, nz = 0;
    uint32_t ratio = d->p[d->n - 1u].ratio;
    if (s->shot) {
        uint32_t t = d->loop ? s->sq % ((uint32_t)d->loop << 16) : s->sq;
        uint32_t j = 0;
        while (j + 2u < d->n && t >= (uint32_t)d->p[j + 1u].ms << 16) j++;
        const shot_pt *a = &d->p[j], *b = &d->p[j + 1u];
        const uint32_t t0 = (uint32_t)a->ms << 16, span = (uint32_t)(b->ms - a->ms);
        uint32_t f = t <= t0 ? 0u : (t - t0) / span;            // Q16 of the segment
        if (f > 65536u) f = 65536u;
        ratio = (uint32_t)((int32_t)a->ratio + (((int32_t)b->ratio - (int32_t)a->ratio) * (int32_t)f >> 16));
        tone = ((int32_t)a->tone * 65536 + ((int32_t)b->tone - (int32_t)a->tone) * (int32_t)f) >> 8;   // /255 x 256
        nz = ((int32_t)a->nz * 65536 + ((int32_t)b->nz - (int32_t)a->nz) * (int32_t)f) >> 8;
        tone = tone * 128 + (tone >> 1); nz = nz * 128 + (nz >> 1);   // (x 32767 / 255 << 8 / 256: Q23)
    }
    if (s->inv) ratio = (1u << 24) / (ratio | 1u);              // E's rising zap: the pitch turned over
    const uint32_t to = (s->base >> 12) * ratio;               // < 2^30
    s->d_inc = ((int32_t)(to >> 4) - (int32_t)(s->k_inc >> 4));   // (/ SC_SIREN_CTRL)
    int32_t dt = (tone - s->k_tone) / (int32_t)SC_SIREN_CTRL, dn = (nz - s->k_nz) / (int32_t)SC_SIREN_CTRL;
    const int32_t rm = -(REL_MAX / (int32_t)SC_SIREN_CTRL);
    s->d_tone = dt < rm ? rm : dt; s->d_nz = dn < rm ? rm : dn;
    s->kc = SC_SIREN_CTRL;
}

SC_HOT void sc_siren_render(sc_siren *s, int32_t *acc, uint32_t n)
{
    if (s->stage == SC_SIREN_IDLE) return;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t mode = s->mode;
        int32_t y, u = 0;
        if (sc_siren_shot(mode)) {               // E-H: the lickshots
            if (!s->kc) shot_ctrl(s, mode);
            s->kc--;
            s->k_inc = (uint32_t)((int32_t)s->k_inc + s->d_inc);
            s->k_tone += s->d_tone; if (s->k_tone < 0) s->k_tone = 0;
            s->k_nz += s->d_nz; if (s->k_nz < 0) s->k_nz = 0;
            const uint32_t inc = s->k_inc;
            int32_t w;
            if (mode == SC_SIREN_LASER) w = (sc_osc_saw_blep(s->phase, inc) - sc_osc_saw_blep(s->phase + 0x80000000u, inc)) >> 1;
            else if (mode == SC_SIREN_GUN) w = sc_osc_tri(s->phase);
            else if (mode == SC_SIREN_HORN) {    // a 6 % pulse, one at 42 % an octave up at half its level, darkened
                const uint32_t inc2 = (inc >> 12) * HORN_RATIO2;
                w = ((sc_osc_saw_blep(s->phase, inc) - sc_osc_saw_blep(s->phase + 0x0F000000u, inc)) * 170
                     + (sc_osc_saw_blep(s->sub, inc2) - sc_osc_saw_blep(s->sub + 0x6B000000u, inc2)) * 85) >> 9;
                s->sub += inc2;
                s->lp += ((w - s->lp) * HORN_LP) >> 15;
                w = s->lp;
            } else {                             // H: the whistle, a sine and a little of its octave
                w = (sc_osc_sine(s->phase) * 150 + sc_osc_sine(s->phase << 1) * 105) >> 8;
            }
            s->phase += inc;
            int32_t nw = 0;
            if (s->k_nz) {                       // xorshift32: white
                s->noise ^= s->noise << 13; s->noise ^= s->noise >> 17; s->noise ^= s->noise << 5;
                nw = (int16_t)(s->noise >> 16);
            }
            y = ((w * (s->k_tone >> 8)) >> 15) + ((nw * (s->k_nz >> 8)) >> 15);
            y = y > 32767 ? 32767 : y < -32767 ? -32767 : y;
        } else if (mode == SC_SIREN_CLASSIC) {   // I: the original: a sine falling an octave, a triangle wobble
            if (s->press) { if (s->press & SC_SIREN_MAN_UP) s->fq = 0; s->press = 0; }
            if (s->rate != SC_SIREN_MANUAL) { u = (sc_osc_tri(s->lfo) * WOBBLE) >> 15; s->lfo += s->inc; }
            const uint32_t top = s->base, cur = top - (((top >> 16) * s->fq) >> 1);
            if (s->fq < 65536u) { s->fq += s->fstep; if (s->fq > 65536u) s->fq = 65536u; }
            const uint32_t inc = cur + (uint32_t)((int32_t)(cur >> 15) * u);
            y = sc_osc_sine(s->phase);
            s->phase += inc;
        } else {
            if (s->rate != SC_SIREN_MANUAL) {
                u = sc_siren_square_lfo(mode) ? (s->lfo < 0x80000000u ? 32767 : 0) : (sc_osc_sine(s->lfo) + 32767) >> 1;
                s->lfo += s->inc;
            } else {
                int32_t to = 0, st = s->st_back;
                if (s->man & SC_SIREN_MAN_UP) to = Q23, st = s->st_glide;
                else if ((s->man & SC_SIREN_MAN_DOWN) && sc_siren_both_switches(mode)) to = DOWN[mode] * 256, st = s->st_glide;
                if (mode != SC_SIREN_SINE1) st = Q23 / FAST_LEN;   // B, C, D: stepped
                s->mod = slew(s->mod, to, st);
                u = s->mod >> 8;
            }
            s->press = 0;
            const uint32_t inc = s->base + (uint32_t)((int32_t)(s->base >> 15) * ((DEPTH[mode] * u) >> 15));   // < 2^28
            if (mode == SC_SIREN_SINE1) {        // the sine and its sub-octave: round and fat
                y = (sc_osc_sine(s->phase) * 22937 + sc_osc_sine(s->sub) * 9830) >> 15;
                s->sub += inc >> 1;
            } else if (mode == SC_SIREN_SINE2) { // driven x 2.5 into a cubic soft clip: thinner, with bite
                int32_t x = sc_osc_sine(s->phase) * 5 / 2;
                x = x > 32767 ? 32767 : x < -32767 ? -32767 : x;
                y = (3 * x - ((((x * x) >> 15) * x) >> 15)) >> 1;
            } else if (mode == SC_SIREN_TEST) y = sc_osc_sine(s->phase);
            else y = sc_osc_tri(s->phase);
            s->phase += inc;
        }
        const int32_t key = s->next != mode ? 0 : mode == SC_SIREN_TEST ? (u > 16384 ? Q23 : 0) : Q23;
        s->gate = slew(s->gate, key, Q23 / GATE_LEN);
        if (!s->gate && s->next != mode) {       // the tone changed in the silence: a lickshot from its start
            s->mode = s->next; s->sq = 0; s->shot = 1; s->inv = 0; s->fq = 0;
            s->k_tone = s->k_nz = 0; s->kc = 0; s->press = 0;
            if (sc_siren_square_lfo(s->mode) && sc_siren_shot(s->mode)) s->lfo = 0;
        }
        y = (y * sc_ramp_next(&s->env)) >> 15;  // |y| <= SC_SIREN_PEAK
        y = (y * (s->gate >> 8)) >> 15;
        acc[i] += (y * sc_ramp_next(&s->level)) >> 15;
        if (s->stage == SC_SIREN_REL && sc_ramp_done(&s->env)) { s->stage = SC_SIREN_IDLE; s->mode = s->next; break; }
    }
}
