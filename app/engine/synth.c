// SPDX-License-Identifier: MPL-2.0
// The melodica (synth.h). Our own model of how one works, its numbers fitted to measurements and tuned by ear:
//   the reed: a free brass reed's air comes as a sharp puff each swing, then the reed's swing back shapes it: a saw, a
//     second 0.39 of a cycle on at +0.48 (DUTY, GAP) and a third at the half cycle at -0.34, fitted to the reference's
//     harmonics: a deep gap at the 4th, the 8th kept, the 2nd down (the nasal reed; a saw alone has no gaps, a pulse
//     repeats them); each reed a little
//     out from the next (SCATTER, a few cents, the same for a key each time); it speaks in a few ms (RISE) and swells
//     as the air settles in the chamber (BLOOM, about +4 dB at 80 ms, gone over SETTLE), stops fast when the key is
//     let go (REL), with a breath of air noise through it (NOISE)
//   breath: the intensity m (0..1): a note's velocity at its start (through the curve VEL), pressure and the mod
//     wheel adding to it (BREATH); the level rises as m^1.5 and the reed brightens (a 2-pole low-pass per voice at
//     FILTER FREQ x m^BRIGHT, its Q the player's), as harder blowing drives more harmonics
//   alive: a blown reed never holds still: its pitch and level waver a little, at random (LIVE: about +- 1.3 cents and
//     +- 0.15 dB, over some 15 ms), where a synth's cycles repeat exactly
//   the top: the small high reeds swing nearly as a sine: from about G#5 up the low-pass follows the key down to
//     ~1.3 x the note (KEY)
//   the keyboard's regulation: each reed's level along the keys, a smooth curve (key_db), the top's pure reeds the loudest
//   the body: the reed plate's chamber and the mouthpiece: a low cut (~200 Hz), a resonance (~790 Hz, +6.4 dB: the nasal
//     reed), less around 420 Hz, 3 kHz and 5 kHz, each harmonic's phase smeared (all-passes: SMEAR), the nasal peak (~2 kHz, +4.5 dB) and a roll-off (~15 kHz): fixed filters on the sum
#include "synth.h"
#include "fmath.h"
#include "hot.h"

_Static_assert(sizeof(sc_bq) == sizeof(float[7]), "synth.h's body[] holds fmath.h's biquads");
#define BODY(s, b) ((sc_bq *)(s)->body[b])
#define SC_SYNTH_CHUNK 32u   // the breath's filter and level: worked out a chunk at a time, the level ramped across it

// MIDI notes 120..131 in mHz; lower octaves shift the phase increment right.
static const uint32_t top_mhz[12] = { 8372018, 8869844, 9397273, 9956063, 10548082, 11175303,
                                      11839822, 12543854, 13289750, 14080000, 14917240, 15804266 };

// (uint32_t)((num << 32) / den), exact, in 32-bit restoring division: no __udivdi3 (the own Bluetooth stack's
// builds link no JieLi library to supply it). The quotient's high word num / den falls off, as the cast drops it.
static uint32_t div_shl32(uint32_t num, uint32_t den)
{
    uint32_t r = num % den, q = 0;
    for (uint32_t b = 0; b < 32; b++) {
        uint32_t carry = r >> 31;
        r <<= 1;
        q <<= 1;
        if (carry || r >= den) { r -= den; q |= 1u; }
    }
    return q;
}

void sc_pitch_tab(uint32_t tab[12], uint32_t rate)
{
    for (uint32_t i = 0; i < 12; i++) tab[i] = div_shl32(top_mhz[i], rate * 1000u);
}

FM_AI float m_log2(float x)               // x > 0: the exponent's bits, a cubic on the mantissa (~1e-4)
{
    union { float f; uint32_t u; } v = {x};
    const float e = (float)(int32_t)((v.u >> 23) & 255u) - 127.0f;
    v.u = (v.u & 0x007FFFFFu) | 0x3F800000u;
    const float m = v.f - 1.0f;
    return e + m * (1.4425449f + m * (-0.7181452f + m * (0.4575485f + m * -0.1825003f)));
}
FM_AI float m_pow(float x, float y) { return x > 1e-6f ? fm_exp2f(y * m_log2(x)) : 0.0f; }
FM_AI float m_trim(const sc_synth *s, uint32_t i) { return ((float)s->t[i] - 64.0f) * (1.0f / 64.0f); }   // -1 .. +1
FM_AI float m_coef(float sec, float fs) { return 1.0f - fm_expf(-1.0f / (sec * fs)); }   // a one-pole's step

