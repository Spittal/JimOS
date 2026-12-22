/* The big memory for modules (bulk.c, tape.md T1). */
#ifndef JIM_OP1_BULK_H
#define JIM_OP1_BULK_H

#include <stdint.h>

/* 0x00400000-0x01BFFFFF: the tape's eight tracks (E235: the 4 MB above it, 0x01C00000, is the isolation arena's second
 * page: isolate_ops.c, docs/memory.md). E414: it began at 1 MB, but an isolated tape is lent only whole 4 MB pages
 * without the core's code in them (E286), so the 3 MB below 4 MB was never written: module code has it now. */
#define JIM_OP1_BULK_BYTES (24u * 1024u * 1024u)

extern uint8_t jim_op1_bulk[JIM_OP1_BULK_BYTES];
/* Zeroes `bytes` (a multiple of 4) at `p` (aligned to 4) by memory DMA; 0 when done (ADR 0008: jim_hal_clear). Main
 * loop only: memory DMA stream 0 is shared with the display's copies, which also run there. */
int jim_op1_mdma_zero(void *p, uint32_t bytes);
/* E103: DMA before the core on the external bus (EBIU_AMGCTL's CDPRIO), as the stock application runs (E44:
 * 0x01F2, the reset value 0x00F2 plus CDPRIO). The panel's video DMA then always wins over the core's SDRAM accesses,
 * so no burst of the core's (a module's FFT, E101) can starve it and shift the picture. Call once, early. */
void jim_op1_sdram_dma_first(void);
/* EBIU_AMGCTL now. */
uint16_t jim_op1_sdram_amgctl(void);

#endif
