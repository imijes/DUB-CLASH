// SPDX-License-Identifier: MPL-2.0
// IMA ADPCM, 4 bits a sample (the one-shot samples: sfx.c's sample voice): a step's decode, the standard way (the
// IMA/DVI tables; low nibble first; the predictor clamped to 16 bits). .staging/oneshot/bake_oneshot.py encodes by
// this same decode (each code chosen on the decoder's own reconstruction), so the two never drift.
// (Forced inline: sfx.c calls them from RAM code, which may call only RAM code.)
#ifndef SC_ADPCM_H
#define SC_ADPCM_H
#include <stdint.h>
typedef struct { int32_t pred; uint8_t idx; } sc_adpcm;
static const int16_t SC_ADPCM_STEP[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
    130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060,
    1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484,
    7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767 };
static const int8_t SC_ADPCM_IDX[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };
static inline __attribute__((always_inline)) int32_t sc_adpcm_step(sc_adpcm *d, uint32_t code)   // one 4-bit code: the next sample (+-32767)
{
    const int32_t st = SC_ADPCM_STEP[d->idx];
    int32_t diff = st >> 3, i;
    if (code & 4u) diff += st;
    if (code & 2u) diff += st >> 1;
    if (code & 1u) diff += st >> 2;
    d->pred += code & 8u ? -diff : diff;
    if (d->pred > 32767) d->pred = 32767;
    else if (d->pred < -32767) d->pred = -32767;
    i = (int32_t)d->idx + SC_ADPCM_IDX[code & 7u];
    d->idx = (uint8_t)(i < 0 ? 0 : i > 88 ? 88 : i);
    return d->pred;
}
static inline __attribute__((always_inline)) uint32_t sc_adpcm_code(const uint8_t *z, uint32_t k) { return z[k >> 1] >> ((k & 1u) << 2) & 15u; }
#endif
