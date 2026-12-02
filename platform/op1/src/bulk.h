/* The big memory for modules (bulk.c, tape.md T1). */
#ifndef JIM_OP1_BULK_H
#define JIM_OP1_BULK_H

#include <stdint.h>

#define JIM_OP1_BULK_BYTES (31u * 1024u * 1024u) /* 0x00100000-0x01FFFFFF: about 45 s of the tape's eight tracks */

extern uint8_t jim_op1_bulk[JIM_OP1_BULK_BYTES];
/* Clears it by memory DMA (at most 3 s); 0 when done. */
int jim_op1_bulk_zero(void);

#endif
