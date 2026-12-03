/* The unit's storage in SDRAM until NAND (store_ram.c, ADR 0009). */
#ifndef JIM_OP1_STORE_RAM_H
#define JIM_OP1_STORE_RAM_H

#include <stdint.h>

/* The memory the files live in (SDRAM; gone at restart). Call once at start, before the core. */
void jim_op1_store_init(void *memory, uint32_t bytes);
/* M6 (nand_store.c): the store's file table and memory, for a snapshot, and how much of the memory is used. */
void jim_op1_store_parts(uint8_t **table, uint32_t *table_bytes, uint8_t **memory, uint32_t *bytes_used);
/* After a snapshot was copied into the table and memory: its used bytes; 0, or -1 (the table didn't fit them: the
 * store is emptied). */
int jim_op1_store_loaded(uint32_t bytes_used);
/* A count that changes at every write and removal. */
uint32_t jim_op1_store_generation(void);

#endif
