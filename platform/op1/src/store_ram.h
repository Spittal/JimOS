/* The unit's storage in SDRAM until NAND (store_ram.c, ADR 0009). */
#ifndef JIM_OP1_STORE_RAM_H
#define JIM_OP1_STORE_RAM_H

#include <stdint.h>

/* The memory the files live in (SDRAM; gone at restart). Call once at start, before the core. */
void jim_op1_store_init(void *memory, uint32_t bytes);

#endif
