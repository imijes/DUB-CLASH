// SPDX-License-Identifier: MPL-2.0
#include "bass.h"
#include "hot.h"

#define SC_BASS_LP_SAW 3000         // Q15: ~650 Hz at 44.1 kHz, a round dub saw

void sc_bass_init(sc_bass *b, const uint32_t *tab)
{
    *b = (sc_bass){0};
    b->tab = tab; sc_ramp_set(&b->env, 0); b->stage = SC_BASS_IDLE;
    sc_bass_wave(b, SC_WAVE_SINE);
}

SC_HOT static void take_wave(sc_bass *b)   // only at gain 0: the saw is low-passed darker, sine and triangle pass open
{
    b->wave = b->want; b->cut = b->wave == SC_WAVE_SAW ? SC_BASS_LP_SAW : SC_Q15_ONE;
}

void sc_bass_wave(sc_bass *b, uint8_t wave)
{
    b->want = wave < SC_WAVE_COUNT ? wave : (uint8_t)(SC_WAVE_COUNT - 1);
    if (b->stage == SC_BASS_IDLE) SC_FAR(take_wave)(b);
}

void sc_bass_note(sc_bass *b, uint8_t note, uint8_t vel, int slide)
{
    if (note > 127u || !vel) { sc_bass_off(b); return; }
    uint32_t inc = sc_pitch_inc(b->tab, note);
    int sounding = b->stage == SC_BASS_ATK || b->stage == SC_BASS_DEC;
    b->note = note; b->tgt = inc; b->notes++;
    if (b->stage == SC_BASS_IDLE || !slide) b->inc = inc;      // glide only from a sounding note
    if (slide && sounding) return;                              // legato: same envelope, new pitch
    b->peak = (int16_t)(((int32_t)vel * SC_BASS_PEAK) / 127);
    sc_ramp_to(&b->env, b->peak, SC_BASS_ATTACK);               // from the level now: no jump
    b->stage = SC_BASS_ATK;
}

void sc_bass_off(sc_bass *b)
{
    if (b->stage == SC_BASS_IDLE || b->stage == SC_BASS_REL) return;
    sc_ramp_to(&b->env, 0, SC_BASS_RELEASE); b->stage = SC_BASS_REL;
}

void sc_bass_silence(sc_bass *b) { sc_ramp_set(&b->env, 0); b->stage = SC_BASS_IDLE; b->f = (sc_lp1){0}; SC_FAR(take_wave)(b); }

SC_HOT void sc_bass_render(sc_bass *b, int32_t *acc, uint32_t n)
{
    if (b->stage == SC_BASS_IDLE) return;
    for (uint32_t i = 0; i < n; i++) {
        int32_t d = (int32_t)(b->tgt - b->inc);                 // incs < 2^31: the difference fits
        b->inc = (d >> SC_BASS_GLIDE) ? b->inc + (uint32_t)(d >> SC_BASS_GLIDE) : b->tgt;
        int32_t x = b->wave == SC_WAVE_SINE ? sc_osc_sine(b->phase) : b->wave == SC_WAVE_TRI ? sc_osc_tri(b->phase)
                  : sc_osc_saw_blep(b->phase, b->inc);
        x = sc_lp1_step(&b->f, sc_clamp32(x, -32768, 32767), b->cut);
        acc[i] += sc_mul_q15((int16_t)sc_clamp32(x, -32768, 32767), sc_ramp_next(&b->env));
        b->phase += b->inc;
        if (sc_ramp_done(&b->env)) {
            if (b->stage == SC_BASS_ATK) { sc_ramp_to(&b->env, sc_mul_q15(b->peak, SC_BASS_FLOOR), SC_BASS_DECAY); b->stage = SC_BASS_DEC; }
            else if (b->stage == SC_BASS_REL) { b->stage = SC_BASS_IDLE; b->f = (sc_lp1){0}; take_wave(b); return; }
        }
    }
}
