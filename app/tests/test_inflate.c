// SPDX-License-Identifier: MPL-2.0
// The art's inflate (engine/inflate.c: table look-ups for codes up to FASTBITS): every stream the firmware ships
// (the stage cast's frames, HOME's backdrop and clips, BOOT's, the venues) unpacked whole to its length and CRC-32,
// byte for byte as the bit-at-a-time decoder it replaced (inflate_ref.c, a copy of it); damaged streams (cut
// short, bytes flipped) end in an error or a CRC miss, never past the buffer. Host only.
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "art.h"
int32_t ref_inflate(uint8_t *out, uint32_t out_len, const uint8_t *in, uint32_t in_len);

static uint8_t a[64 * 1024 + 64], b[64 * 1024 + 64];
static double t_new, t_ref;
static uint32_t streams, bad;

static void check(const char *what, uint32_t i, const sc_art_pack *p, const uint8_t *z)
{
    clock_t c0 = clock();
    const int32_t n = sc_inflate(a, p->len, z + p->z, p->zlen);
    clock_t c1 = clock();
    const int32_t m = ref_inflate(b, p->len, z + p->z, p->zlen);
    clock_t c2 = clock();
    t_new += (double)(c1 - c0), t_ref += (double)(c2 - c1);
    streams++;
    if (n != (int32_t)p->len || m != n || memcmp(a, b, p->len) || sc_crc32(a, p->len) != p->crc) {
        bad++;
        printf("FAIL inflate: %s %u: %d of %u bytes (ref %d), crc %08X want %08X\n", what, i, n, p->len, m, sc_crc32(a, p->len), p->crc);
    }
}

int main(void)
{
    uint32_t i, k;
    for (k = 0; k < 20u; k++)                    // (20 rounds: the timing's)
        for (i = 0; i < SC_ART_FRAMES; i++) check("cast frame", i, &SC_ART_FPACK[i], SC_ART_Z);
    for (i = 0; i < sizeof SC_HOME_PACK / sizeof SC_HOME_PACK[0]; i++) check("HOME stream", i, &SC_HOME_PACK[i], SC_HOME_Z);
    for (i = 0; i < SC_CLASH_BGS; i++) check("venue", i, &SC_CLASH_BG_PACK[i], SC_CLASH_BG_Z);
    check("BOOT backdrop", 0, &SC_BOOT_PACK, SC_HOME_Z);
    {   // damaged: cut short, or a byte flipped; never written past the length asked for
        static uint8_t z[8192];
        uint32_t errs = 0, over = 0;
        for (i = 0; i < 400u; i++) {
            const sc_art_pack *p = &SC_ART_FPACK[i % SC_ART_FRAMES];
            const uint32_t zl = p->zlen < sizeof z ? p->zlen : sizeof z;
            memcpy(z, SC_ART_Z + p->z, zl);
            uint32_t len = zl;
            if (i & 1u) len = zl * (i % 7u + 1u) / 9u; else z[(i * 7919u) % zl] ^= (uint8_t)(1u << (i % 8u));
            memset(a, 0xA5, sizeof a);
            const int32_t n = sc_inflate(a, p->len, z, len);
            errs += n != (int32_t)p->len || sc_crc32(a, p->len) != p->crc;
            for (k = p->len; k < sizeof a; k++) over += a[k] != 0xA5;
        }
        if (errs < 390u || over) { bad++; printf("FAIL inflate: damaged streams: %u of 400 caught, %u bytes past the length\n", errs, over); }
    }
    printf("inflate: %u streams whole and as before; the table decoder %.1fx the bit-at-a-time one's speed (host)\n",
           streams, t_new > 0 ? t_ref / t_new : 0.0);
    return bad != 0;
}
