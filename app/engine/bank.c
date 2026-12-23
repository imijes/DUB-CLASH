// SPDX-License-Identifier: MPL-2.0
#include "bank.h"
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "riddims.bin sample data is little-endian int16 (or int8)"
#endif

static uint32_t rd16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | rd16(p + 2) << 16; }

static int check(const uint8_t *p, uint32_t len)
{
    if (!p) return SC_BANK_ABSENT;
    if ((uintptr_t)p & 3u) return SC_BANK_ALIGN;
    if (len < SC_BANK_HEAD || len > SC_MC_BANK_BYTES) return SC_BANK_SIZE;
    if (p[0] != 'S' || p[1] != 'C' || p[2] != 'R' || p[3] != 'B') return SC_BANK_MAGIC;
    if (rd16(p + 4) != SC_BANK_SCHEMA) return SC_BANK_VERSION;
    uint32_t count = rd16(p + 6);
    if (rd32(p + 8) != len) return SC_BANK_SIZE;
    uint32_t data = SC_BANK_HEAD + SC_BANK_ENTRY * count;   // count <= 0xFFFF: no overflow
    if (!count || data > len) return SC_BANK_BAD_ENTRY;
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *e = p + SC_BANK_HEAD + SC_BANK_ENTRY * i;
        uint32_t off = rd32(e), frames = rd32(e + 4), bpf = rd16(e + 10) & SC_BANK_PCM8 ? 1u : 2u;   // bytes a frame
        if ((off & 3u) || off < data || off > len || !frames || frames > (len - off) / bpf || !rd16(e + 8))
            return SC_BANK_BAD_ENTRY;
    }
    return SC_BANK_OK;
}

int sc_bank_load(sc_bank *b, const void *blob, uint32_t len)
{
    int r = check(blob, len);
    b->blob = r == SC_BANK_OK ? blob : 0;
    b->bytes = r == SC_BANK_OK ? len : 0;
    b->count = r == SC_BANK_OK ? (uint16_t)rd16(b->blob + 6) : 0;
    return r;
}

int sc_bank_get(const sc_bank *b, uint32_t idx, sc_sample *s)
{
    if (!b || idx >= b->count) return 0;
    const uint8_t *e = b->blob + SC_BANK_HEAD + SC_BANK_ENTRY * idx;
    s->pcm = b->blob + rd32(e);          // offset 4-byte aligned, checked
    s->frames = rd32(e + 4); s->rate = (uint16_t)rd16(e + 8); s->flags = (uint16_t)rd16(e + 10);
    return 1;
}

void sc_shot_init(sc_shot *s, uint32_t rate, const sc_bank *bank)
{
    s->bank = bank; s->rate = rate ? rate : 1u;
    s->pcm = 0; s->pcm8 = 0; s->frames = s->pos = s->frac = s->step = s->left = s->tail = 0;
    sc_ramp_set(&s->amp, 0);
    s->active = s->pending = s->idx = s->loop = s->fading = 0; s->played = s->rejected = 0;
}

static uint32_t min32(uint32_t a, uint32_t b) { return a < b ? a : b; }

static void start(sc_shot *s, uint8_t idx, uint8_t vel)
{
    sc_sample x;
    if (!vel || !sc_bank_get(s->bank, idx, &x)) { s->rejected++; return; }
    uint32_t step = ((uint32_t)x.rate << 16) / s->rate;     // rate <= 0xFFFF: fits; once per trigger
    if (!step) step = 1;
    uint64_t left = (((uint64_t)x.frames << 16) + step - 1u) / step;   // cold: once per trigger, not per sample
    s->pcm = x.pcm; s->frames = x.frames; s->pos = s->frac = 0; s->step = step;
    s->idx = idx; s->loop = (uint8_t)(x.flags & SC_BANK_LOOP); s->fading = 0; s->pcm8 = (uint8_t)((x.flags & SC_BANK_PCM8) != 0);
    s->left = left > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)left;
    s->tail = s->loop ? SC_RAMP_LEN : min32(SC_RAMP_LEN, s->left / 2u);   // a loop has no end fade until stopped
    sc_ramp_set(&s->amp, 0);
    sc_ramp_to(&s->amp, (int16_t)(vel << 8), (uint16_t)(s->tail ? s->tail : 1u));   // declicked attack
    s->active = 1; s->played++;
}

static void fade(sc_shot *s)   // fade out over at most SC_RAMP_LEN, then stop (idempotent: never lengthens)
{
    if (s->fading) return;
    s->fading = 1; s->left = min32(SC_RAMP_LEN, s->left); s->tail = 0;
    sc_ramp_to(&s->amp, 0, (uint16_t)s->left);
}

void sc_shot_trigger(sc_shot *s, uint8_t idx, uint8_t vel)
{
    if (!s->active) { start(s, idx, vel); return; }
    s->pending = 1; s->p_idx = idx; s->p_vel = vel;          // steal: fade the old one out first
    fade(s);
}

void sc_shot_stop(sc_shot *s) { s->pending = 0; if (s->active) fade(s); }

void sc_shot_release(sc_shot *s, uint8_t idx)
{
    sc_sample x;
    if (s->pending && s->p_idx == idx && sc_bank_get(s->bank, idx, &x) && (x.flags & SC_BANK_LOOP))
        s->pending = 0;                                       // released before its steal finished
    if (s->active && s->loop && s->idx == idx && !s->pending) fade(s);
}

void sc_shot_render(void *ctx, int16_t *out, uint32_t n)
{
    sc_shot *s = ctx;
    for (uint32_t i = 0; i < n; i++) {
        if (!s->active || s->pos >= s->frames) { s->active = 0; out[i] = 0; continue; }   // bounds guard
        const int16_t v = s->pcm8 ? (int16_t)(((const int8_t *)s->pcm)[s->pos] * 256)   // 8-bit: to int16's scale
                                  : ((const int16_t *)s->pcm)[s->pos];
        out[i] = sc_mul_q15(v, sc_ramp_next(&s->amp));
        s->frac += s->step; s->pos += s->frac >> 16; s->frac &= 0xFFFFu;
        if (s->loop && s->pos >= s->frames) s->pos %= s->frames;   // wrap (only here); the seam is the bake's job
        if (s->loop && !s->fading) continue;                       // loops run until stopped
        if (--s->left == s->tail && s->tail) sc_ramp_to(&s->amp, 0, (uint16_t)s->tail);
        if (!s->left) {
            s->active = 0;
            if (s->pending) { s->pending = 0; start(s, s->p_idx, s->p_vel); }
        }
    }
}

void sc_shot_silence(sc_shot *s) { s->active = s->pending = s->loop = s->fading = 0; s->left = 0; sc_ramp_set(&s->amp, 0); }
int  sc_shot_quiet(const sc_shot *s) { return !s->active && !s->pending; }
