// SPDX-License-Identifier: MPL-2.0
#include "patrec.h"

uint32_t sc_patrec_crc(const uint8_t *p, uint32_t n)   // bitwise: a record a load, no table in flash
{
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++) c = c & 1u ? c >> 1 ^ 0xEDB88320u : c >> 1;
    }
    return ~c;
}

uint32_t sc_patrec_size(uint32_t bars)
{
    return bars < 1u || bars > SC_PATREC_BARS ? 0u : SC_PATREC_HEAD + bars * SC_PATREC_BAR_BYTES + 4u;
}

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8); }
static int tone_ok(uint8_t n, int need) { return n ? n >= 24u && n <= 108u : !need; }
static int bass_ok(uint8_t b) { return b == SC_GB_REST || b == SC_GB_TIE || ((b & 0x7Fu) >= 24u && (b & 0x7Fu) <= 84u); }
static int chord_ok(const uint8_t *c, uint32_t k, int need)   // a chord's notes: all there when its steps sound
{
    for (uint32_t i = 0; i < k; i++) if (!tone_ok(c[i], need)) return 0;
    return 1;
}

int sc_patrec_decode(const uint8_t *rec, uint32_t n, sc_patrec *out)
{
    if (n < SC_PATREC_HEAD + 4u) return SC_PATREC_E_SIZE;
    if (rec[0] != 'D' || rec[1] != 'P' || rec[2] != SC_PATREC_VERSION) return SC_PATREC_E_MAGIC;
    const uint32_t bars = rec[3];
    if (!sc_patrec_size(bars) || n != sc_patrec_size(bars)) return SC_PATREC_E_SIZE;
    const uint32_t body = n - 4u, crc = (uint32_t)rec[body] | (uint32_t)rec[body + 1] << 8 | (uint32_t)rec[body + 2] << 16
                                                         | (uint32_t)rec[body + 3] << 24;
    if (sc_patrec_crc(rec, body) != crc) return SC_PATREC_E_CRC;
    if (rec[4] < 40u || rec[4] > 240u || rec[5] > SC_WAVE_SAW || rec[6] > 127u || rec[7]) return SC_PATREC_E_FIELD;
    const uint16_t skank = rd16(rec + 20), keys = rd16(rec + 22), gtr = rd16(rec + 24);
    for (uint32_t b = 0; b < bars; b++) {      // checked whole before out is touched
        const uint8_t *q = rec + SC_PATREC_HEAD + b * SC_PATREC_BAR_BYTES;
        for (uint32_t s = 0; s < SC_GROOVE_STEPS; s++)
            if (!bass_ok(q[s]) || !tone_ok(q[34 + s], 0) || !tone_ok(q[50 + s], 0)) return SC_PATREC_E_FIELD;
        for (uint32_t h = 0; h < 2u; h++)
            if (!chord_ok(q + 16 + 3 * h, SC_SKANK_NOTES, skank != 0) || !chord_ok(q + 22 + 3 * h, SC_SKANK_NOTES, keys != 0)
                || !chord_ok(q + 28 + 3 * h, SC_GUITAR_NOTES, gtr != 0)) return SC_PATREC_E_FIELD;
    }
    out->bars = (uint8_t)bars, out->bpm = rec[4];
    for (uint32_t b = 0; b < bars; b++) {
        const uint8_t *q = rec + SC_PATREC_HEAD + b * SC_PATREC_BAR_BYTES;
        sc_groove_pat *p = &out->bar[b];
        for (uint32_t l = 0; l < SC_DRUM_LANES; l++) p->lane[l] = rd16(rec + 8 + 2 * l);
        p->wave = rec[5], p->skank = skank, p->keys = keys, p->keys_vel = rec[6], p->gtr = gtr;
        for (uint32_t s = 0; s < SC_GROOVE_STEPS; s++) p->bass[s] = q[s], p->bubble[s] = q[34 + s], p->line[s] = q[50 + s];
        for (uint32_t h = 0; h < 2u; h++)
            for (uint32_t i = 0; i < 3u; i++)
                p->chord[h][i] = q[16 + 3 * h + i], p->keys_chord[h][i] = q[22 + 3 * h + i], p->gtr_chord[h][i] = q[28 + 3 * h + i];
    }
    return SC_PATREC_OK;
}