// the regulation (dB) at these notes, straight between: by ear against the reference's level along the keys
static const uint8_t KEY_N[7] = {36, 48, 62, 74, 80, 86, 92};
static const int8_t KEY_DB10[7] = {-12, -12, -6, -28, -5, 48, 65};   // (tenths of a dB)
FM_AI float key_db(uint8_t note)
{
    if (note <= KEY_N[0]) return 0.1f * (float)KEY_DB10[0];
    for (uint32_t i = 1; i < 7u; i++)
        if (note <= KEY_N[i])
            return 0.1f * ((float)KEY_DB10[i - 1] + (float)(KEY_DB10[i] - KEY_DB10[i - 1]) * (float)(note - KEY_N[i - 1]) / (float)(KEY_N[i] - KEY_N[i - 1]));
    return 0.1f * (float)KEY_DB10[6];
}
FM_AI float freq_hz(uint32_t i) { return 200.0f * fm_exp2f((float)(i < SC_MELO_FREQ_N ? i : SC_MELO_FREQ_N - 1u) * 0.125f); }
uint32_t sc_melo_freq_hz(uint32_t i) { return (uint32_t)(freq_hz(i) + 0.5f); }

// a peaking filter (RBJ's cookbook): fmath.h's kinds have none
FM_AI void bq_peak(sc_bq *q, float hz, float qf, float g, float fs)
{
    const float w0 = 6.2831853f * hz / fs, cs = fm_cosf(w0), sn = fm_sinf(w0), A = fm_db2lin(0.5f * g);
    const float al = sn / (2.0f * qf), a0 = 1.0f / (1.0f + al / A);
    q->b0 = (1.0f + al * A) * a0, q->b1 = -2.0f * cs * a0, q->b2 = (1.0f - al * A) * a0;
    q->a1 = q->b1, q->a2 = (1.0f - al / A) * a0;
}

