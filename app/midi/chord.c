// SPDX-License-Identifier: MPL-2.0
// A chord's name from the pitch classes held (chord.h).
#include "chord.h"

static const char *const NOTE[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const struct { uint16_t set; const char *name; } SHAPE[] = {   // intervals from the root, bit i a semitone
    {0x091, ""},      {0x089, "m"},    {0x049, "dim"},  {0x111, "aug"},  {0x085, "sus2"}, {0x0A1, "sus4"},
    {0x491, "7"},     {0x891, "maj7"}, {0x489, "m7"},   {0x449, "m7b5"}, {0x249, "dim7"}, {0x291, "6"},
    {0x289, "m6"},    {0x095, "add9"}, {0x081, "5"},    {0x4A1, "7sus4"}, {0x889, "mMaj7"},
};

static void cat(char *b, const char *s)
{
    while (*b) b++;
    while (*s) *b++ = *s++;
    *b = 0;
}

int sc_chord_name(uint32_t pcs, uint32_t bass, char *b)
{
    int best = -1;
    uint32_t root = 0;
    pcs &= 0xFFFu;
    bass %= 12u;
    if (!(pcs & (pcs - 1u))) return 0;              // fewer than two classes
    for (uint32_t r = 0; r < 12u; r++) {
        if (!(pcs >> r & 1u)) continue;
        const uint32_t rot = ((pcs >> r) | (pcs << (12u - r))) & 0xFFFu;   // the set from root r
        for (uint32_t i = 0; i < sizeof SHAPE / sizeof SHAPE[0]; i++)
            if (rot == SHAPE[i].set && (best < 0 || r == bass)) { best = (int)i; root = r; break; }
        if (best >= 0 && root == bass) break;          // (the bass's own root: no slash)
    }
    if (best < 0) return 0;
    b[0] = 0;
    cat(b, NOTE[root]);
    cat(b, SHAPE[best].name);
    if (root != bass) { cat(b, "/"); cat(b, NOTE[bass]); }
    return 1;
}