uint32_t sc_patrec_encode(const sc_patrec *p, uint8_t *buf, uint32_t cap)
{
    const uint32_t n = sc_patrec_size(p->bars);
    if (!n || n > cap) return 0;
    const sc_groove_pat *f = &p->bar[0];
    buf[0] = 'D', buf[1] = 'P', buf[2] = SC_PATREC_VERSION, buf[3] = p->bars, buf[4] = p->bpm, buf[5] = f->wave;
    buf[6] = f->keys_vel, buf[7] = 0;
    for (uint32_t l = 0; l < SC_DRUM_LANES; l++) wr16(buf + 8 + 2 * l, f->lane[l]);
    wr16(buf + 20, f->skank), wr16(buf + 22, f->keys), wr16(buf + 24, f->gtr);
    for (uint32_t b = 0; b < p->bars; b++) {
        uint8_t *q = buf + SC_PATREC_HEAD + b * SC_PATREC_BAR_BYTES;
        const sc_groove_pat *g = &p->bar[b];
        for (uint32_t s = 0; s < SC_GROOVE_STEPS; s++) q[s] = g->bass[s], q[34 + s] = g->bubble[s], q[50 + s] = g->line[s];
        for (uint32_t h = 0; h < 2u; h++)
            for (uint32_t i = 0; i < 3u; i++)
                q[16 + 3 * h + i] = g->chord[h][i], q[22 + 3 * h + i] = g->keys_chord[h][i], q[28 + 3 * h + i] = g->gtr_chord[h][i];
    }
    const uint32_t c = sc_patrec_crc(buf, n - 4u);
    buf[n - 4] = (uint8_t)c, buf[n - 3] = (uint8_t)(c >> 8), buf[n - 2] = (uint8_t)(c >> 16), buf[n - 1] = (uint8_t)(c >> 24);
    return n;
}

uint32_t sc_patrec_pack7(const uint8_t *in, uint32_t n, uint8_t *out)
{
    uint32_t o = 0;
    for (uint32_t i = 0; i < n; i += 7u) {
        const uint32_t k = n - i < 7u ? n - i : 7u;
        uint8_t hi = 0;
        for (uint32_t j = 0; j < k; j++) hi |= (uint8_t)((in[i + j] >> 7) << j);
        out[o++] = hi;
        for (uint32_t j = 0; j < k; j++) out[o++] = in[i + j] & 0x7Fu;
    }
    return o;
}

uint32_t sc_patrec_unpack7(const uint8_t *in, uint32_t n, uint8_t *out, uint32_t cap)
{
    uint32_t o = 0;
    for (uint32_t i = 0; i < n; i += 8u) {
        const uint8_t hi = in[i];
        for (uint32_t j = 1; j < 8u && i + j < n; j++) {
            if (o >= cap || in[i + j] > 127u) return 0;
            out[o++] = (uint8_t)(in[i + j] | ((hi >> (j - 1u) & 1u) << 7));
        }
    }
    return o;
}

void sc_patrec_crate_init(sc_patrec_crate *c) { c->seq = 0; for (uint32_t i = 0; i < SC_PATREC_CRATE; i++) c->at[i] = 0, c->len[i] = 0; }

int sc_patrec_crate_put(sc_patrec_crate *c, uint8_t slot, const uint8_t *rec, uint32_t n)
{
    if (!rec || !n || n > SC_PATREC_MAX || (slot >= SC_PATREC_CRATE && slot != SC_PATREC_ANY)) return -1;
    if (slot == SC_PATREC_ANY) {
        slot = 0;                           // the first empty slot, else the oldest record
        for (uint8_t i = 0; i < SC_PATREC_CRATE; i++)
            if (!c->len[i] ? c->len[slot] != 0u : c->len[slot] && c->at[i] < c->at[slot]) slot = i;
    }
    for (uint32_t i = 0; i < n; i++) c->rec[slot][i] = rec[i];
    c->len[slot] = (uint16_t)n, c->at[slot] = ++c->seq;
    return slot;
}

const uint8_t *sc_patrec_crate_get(const sc_patrec_crate *c, uint8_t slot, uint32_t *n)
{
    if (slot >= SC_PATREC_CRATE || !c->len[slot]) return 0;
    if (n) *n = c->len[slot];
    return c->rec[slot];
}

void sc_patrec_crate_clear(sc_patrec_crate *c, uint8_t slot)
{
    for (uint8_t i = 0; i < SC_PATREC_CRATE; i++)
        if (slot == SC_PATREC_ANY || slot == i) c->len[i] = 0, c->at[i] = 0;
}

uint8_t sc_patrec_crate_used(const sc_patrec_crate *c)
{
    uint8_t m = 0;
    for (uint8_t i = 0; i < SC_PATREC_CRATE; i++) if (c->len[i]) m |= (uint8_t)(1u << i);
    return m;
}