// the controls and trimmers, worked out: XIP (flash) code, run before the render after a change (sc_synth_voice; the
// engine's render, ahead of the RAM render) - ~7.7 KB of float setup kept out of the RAM code
static void voicing(sc_synth *s)
{
    const float fs = s->fs, nyq = 0.45f * fs;
    s->fc = freq_hz(s->p[SC_MELO_FREQ]) * 0.70f * fm_exp2f(m_trim(s, SC_MELO_T_BRT_F));   // the knob's Hz: as the reference's
    {   // Q: as the reference's (x 0.6 from 1 up; under 1 it eases to 0.53 at 0.3, never the deep overdamping of x 0.6 there)
        const float q = (float)s->p[SC_MELO_Q] * 0.1f;
        s->q = q >= 1.0f ? 0.6f * q : 0.5f + 0.1f * q;
    }
    s->breath = (float)s->p[SC_MELO_BREATH] * 0.1f;
    s->level = (float)s->p[SC_MELO_LEVEL] * 0.1f;
    s->k_rise = m_coef(0.006f * fm_exp2f(2.0f * m_trim(s, SC_MELO_T_RISE)), fs);
    s->k_up = m_coef(0.045f, fs);
    s->k_set = 1.0f - m_coef(0.45f * fm_exp2f(2.0f * m_trim(s, SC_MELO_T_SETTLE)), fs);
    s->k_m = m_coef(0.015f, fs * (1.0f / SC_SYNTH_CHUNK));                       // the breath's changes: ~15 ms, a chunk a step
    s->k_rel = 1.0f - m_coef(0.010f * fm_exp2f(2.0f * m_trim(s, SC_MELO_T_REL)), fs);    // -40 dB in ~70 ms (the window's), gone (-60) in ~70
    s->k_steal = 1.0f - m_coef(0.002f, fs);
    s->bloom = 1.0f * (1.0f + m_trim(s, SC_MELO_T_BLOOM));
    s->noise = fm_db2lin(-33.0f + 12.0f * m_trim(s, SC_MELO_T_NOISE)) * (1.0f / 2147483648.0f);
    s->scatter = 2.0f * (1.0f + m_trim(s, SC_MELO_T_SCATTER));                    // cents
    s->bright = 1.0f * fm_exp2f(m_trim(s, SC_MELO_T_BRIGHT));                      // fc ~ m^1: soft darker
    {   // the later puffs: offsets and weights (DUTY, GAP the second's); the fundamental kept the saw's
        const float d1 = 0.478f, a = 0.343f;
        const float d2 = fm_clampf(0.393f * fm_exp2f(0.5f * m_trim(s, SC_MELO_T_DUTY)), 0.05f, 0.95f);
        const float b = fm_clampf(0.478f * fm_exp2f(m_trim(s, SC_MELO_T_GAP)), 0.0f, 0.95f);
        const float re = 1.0f - a * fm_cosf(6.2831853f * d1) + b * fm_cosf(6.2831853f * d2);
        const float im = -a * fm_sinf(6.2831853f * d1) + b * fm_sinf(6.2831853f * d2);
        s->kick_d1 = (uint32_t)(d1 * 4294967296.0f); s->kick_a = a;
        s->kick_d2 = (uint32_t)(d2 * 4294967296.0f); s->kick_b = b;
        s->reed_g = 1.0f / fm_sqrtf(re * re + im * im);
    }
    s->live = fm_maxf(1.0f + m_trim(s, SC_MELO_T_LIVE) * 1.5f, 0.0f);   // (0 steady; 1 as made)   // (C4's gaps near the 4.5th and 9th harmonics)
    s->key_n = 88.0f + 8.0f * m_trim(s, SC_MELO_T_KEY);                           // the top's limit: 2^((key_n - note) / 4) x f0
    s->vel_x = fm_exp2f(m_trim(s, SC_MELO_T_VEL));
    s->gain = 0.12f * fm_db2lin(12.0f * m_trim(s, SC_MELO_T_GAIN));              // a voice at full breath: ~-14 dBFS peak
    SC_FAR(sc_bq_set)(BODY(s, 0), SC_BQ_HP, 200.0f * fm_exp2f(m_trim(s, SC_MELO_T_LOW_F)), 0.7f, 0.0f, fs);
    bq_peak(BODY(s, 1), 790.0f * fm_exp2f(m_trim(s, SC_MELO_T_BODY_F)), 1.1f * fm_exp2f(m_trim(s, SC_MELO_T_BODY_Q)),
            6.4f + 6.0f * m_trim(s, SC_MELO_T_BODY_G), fs);
    bq_peak(BODY(s, 2), 2000.0f * fm_exp2f(m_trim(s, SC_MELO_T_NASAL_F)), 2.2f,
            4.5f + 6.0f * m_trim(s, SC_MELO_T_NASAL_G), fs);
    bq_peak(BODY(s, 4), 420.0f, 1.2f, -3.5f, fs);         // (the honk taken down: the reference's chamber has less there)
    bq_peak(BODY(s, 5), 3000.0f, 1.4f, -1.5f, fs);        // (above the nasal band: a little less)
    bq_peak(BODY(s, 6), 5000.0f, 0.9f, -4.5f, fs);        // (the upper presence: duller, as the reference)
    SC_FAR(sc_bq_set)(BODY(s, 3), SC_BQ_LP, fm_minf(15000.0f * fm_exp2f(0.8f * m_trim(s, SC_MELO_T_TOP_F)), nyq), 0.8f, 0.0f, fs);
    {   // the smear: all-passes at 600 Hz .. 4.8 kHz (an octave apart): each harmonic's phase turned its own way, the levels kept
        static const float AP_HZ[4] = {600.0f, 1200.0f, 2400.0f, 4800.0f};
        const float sm = fm_clampf(1.0f + m_trim(s, SC_MELO_T_SMEAR), 0.0f, 2.0f);
        for (uint32_t i = 0; i < 4u; i++) {
            const float x = 3.14159265f * fm_minf(AP_HZ[i] * fm_exp2f(sm - 1.0f), 0.45f * fs) / fs;
            const float tn = x * (15.0f - x * x) / (15.0f - 6.0f * x * x);
            s->ap_c[i] = sm > 0.0f ? (tn - 1.0f) / (tn + 1.0f) : 0.0f;
        }
        s->ap_on = sm > 0.0f;
    }
    s->dirty = 0;
}

