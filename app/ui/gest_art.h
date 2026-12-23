// SPDX-License-Identifier: MPL-2.0
// The HOME popup's building-block icons (engine/gesture.h SC_GB_*): 8 x 8, 1-bit, MSB the left column. Drawn 2x.
// Original pixel art for Soundclash (CREDITS.md). Counted in SC_ART_BYTES (art.h).
#ifndef SC_GEST_ART_H
#define SC_GEST_ART_H
#include <stdint.h>
static const uint8_t SC_GEST_ICON[4][8] = {
    {0x18, 0x18, 0x18, 0x18, 0x7E, 0x3C, 0x18, 0x00},   // TAKEAWAY: the drop
    {0x04, 0x22, 0x12, 0x8A, 0x8A, 0x12, 0x22, 0x04},   // THROW: a dot and its echoes
    {0x00, 0x00, 0x60, 0x90, 0x09, 0x06, 0x00, 0x00},   // WARP: a wave
    {0x10, 0x92, 0x54, 0x38, 0xFE, 0x38, 0x54, 0x92},   // RESET: the burst
};
#endif
