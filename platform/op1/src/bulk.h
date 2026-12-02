/* The big memory for modules (bulk.c, tape.md T1). */
#ifndef JIM_OP1_BULK_H
#define JIM_OP1_BULK_H

#include <stdint.h>

#define JIM_OP1_BULK_BYTES (31u * 1024u * 1024u) /* 0x00100000-0x01FFFFFF: about 45 s of the tape's eight tracks */

extern uint8_t jim_op1_bulk[JIM_OP1_BULK_BYTES];
/* Clears it by memory DMA (at most 3 s); 0 when done. */
int jim_op1_bulk_zero(void);
/* Zeroes `bytes` (a multiple of 4) at `p` (aligned to 4) by memory DMA; 0 when done (ADR 0008: jim_hal_clear). Main
 * loop only: memory DMA stream 0 is shared with the display's copies, which also run there. */
int jim_op1_mdma_zero(void *p, uint32_t bytes);

#endif