void sc_synth_init(sc_synth *s, uint32_t rate)
{
    *s = (sc_synth){.rate = 0};   // (every field zero)
    sc_pitch_tab(s->inc_tab, rate);
    s->rate = rate; s->fs = (float)rate;
    s->p[SC_MELO_FREQ] = SC_MELO_FREQ_DEF; s->p[SC_MELO_Q] = SC_MELO_Q_DEF;
    s->p[SC_MELO_BREATH] = SC_MELO_BR_DEF; s->p[SC_MELO_LEVEL] = SC_MELO_LV_DEF;
    for (uint32_t i = 0; i < SC_MELO_NT; i++) s->t[i] = 64u;
    for (uint32_t i = 0; i < SC_VOICES; i++) s->v[i].noise = 0x9E3779B9u * (i + 1u);
    voicing(s);
}

// the voicings: trimmer, value pairs (the rest 64, as made), by ear from the trimmers' ranges (voicing() above)
typedef struct { uint8_t t, v; } melo_trim;
static const melo_trim VOICE[SC_MELO_NV][8] = {
    [SC_MELO_V_FAR_EAST] = {{SC_MELO_T_NASAL_G, 92}, {SC_MELO_T_NASAL_F, 72}, {SC_MELO_T_BRIGHT, 82}, {SC_MELO_T_NOISE, 76},
                            {SC_MELO_T_BODY_G, 54}, {SC_MELO_T_TOP_F, 74}, {SC_MELO_T_GAIN, 58}},   // Pablo's: reedy, nasal, bright
    [SC_MELO_V_MELLOW]   = {{SC_MELO_T_BRIGHT, 40}, {SC_MELO_T_NASAL_G, 42}, {SC_MELO_T_TOP_F, 44}, {SC_MELO_T_BODY_G, 78},
                            {SC_MELO_T_NOISE, 52}, {SC_MELO_T_RISE, 82}, {SC_MELO_T_BLOOM, 78}},    // rockers: round, soft, dark
    [SC_MELO_V_BREATHY]  = {{SC_MELO_T_NOISE, 102}, {SC_MELO_T_RISE, 78}, {SC_MELO_T_BLOOM, 86}, {SC_MELO_T_BRIGHT, 56},
                            {SC_MELO_T_LIVE, 82}},                                                   // airy, the breath heard
    [SC_MELO_V_REEDY]    = {{SC_MELO_T_DUTY, 86}, {SC_MELO_T_GAP, 82}, {SC_MELO_T_BRIGHT, 84}, {SC_MELO_T_NASAL_G, 78},
                            {SC_MELO_T_RISE, 44}, {SC_MELO_T_GAIN, 58}},                             // raw buzz, quick
    [SC_MELO_V_WORN]     = {{SC_MELO_T_SCATTER, 112}, {SC_MELO_T_LIVE, 100}, {SC_MELO_T_NOISE, 84}, {SC_MELO_T_SMEAR, 92},
                            {SC_MELO_T_TOP_F, 50}},                                                  // an old one: detuned reeds, wavering
    [SC_MELO_V_HONKY]    = {{SC_MELO_T_BODY_F, 52}, {SC_MELO_T_BODY_G, 96}, {SC_MELO_T_BODY_Q, 76}, {SC_MELO_T_NASAL_G, 50},
                            {SC_MELO_T_LOW_F, 52}, {SC_MELO_T_GAIN, 54}},                            // the chamber's honk, lower
    [SC_MELO_V_STACCATO] = {{SC_MELO_T_RISE, 32}, {SC_MELO_T_SETTLE, 40}, {SC_MELO_T_REL, 36}, {SC_MELO_T_BLOOM, 40},
                            {SC_MELO_T_BRIGHT, 72}},                                                 // the skank: quick in, quick out
};
static void set_voice(sc_synth *s, uint32_t vc)   // every trimmer as made, then the voicing's (a {0, 0} ends it)
{
    s->voice = (uint8_t)vc;
    for (uint32_t i = 0; i < SC_MELO_NT; i++) s->t[i] = 64u;
    for (uint32_t i = 0; i < 8u && VOICE[vc][i].v; i++) s->t[VOICE[vc][i].t] = VOICE[vc][i].v;
    s->dirty = 1;
}

