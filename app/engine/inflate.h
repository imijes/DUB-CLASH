// SPDX-License-Identifier: MPL-2.0
// A raw deflate decoder (RFC 1951: stored, fixed and dynamic Huffman blocks; no zlib or gzip wrapper), written from
// the RFC for DUB CLASH's art (ui/home_art.h). The whole output is one flat buffer, so it is its own window: a match
// may reach back anywhere in what was written. Every read and write is bounds-checked; a bad or truncated stream
// returns an error and never writes past out_len. Pure: no heap, no state, no I/O; about 1.3 KB of stack.
// Main loop only (the art), never the render: XIP code, compiled -Os (fm1.toml os).
#ifndef SC_INFLATE_H
#define SC_INFLATE_H
#include <stdint.h>

#define SC_INFLATE_ERR_DATA (-1)    // a malformed stream (a bad block type, code, length or distance)
#define SC_INFLATE_ERR_IN   (-2)    // the input ran out before the last block ended
#define SC_INFLATE_ERR_OUT  (-3)    // the output would pass out_len

// in[0..in_len) to out[0..out_len): the bytes written (>= 0), or an SC_INFLATE_ERR_*
int32_t sc_inflate(uint8_t *out, uint32_t out_len, const uint8_t *in, uint32_t in_len);
// ...only its first out_len bytes wanted (a stream longer than the buffer: its head; the rest not decoded): out_len once
// filled, else as sc_inflate
int32_t sc_inflate_head(uint8_t *out, uint32_t out_len, const uint8_t *in, uint32_t in_len);
// CRC-32 (IEEE, as zlib.crc32), to check what came out against the converter's
uint32_t sc_crc32(const uint8_t *p, uint32_t n);
#endif
