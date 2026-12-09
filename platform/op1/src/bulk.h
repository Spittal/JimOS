/* The big memory for modules (bulk.c, tape.md T1). */
#ifndef JIM_OP1_BULK_H
#define JIM_OP1_BULK_H

#include <stdint.h>

/* 0x00100000-0x01BFFFFF: about 39 s of the tape's eight tracks (E235: the 4 MB above it, 0x01C00000, is the isolation
 * arena's second page: isolate_ops.c, docs/memory.md) */
#define JIM_OP1_BULK_BYTES (27u * 1024u * 1024u)

extern uint8_t jim_op1_bulk[JIM_OP1_BULK_BYTES];
/* Clears it by memory DMA (at most 3 s); 0 when done. */
int jim_op1_bulk_zero(void);
/* Zeroes `bytes` (a multiple of 4) at `p` (aligned to 4) by memory DMA; 0 when done (ADR 0008: jim_hal_clear). Main
 * loop only: memory DMA stream 0 is shared with the display's copies, which also run there. */
int jim_op1_mdma_zero(void *p, uint32_t bytes);
/* E188: `rows` rows of `row_words` 32-bit words from `src` (each row's start `row_modify` bytes after the last word of
 * the one before: negative to go down through memory) to `dst`, one after another, by memory DMA; 0 when done. */
int jim_op1_mdma_gather(void *dst, const void *src, uint16_t row_words, uint16_t rows, int16_t row_modify);
/* The screen stream's copy (usb.c's start of frame drives it): the same gather on memory DMA stream 1, which only this
 * uses and which has the lowest priority of all DMA (HRM rev 1.2 p6-7: MDMA1 destination 14, source 15), started and
 * left running. No cache maintenance: the caller's. _poll: 1 still running, 0 done or idle, -1 an error (stopped);
 * _stop: stops it at once (a copy dropped). */
void jim_op1_mdma1_gather_start(void *dst, const void *src, uint16_t row_words, uint16_t rows, int16_t row_modify);
int jim_op1_mdma1_poll(void);
void jim_op1_mdma1_stop(void);
/* E103: DMA before the core on the external bus (EBIU_AMGCTL's CDPRIO), as the stock application runs (E44:
 * 0x01F2, the reset value 0x00F2 plus CDPRIO). The panel's video DMA then always wins over the core's SDRAM accesses,
 * so no burst of the core's (a module's FFT, E101) can starve it and shift the picture. Call once, early. */
void jim_op1_sdram_dma_first(void);
/* The reset value's order back (core first), as TE-BOOT leaves it: only for jimos-os-bursttest's comparison run, since
 * a run from RAM inherits the bit from the image before. */
void jim_op1_sdram_core_first(void);
/* EBIU_AMGCTL now. */
uint16_t jim_op1_sdram_amgctl(void);

#endif