void sc_synth_set(sc_synth *s, uint32_t what, uint32_t v)
{
    static const uint8_t lo[SC_MELO_NP] = {0, SC_MELO_Q_LO, 0, 0};
    static const uint8_t hi[SC_MELO_NP] = {SC_MELO_FREQ_N - 1u, SC_MELO_Q_HI, SC_MELO_BR_HI, SC_MELO_LV_HI};
    if (what >= SC_MELO_NP) return;
    if (what == SC_MELO_BREATH) {                  // (its bits 4-6: the voicing)
        const uint32_t vc = v >> SC_MELO_V_SHIFT;
        if (vc < SC_MELO_NV && vc != s->voice) set_voice(s, vc);
        v &= (1u << SC_MELO_V_SHIFT) - 1u;
    }
    s->p[what] = (uint8_t)(v < lo[what] ? lo[what] : v > hi[what] ? hi[what] : v);
    s->breath = (float)s->p[SC_MELO_BREATH] * 0.1f;   // (the notes' breath at once: events use it)
    s->dirty = 1;
}

// Simple Melodica's velocity curve, measured: a note's breath for its velocity (VEL bends it)
FM_AI float vel_m(const sc_synth *s, uint8_t v)
{
    static const uint8_t V[6] = {0, 20, 45, 70, 100, 127};
    static const float M[6] = {0.0f, 0.24f, 0.33f, 0.41f, 0.64f, 1.0f};
    uint32_t i = 1;
    while (i < 5u && v > V[i]) i++;
    const float f = (float)((int32_t)v - V[i - 1]) / (float)(V[i] - V[i - 1]);
    const float m = M[i - 1] + (M[i] - M[i - 1]) * fm_clampf(f, 0.0f, 1.0f);
    return s->vel_x == 1.0f ? m : m_pow(m, s->vel_x);
}

FM_AI void breath_target(const sc_synth *s, sc_voice *v)   // the velocity's breath, pressure and the wheel adding
{
    const float a = fm_maxf(v->prs, (float)s->wheel * (1.0f / 127.0f)) * s->breath;
    v->mt = v->mvel + (1.0f - v->mvel) * fm_minf(a, 1.0f);
}

SC_HOT static void trigger(sc_synth *s, sc_voice *v, uint8_t note, uint8_t chan, uint8_t vel)
{
    uint32_t h = note * 0x9E3779B1u;                      // the key's own reed: its scatter the same each time
    h ^= h >> 15;
    const float c = s->scatter * ((float)(h & 1023u) * (1.0f / 511.5f) - 1.0f);
    v->note = note; v->chan = chan; v->active = 1; v->pending = 0; v->age = ++s->age;
    v->inc = (uint32_t)((float)sc_pitch_inc(s->inc_tab, note) * fm_exp2f(c * (1.0f / 1200.0f)));
    {
        const float kt = fm_exp2f((s->key_n - (float)note) * 0.25f);   // x the note: the top's pure reeds
        v->fkey = kt > 64.0f ? 1e9f : fm_maxf(kt, 1.3f) * (float)v->inc * (s->fs * (1.0f / 4294967296.0f));
    }
    v->env = 0.0f; v->up = 0.0f; v->set = 1.0f; v->rel = 1.0f; v->prs = 0.0f;
    v->mvel = vel_m(s, vel); breath_target(s, v); v->m = v->mt; v->amp = 0.0f; v->kg = fm_db2lin(key_db(note));
}

static sc_voice *find(sc_synth *s, uint8_t note, uint8_t chan)
{
    for (uint32_t i = 0; i < SC_VOICES; i++)
        if (s->v[i].active && s->v[i].note == note && s->v[i].chan == chan) return &s->v[i];
    return 0;
}

FM_AI int v_silent(const sc_voice *v) { return !v->active && !v->pending && v->rel <= 0.0f; }

