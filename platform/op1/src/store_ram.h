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
/* The backup over USB (store_usb.c): table entry `i` (0 to JIM_OP1_STORE_FILES - 1): 0 with its path, bytes and size
 * if it holds a file, else -1. */
#define JIM_OP1_STORE_FILES 128u
int jim_op1_store_entry(unsigned i, const char **path, const uint8_t **bytes, uint32_t *size);
/* M7 (yaffs_store.c): entry `i` of a snapshot's file table (as jim_op1_store_parts gave it, `table_bytes` long): 0
 * with its path, its place in the snapshot's memory and its size if it holds a file, else -1. */
int jim_op1_store_table_entry(const uint8_t *table, uint32_t table_bytes, unsigned i, const char **path, uint32_t *at,
                              uint32_t *size);
/* The memory after the files, where a restore puts a file it receives before writing it: jim_hal_store_write of
 * exactly that memory adopts it in place, without a copy. Any write or removal reuses it. */
void jim_op1_store_free(uint8_t **at, uint32_t *bytes);

#endif
