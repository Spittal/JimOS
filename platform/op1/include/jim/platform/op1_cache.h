/*
 * The instruction cache (E95): L1 instruction memory's upper 16 KB (0xFFA10000) as a cache for code in SDRAM, with
 * instruction CPLBs, as the stock application runs (IMEM_CONTROL 0x7, E11) and TE-BOOT's menu sets up (E88's
 * trace: CPLB entries 0x20003 for L1, 0x31005 for each 4 MB of SDRAM).
 *
 * Core registers only: no chip, pin or bus is touched (SAFETY.md). The cache is off at every power-on and reset; it
 * is turned off again before every reset this image asks for and every hand-over to another image (restart.c,
 * ramrun.c), so TE-BOOT and the next image always find 0xFFA10000 as SRAM, where TE-BOOT's INIT loads its code.
 */
#ifndef JIM_OP1_CACHE_H
#define JIM_OP1_CACHE_H

#include <stdint.h>

/* The instruction CPLBs (L1 code; the SDRAM that holds .text_sdram), then the cache on. Call once, early, from L1. */
void jim_op1_cache_on(void);
/* The cache and the CPLBs off: IMEM_CONTROL as at reset (clearing IMC invalidates every line). Safe to call when
 * already off. In L1. */
void jim_op1_cache_off(void);
/* IMEM_CONTROL now. */
uint32_t jim_op1_cache_imem(void);
/* The code in SDRAM as it is now, checked against the checksum tools/mkldr.py wrote into the image: 1 intact, 0
 * changed since it was built (by whatever loaded it, or since), -1 an image built without one. *sum gets the
 * checksum now, *bytes the code's size. */
int jim_op1_text_sdram_check(uint32_t *sum, uint32_t *bytes);

#endif