void sc_synth_event(sc_synth *s, const sc_event *e)
{
    if (e->type == SC_EV_NOTE_OFF || (e->type == SC_EV_NOTE_ON && !e->d2)) {
        for (uint32_t i = 0; i < SC_VOICES; i++) {
            sc_voice *v = &s->v[i];
            if (v->pending && v->p_note == e->d1 && v->p_chan == e->chan) v->pending = 0;
            else if (v->active && v->note == e->d1 && v->chan == e->chan) v->active = 0;   // its release, rendered
        }
        return;
    }
    if (e->type == SC_EV_MELO) { sc_synth_set(s, e->d1, e->d2); return; }
    if (e->type == SC_EV_POLY_AT) { sc_voice *v = find(s, e->d1, e->chan); if (v) { v->prs = (float)e->d2 * (1.0f / 127.0f); breath_target(s, v); } return; }
    if (e->type == SC_EV_CHAN_AT) {
        for (uint32_t i = 0; i < SC_VOICES; i++)
            if (s->v[i].active && s->v[i].chan == e->chan) { s->v[i].prs = (float)e->d1 * (1.0f / 127.0f); breath_target(s, &s->v[i]); }
        return;
    }
    if (e->type == SC_EV_CC) {
        if (e->d1 == 1u) {                                // the mod wheel: breath, every voice
            s->wheel = e->d2;
            for (uint32_t i = 0; i < SC_VOICES; i++) breath_target(s, &s->v[i]);
        } else if (e->d1 == SC_MELO_CC_SEL) {
            s->tsel = e->d2;
        } else if (e->d1 == SC_MELO_CC_VAL && s->tsel < SC_MELO_NT) {
            s->t[s->tsel] = e->d2; s->dirty = 1;
        }
        return;
    }
    if (e->type != SC_EV_NOTE_ON || e->d1 > 127) return;
    sc_voice *pick = 0, *rel = 0, *old = 0;
    for (uint32_t i = 0; i < SC_VOICES; i++) {
        sc_voice *v = &s->v[i];
        if (v->pending) continue;
        if (v_silent(v)) { pick = v; break; }
        if (!v->active && (!rel || v->rel < rel->rel)) rel = v;   // the quietest release
        if (v->active && (!old || v->age < old->age)) old = v;
    }
    if (pick) { SC_FAR(trigger)(s, pick, e->d1, e->chan, e->d2); return; }
    sc_voice *v = rel ? rel : old;
    if (!v) return;                                       // every voice already mid-steal: dropped
    if (v->active) s->steals++;
    v->active = 0; v->pending = 1; v->p_note = e->d1; v->p_chan = e->chan; v->p_vel = e->d2;   // out fast, then it
}


