// SPDX-License-Identifier: MPL-2.0
// Raw deflate (RFC 1951), from the RFC: inflate.h.
#include "inflate.h"

#define MAXBITS 15u
#define NLIT 288u
#define NDIST 30u

typedef struct {
    const uint8_t *in; uint32_t in_len, in_pos;
    uint32_t bitbuf, bitcnt;
    uint8_t *out; uint32_t out_len, out_pos;
    int err;
} st;

#define FASTBITS 9u   // codes up to this long decoded by one table look-up (most of the art's); longer ones bit by bit
typedef struct {
    uint16_t count[MAXBITS + 1u]; uint16_t sym[NLIT];   // canonical: codes per length, symbols in code order
    uint16_t fast[1u << FASTBITS];   // the next FASTBITS input bits (first bit lowest) -> sym | len << 9; 0: longer
} huff;   // (on the caller's stack, 1.6 KB: two a block)

static uint32_t bits(st *s, uint32_t n)   // n bits (0..16), first bit lowest (RFC 1951 3.1.1)
{
    while (s->bitcnt < n) {
        if (s->in_pos >= s->in_len) { s->err = SC_INFLATE_ERR_IN; return 0; }
        s->bitbuf |= (uint32_t)s->in[s->in_pos++] << s->bitcnt;
        s->bitcnt += 8u;
    }
    const uint32_t v = s->bitbuf & ((1u << n) - 1u);
    s->bitbuf >>= n; s->bitcnt -= n;
    return v;
}

// the canonical code from its lengths (RFC 3.2.2): 0 complete or incomplete, -1 over-subscribed
static int build(huff *h, const uint8_t *len, uint32_t n)
{
    uint16_t offs[MAXBITS + 1u];
    uint32_t i;
    int32_t left = 1;
    for (i = 0; i <= MAXBITS; i++) h->count[i] = 0;
    for (i = 0; i < n; i++) h->count[len[i]]++;
    for (i = 1; i <= MAXBITS; i++) { left <<= 1; left -= h->count[i]; if (left < 0) return -1; }
    offs[1] = 0;
    for (i = 1; i < MAXBITS; i++) offs[i + 1u] = (uint16_t)(offs[i] + h->count[i]);
    for (i = 0; i < n; i++) if (len[i]) h->sym[offs[len[i]]++] = (uint16_t)i;
    for (i = 0; i < (1u << FASTBITS); i++) h->fast[i] = 0;
    {   // each code up to FASTBITS long: its bit-reversed value (the stream's order), every entry it is the start of
        uint32_t code = 0, idx = 0, l;
        for (l = 1; l <= MAXBITS; l++) {
            for (uint32_t k = 0; k < h->count[l]; k++, idx++, code++) {
                if (l > FASTBITS) continue;
                uint32_t rev = 0;
                for (uint32_t b = 0; b < l; b++) rev |= (code >> b & 1u) << (l - 1u - b);
                for (uint32_t j = rev; j < (1u << FASTBITS); j += 1u << l) h->fast[j] = (uint16_t)(h->sym[idx] | l << 9);
            }
            code <<= 1;
        }
    }
    return 0;
}

static int32_t decode_slow(st *s, const huff *h)   // one symbol, a bit at a time down the canonical code
{
    int32_t code = 0, first = 0, index = 0;
    for (uint32_t l = 1; l <= MAXBITS; l++) {
        code |= (int32_t)bits(s, 1);
        if (s->err) return -1;
        const int32_t count = h->count[l];
        if (code - first < count) return h->sym[index + (code - first)];
        index += count; first += count;
        first <<= 1; code <<= 1;
    }
    s->err = SC_INFLATE_ERR_DATA;   // no code this long: an incomplete code's unused space
    return -1;
}

static int32_t decode(st *s, const huff *h)   // one symbol: a look-up when FASTBITS of input are there, else bit by bit
{
    while (s->bitcnt < FASTBITS && s->in_pos < s->in_len) {
        s->bitbuf |= (uint32_t)s->in[s->in_pos++] << s->bitcnt;
        s->bitcnt += 8u;
    }
    if (s->bitcnt >= FASTBITS) {
        const uint32_t e = h->fast[s->bitbuf & ((1u << FASTBITS) - 1u)];
        if (e) {
            const uint32_t l = e >> 9;
            s->bitbuf >>= l; s->bitcnt -= l;
            return (int32_t)(e & 511u);
        }
    }
    return decode_slow(s, h);   // (a longer code, or the stream's last bits)
}

static const uint16_t LBASE[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115,
                                   131, 163, 195, 227, 258};
