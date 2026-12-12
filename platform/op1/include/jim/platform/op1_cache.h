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

/* E156: the data cache: L1 data bank A's upper 16 KB (0xFF804000, op1.ld's l1_data_a2, which holds nothing now) as a
 * cache for SDRAM, write-through (memory is always current: DMA that reads SDRAM never sees a stale copy), as the
 * stock application runs it (DMEM_CONTROL 0x101b, E11). Data CPLBs: L1 data, and SDRAM in 4 MB pages, cacheable but
 * for .persist's (the frame buffer the panel's DMA reads, the log, the crash record); a page not in the table (the RAM
 * run's staging) is loaded by crash_entry.S's miss handler. Call once, early, after .bss is cleared, from L1. Turned
 * off by jim_op1_cache_off with the instruction cache. */
void jim_op1_dcache_on(void);
/* DMEM_CONTROL now; the data CPLB misses handled since start. */
uint32_t jim_op1_cache_dmem(void);
uint32_t jim_op1_dcache_misses(void);
/* E376: of them, the core's into the module arena and a module's beyond its four windows. */
void jim_op1_dcache_miss_kinds(uint32_t *core, uint32_t *module);
/* After DMA wrote SDRAM: the cache's copies of [p, p + bytes) invalidated (a line at a time, or the whole cache when
 * that's quicker), so the core reads what the DMA wrote. No-op with the cache off. */
void jim_op1_dcache_invalidate(const void *p, uint32_t bytes);
/* E171: before DMA writes [p, p + bytes): the write-back page's lines there written to SDRAM and invalidated, so none
 * is written back over what the DMA writes. No-op outside that page (write-through) or with the cache off. */
void jim_op1_dcache_before_dma(const void *p, uint32_t bytes);
/* The screen stream (E190): every line of [p, p + bytes) written back if dirty and invalidated, a line at a time, in
 * either page (never the whole cache's reset, as _invalidate does past its size): before DMA writes there, so the core
 * reads what it wrote afterwards. No-op with the cache off. */
void jim_op1_dcache_flush_invalidate(const void *p, uint32_t bytes);
/* The code in SDRAM as it is now, checked against the checksum tools/mkldr.py wrote into the image: 1 intact, 0
 * changed since it was built (by whatever loaded it, or since), -1 an image built without one. *sum gets the
 * checksum now, *bytes the code's size. */
int jim_op1_text_sdram_check(uint32_t *sum, uint32_t *bytes);
/* ADR 0018: code the core wrote (a module file, linked in place) made visible to the processor: the stores out of the
 * write buffer (SSYNC), every instruction cache line of [p, p + bytes) invalidated (IFLUSH: PRM rev 2.2 p. 6-20, the
 * instruction cache holds no dirty data; p. 17-9, a line a time), then CSYNC before anything jumps there. The data
 * side needs nothing: the code's page is write-through (jim_op1_dcache_on). In L1. */
void jim_op1_icache_written(const void *p, uint32_t bytes);

#endif