SC_HOT static void render_chunk(sc_synth *s, int16_t *out, uint32_t n)
{
    float acc[SC_SYNTH_CHUNK];
    const float inv = 1.0f / (float)n;
    for (uint32_t i = 0; i < n; i++) acc[i] = 0.0f;
    for (uint32_t k = 0; k < SC_VOICES; k++) {
        sc_voice *v = &s->v[k];
        if (v_silent(v)) { v->phase += v->inc * n; continue; }
        v->m += (v->mt - v->m) * s->k_m;                  // the breath's changes smoothed (~15 ms)
        const float a1 = v->m * fm_sqrtf(v->m) * v->kg, da = (a1 - v->amp) * inv;   // its level, m^1.5, as regulated
        {
            const float fc = fm_minf(fm_minf(s->fc * m_pow(fm_maxf(v->m, 0.02f), s->bright), v->fkey), 0.45f * s->fs);
            const float x = 3.14159265f * fc / s->fs, x2 = x * x;
            v->g = x * (15.0f - x2) / (15.0f - 6.0f * x2);   // tan (Pade), fc under 0.45 fs
            v->k = 1.0f / s->q;
        }
        if (s->live > 0.0f) {                             // the waver: a new target now and then, eased toward
            v->noise ^= v->noise << 13; v->noise ^= v->noise >> 17; v->noise ^= v->noise << 5;
            if ((v->noise & 7u) == 0u) v->jt = (float)(int32_t)v->noise * (1.0f / 2147483648.0f);
            v->jit += (v->jt - v->jit) * 0.05f;
        }
        const uint32_t inc = (uint32_t)((float)v->inc * (1.0f + 0.00075f * s->live * v->jit));   // (+- 1.3 cents)
        const float gj = 1.0f + 0.017f * s->live * v->jit;   // (+- 0.15 dB)
        const float g = v->g, kq = v->k, a1c = 1.0f / (1.0f + g * (g + kq)), a2c = g * a1c, a3c = g * a2c;
        const float kr = v->pending ? s->k_steal : s->k_rel;
        const float ks = s->k_rise / (1.0f + 1.5f * (1.0f - v->m));   // a soft note speaks slower (~6 ms full, ~15 soft)
        for (uint32_t i = 0; i < n; i++) {
            v->noise ^= v->noise << 13; v->noise ^= v->noise >> 17; v->noise ^= v->noise << 5;
            v->env += (1.0f - v->env) * ks;               // the reed speaks
            v->up += (1.0f - v->up) * s->k_up; v->set *= s->k_set;   // the chamber's swell
            if (!v->active) { v->rel *= kr; if (v->rel < 1e-3f) v->rel = 0.0f; }   // let go (or stolen: fast); -60 dB: gone
            v->amp += da;
            const float reed = ((float)sc_osc_saw_blep(v->phase, inc) - s->kick_a * (float)sc_osc_saw_blep(v->phase + s->kick_d1, inc)
                                + s->kick_b * (float)sc_osc_saw_blep(v->phase + s->kick_d2, inc))
                               * (s->reed_g * (1.0f / 32768.0f));   // the puff and the reed's swing (the reed)
            const float x = (reed + (float)(int32_t)v->noise * s->noise)
                            * v->env * v->rel * (1.0f + s->bloom * v->up * v->set) * v->amp * gj;
            const float v3 = x - v->ic2, v1 = a1c * v->ic1 + a2c * v3, v2 = v->ic2 + a2c * v->ic1 + a3c * v3;   // TPT SVF
            v->ic1 = 2.0f * v1 - v->ic1; v->ic2 = 2.0f * v2 - v->ic2;
            acc[i] += v2;
            v->phase += inc;
            if (v->pending && v->rel <= 0.0f) trigger(s, v, v->p_note, v->p_chan, v->p_vel);
        }
        v->amp = a1;
        v->ic1 = fm_flush(v->ic1); v->ic2 = fm_flush(v->ic2);
        if (v_silent(v)) v->ic1 = v->ic2 = 0.0f;
    }
    const float gl = s->gain * s->level * 32768.0f;
    for (uint32_t i = 0; i < n; i++) {
        float y = acc[i];
        for (uint32_t b = 0; b < SC_MELO_NB; b++) y = sc_bq_tick(BODY(s, b), y);
        if (s->ap_on)
            for (uint32_t a = 0; a < 4u; a++) {           // y = c x + x1 - c y1: first order, unity gain at every frequency
                const float o = s->ap_c[a] * y + s->ap_x[a] - s->ap_c[a] * s->ap_y[a];
                s->ap_x[a] = y; s->ap_y[a] = o; y = o;
            }
        y *= gl;
        out[i] = (int16_t)(y > 32767.0f ? 32767 : y < -32768.0f ? -32768 : (int32_t)y);
    }
    for (uint32_t b = 0; b < SC_MELO_NB; b++) sc_bq_flush(BODY(s, b));
    for (uint32_t a = 0; a < 4u; a++) { s->ap_x[a] = fm_flush(s->ap_x[a]); s->ap_y[a] = fm_flush(s->ap_y[a]); }
}

SC_HOT void sc_synth_render(void *ctx, int16_t *out, uint32_t n)
{
    sc_synth *s = ctx;   // (voiced already: sc_synth_voice)
    while (n) {
        uint32_t k = n < SC_SYNTH_CHUNK ? n : SC_SYNTH_CHUNK;
        render_chunk(s, out, k);
        out += k; n -= k;
    }
}

void sc_synth_voice(sc_synth *s) { if (s->dirty) voicing(s); }
void sc_synth_render_voiced(sc_synth *s, int16_t *out, uint32_t n) { sc_synth_voice(s); SC_FAR(sc_synth_render)(s, out, n); }

void sc_synth_release_all(sc_synth *s)
{
    for (uint32_t i = 0; i < SC_VOICES; i++) { s->v[i].pending = 0; s->v[i].active = 0; }
}

void sc_synth_silence(sc_synth *s)
{
    for (uint32_t i = 0; i < SC_VOICES; i++) {
        sc_voice *v = &s->v[i];
        v->active = v->pending = 0; v->rel = 0.0f; v->amp = 0.0f; v->ic1 = v->ic2 = 0.0f;
    }
    for (uint32_t a = 0; a < 4u; a++) s->ap_x[a] = s->ap_y[a] = 0.0f;
    for (uint32_t b = 0; b < SC_MELO_NB; b++) s->body[b][5] = s->body[b][6] = 0.0f;   // (sc_bq's s1, s2)
}

int sc_synth_quiet(const sc_synth *s)
{
    for (uint32_t i = 0; i < SC_VOICES; i++)
        if (!v_silent(&s->v[i])) return 0;
    return 1;
}
