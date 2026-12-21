// SPDX-License-Identifier: MPL-2.0
// SC_HOT: a render-path function placed once in RAM (fm1-base's .app_ram, plat.h PLAT_RAM_CODE), out of the XIP
// cache's misses. Device builds only: fm1.toml o2_cflags defines SC_RAM_HOT, and the host sim (PLAT_HOST) and the
// host tests (plain cc) keep ordinary functions. The build checks the RAM code over the disassembly (ramcode.py):
// it may call only RAM code (other SC_HOT functions, inlined helpers) and nothing through a pointer; XIP code
// reaches it only through a pointer (the bus's source and insert calls).
#ifndef SC_HOT_H
#define SC_HOT_H
// SC_FAR(fn): a cold XIP caller (init, a setter) reaching an SC_HOT function: through a pointer the compiler cannot
// fold back into a direct call (RAM code is farther than a direct call reaches), as plat.h PLAT_FAR.
#if defined(SC_RAM_HOT) && !defined(PLAT_HOST)
#define SC_HOT __attribute__((section(".app_ram")))
static inline __attribute__((always_inline)) void *sc_far_ptr(void *fn) { void *volatile held = fn; return held; }
#define SC_FAR(fn) ((__typeof__(&(fn)))sc_far_ptr((void *)&(fn)))
#else
#define SC_HOT
#define SC_FAR(fn) (fn)
#endif
#endif