static const uint8_t LEXT[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const uint16_t DBASE[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537,
                                   2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const uint8_t DEXT[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

static void codes(st *s, const huff *lit, const huff *dist)   // a compressed block's symbols, up to its end (256)
{
    for (;;) {
        const int32_t sym = decode(s, lit);
        if (s->err) return;
        if (sym < 256) {
            if (s->out_pos >= s->out_len) { s->err = SC_INFLATE_ERR_OUT; return; }
            s->out[s->out_pos++] = (uint8_t)sym;
        } else if (sym == 256) {
            return;
        } else {
            const uint32_t li = (uint32_t)sym - 257u;
            if (li >= 29u) { s->err = SC_INFLATE_ERR_DATA; return; }
            const uint32_t n = LBASE[li] + bits(s, LEXT[li]);
            const int32_t ds = decode(s, dist);
            if (s->err) return;
            if (ds < 0 || ds >= 30) { s->err = SC_INFLATE_ERR_DATA; return; }
            const uint32_t d = DBASE[ds] + bits(s, DEXT[ds]);
            if (s->err) return;
            if (d > s->out_pos) { s->err = SC_INFLATE_ERR_DATA; return; }   // before the output's start
            const uint32_t m = n > s->out_len - s->out_pos ? s->out_len - s->out_pos : n;   // (past out_len: up to it, then
                                                                                              // the error: sc_inflate_head's)
            for (uint32_t i = 0; i < m; i++, s->out_pos++) s->out[s->out_pos] = s->out[s->out_pos - d];   // may overlap: byte by byte
            if (m < n) { s->err = SC_INFLATE_ERR_OUT; return; }
        }
    }
}

static void stored(st *s)   // a stored block (3.2.4): to the byte, LEN and its complement, the bytes as they are
{
    s->bitbuf = 0; s->bitcnt = 0;
    if (s->in_len - s->in_pos < 4u) { s->err = SC_INFLATE_ERR_IN; return; }
    const uint32_t n = s->in[s->in_pos] | (uint32_t)s->in[s->in_pos + 1u] << 8;
    const uint32_t nc = s->in[s->in_pos + 2u] | (uint32_t)s->in[s->in_pos + 3u] << 8;
    s->in_pos += 4u;
    if ((n ^ 0xFFFFu) != nc) { s->err = SC_INFLATE_ERR_DATA; return; }
    if (n > s->in_len - s->in_pos) { s->err = SC_INFLATE_ERR_IN; return; }
    const uint32_t m = n > s->out_len - s->out_pos ? s->out_len - s->out_pos : n;
    for (uint32_t i = 0; i < m; i++) s->out[s->out_pos++] = s->in[s->in_pos++];
    if (m < n) s->err = SC_INFLATE_ERR_OUT;
}

static void fixed(st *s)   // the fixed codes (3.2.6)
{
    uint8_t len[NLIT];
    huff lit, dist;
    uint32_t i;
    for (i = 0; i < 144u; i++) len[i] = 8;
    for (; i < 256u; i++) len[i] = 9;
    for (; i < 280u; i++) len[i] = 7;
    for (; i < NLIT; i++) len[i] = 8;
    (void)build(&lit, len, NLIT);
    for (i = 0; i < NDIST; i++) len[i] = 5;
    (void)build(&dist, len, NDIST);
    codes(s, &lit, &dist);
}

static void dynamic(st *s)   // the block's own codes (3.2.7)
{
    static const uint8_t ORDER[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    uint8_t len[NLIT + NDIST];
    huff lit, dist;
    const uint32_t nlen = bits(s, 5) + 257u, ndist = bits(s, 5) + 1u, ncode = bits(s, 4) + 4u;
    uint32_t i;
    if (s->err) return;
    if (nlen > 286u || ndist > NDIST) { s->err = SC_INFLATE_ERR_DATA; return; }
    for (i = 0; i < 19u; i++) len[ORDER[i]] = (uint8_t)(i < ncode ? bits(s, 3) : 0u);
    if (s->err) return;
    if (build(&lit, len, 19)) { s->err = SC_INFLATE_ERR_DATA; return; }   // (lit holds the code-length code for now)
    for (i = 0; i < nlen + ndist;) {
        int32_t sym = decode(s, &lit);
        if (s->err) return;
        if (sym < 16) { len[i++] = (uint8_t)sym; continue; }
        uint32_t rep; uint8_t v = 0;
        if (sym == 16) { if (!i) { s->err = SC_INFLATE_ERR_DATA; return; } v = len[i - 1u]; rep = 3u + bits(s, 2); }
        else if (sym == 17) rep = 3u + bits(s, 3);
        else rep = 11u + bits(s, 7);
        if (s->err) return;
        if (i + rep > nlen + ndist) { s->err = SC_INFLATE_ERR_DATA; return; }
        while (rep--) len[i++] = v;
    }
    if (!len[256]) { s->err = SC_INFLATE_ERR_DATA; return; }   // no end-of-block code
    if (build(&lit, len, nlen) || build(&dist, len + nlen, ndist)) { s->err = SC_INFLATE_ERR_DATA; return; }
    codes(s, &lit, &dist);
}

int32_t sc_inflate(uint8_t *out, uint32_t out_len, const uint8_t *in, uint32_t in_len)
{
    st s = {in, in_len, 0, 0, 0, out, out_len, 0, 0};
    uint32_t last;
    if (!out || !in) return SC_INFLATE_ERR_DATA;
    do {
        last = bits(&s, 1);
        const uint32_t type = bits(&s, 2);
        if (s.err) break;
        if (type == 0u) stored(&s);
        else if (type == 1u) fixed(&s);
        else if (type == 2u) dynamic(&s);
        else s.err = SC_INFLATE_ERR_DATA;
    } while (!s.err && !last);
    return s.err ? (int32_t)s.err : (int32_t)s.out_pos;
}
int32_t sc_inflate_head(uint8_t *out, uint32_t out_len, const uint8_t *in, uint32_t in_len)
{
    const int32_t n = sc_inflate(out, out_len, in, in_len);
    return n == SC_INFLATE_ERR_OUT ? (int32_t)out_len : n;   // (filled to out_len: its head whole)
}

uint32_t sc_crc32(const uint8_t *p, uint32_t n)   // bitwise, no table: the art's few checks only
{
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *p++;
        for (uint32_t k = 0; k < 8u; k++) c = c & 1u ? (c >> 1) ^ 0xEDB88320u : c >> 1;
    }
    return ~c;
}
