// SPDX-License-Identifier: MPL-2.0
#include "section.h"

void sc_section_init(sc_section *s, uint32_t rate)
{
    sc_shot_init(&s->shot, rate, 0); sc_ramp_set(&s->level, SC_Q15_ONE);
    s->callout = s->stab = SC_SECTION_NONE; s->on = 0; s->next = 0;
    s->callouts = s->stabs = s->missing = 0;
}

static void pick(sc_section *s, uint8_t avoid)   // the first two non-loop entries; never avoid's slot (the scratch)
{
    const sc_bank *bank = s->shot.bank;
    sc_sample x;
    s->callout = s->stab = SC_SECTION_NONE;
    for (uint32_t i = 0; bank && i < bank->count && i < SC_SECTION_NONE && s->stab == SC_SECTION_NONE; i++) {
        if (i == avoid || !sc_bank_get(bank, i, &x) || (x.flags & SC_BANK_LOOP)) continue;   // (avoid's: neither)
        if (s->callout == SC_SECTION_NONE) s->callout = (uint8_t)i; else s->stab = (uint8_t)i;
    }
    if (s->stab == SC_SECTION_NONE || s->stab == avoid) s->stab = s->callout;   // one non-loop, or the stab is avoid's
    if (s->stab == avoid) s->stab = SC_SECTION_NONE;                            // ...and so is the callout: no stab
}

void sc_section_bank(sc_section *s, const sc_bank *bank)
{
    sc_shot_silence(&s->shot); s->shot.bank = bank;
    pick(s, SC_SECTION_NONE);
}
void sc_section_avoid(sc_section *s, uint8_t idx) { pick(s, idx); }   // the slots again, nothing silenced

static int fire(sc_section *s, uint8_t idx, uint8_t vel)   // checked again now: the bank may have changed
{
    sc_sample x;
    if (idx == SC_SECTION_NONE || !s->level.target || !sc_bank_get(s->shot.bank, idx, &x) || (x.flags & SC_BANK_LOOP)) { s->missing++; return 0; }
    sc_shot_trigger(&s->shot, idx, vel);
    return 1;
}

void sc_section_start(sc_section *s, uint32_t tick)
{
    s->on = 1; s->next = tick + SC_SECTION_PHRASE;
    if (fire(s, s->callout, SC_SECTION_CALLOUT_VEL)) s->callouts++;
}
void sc_section_end(sc_section *s) { s->on = 0; }
void sc_section_stop(sc_section *s) { s->on = 0; sc_shot_stop(&s->shot); }
void sc_section_silence(sc_section *s) { s->on = 0; sc_shot_silence(&s->shot); }
void sc_section_set_level(sc_section *s, int16_t q15) { sc_ramp_to(&s->level, q15 < 0 ? 0 : q15, SC_RAMP_LEN); }

void sc_section_tick(sc_section *s, uint32_t tick)
{
    if (!s->on || (int32_t)(tick - s->next) < 0) return;
    while ((int32_t)(tick - s->next) >= 0) s->next += SC_SECTION_PHRASE;   // late by a phrase or more: one stab
    if (fire(s, s->stab, SC_SECTION_STAB_VEL)) s->stabs++;
}

void sc_section_mix(sc_section *s, int16_t *scratch, int16_t *dry, uint32_t n, uint32_t *clips)
{
    if (sc_shot_quiet(&s->shot)) return;
    sc_shot_render(&s->shot, scratch, n);
    for (uint32_t i = 0; i < n; i++) {
        int16_t g = sc_mul_q15(sc_ramp_next(&s->level), SC_SECTION_Q15);
        sc_add_sat(&dry[i], ((int32_t)scratch[i] * g + (1 << 14)) >> 15, clips);
    }
}
