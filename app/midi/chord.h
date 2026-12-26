// SPDX-License-Identifier: MPL-2.0
// A chord's name from the notes held (the header's, as keys are played): the pitch classes matched against the common
// chords, each held class tried as the root; the bass note's root preferred, else a slash for the inversion (C/E).
// Main loop only; no heap.
#ifndef SC_CHORD_H
#define SC_CHORD_H
#include <stdint.h>
#define SC_CHORD_LEN 12u   // the longest name and its 0: "C#m7b5/G#"
// pcs: bit p set for each pitch class held (0 C .. 11 B); bass: the lowest note's class. 1: named into b; 0: no chord
// (fewer than two classes, or none of the shapes)
int sc_chord_name(uint32_t pcs, uint32_t bass, char *b);
#endif
