// SPDX-License-Identifier: MPL-2.0
// The smoke-out's overlay (app.c smk_*): its value noise worked out on a 4 px grid and laid over a canvas strip, in
// RAM code (engine/hot.h SC_HOT: out of the XIP cache's misses, which both cores share; a smoke frame's whole screen
// was its slowest pass, run 20, 2026-12-28). The same integer maths as app.c's before it (tests/test_smk.c).
#ifndef SC_SMK_PX_H
#define SC_SMK_PX_H
#include <stdint.h>
#define SC_SMK_GW 64u                     /* a strip's grid row: 240 px / 4 + 2 */
// strip px (w x h, byte-swapped RGB565 as the LCD's) at screen (x0, y0); seed the smoke's; ms its churn time; cov its
// cover (1..256); tilt the bottom's lead; amax the most it covers (/ 256)
void sc_smk_apply(uint16_t *px, uint32_t w, uint32_t h, uint32_t x0, uint32_t y0, uint32_t seed, uint32_t ms,
                  uint32_t cov, int32_t tilt, uint32_t amax);
#endif
