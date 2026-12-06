/*
 * The unit's storage (ADR 0011): jim/hal.h's jim_hal_store_* and jim_hal_storage_info over JimOS's filesystem on the
 * NAND (yaffs_fs.h). Portable: the flash comes in through jim_op1_store_begin (nand_read.c and nand_write.c on the
 * unit; a NAND in memory in tests, an op1emu NAND image in the host tool). Main loop only.
 */
#ifndef JIM_OP1_STORE_NAND_H
#define JIM_OP1_STORE_NAND_H

#include <stdint.h>

#include "yaffs_fs.h"

/* At start: the mount begins (jim_op1_store_tick finishes it). `index` 1.5 MB, `queue` the write queue's memory (the
 * largest file written whole must fit). 0, or -1 (too little memory: no storage). */
int jim_op1_store_begin(jim_fs_flash flash, void *index, uint32_t index_bytes, void *queue, uint32_t queue_bytes);
/* Every main-loop pass: a mount step, or at most one NAND operation of the background's (jim_fs_tick). */
int jim_op1_store_tick(void);
/* The filesystem, for the log and the USB requests. */
jim_fs *jim_op1_store_fs(void);
/* Disk mode (disk_mode.c): 1 holds every write through jim/hal.h (the computer has the files: they must not change
 * under it); reads go on. 0 lets them through again. */
void jim_op1_store_freeze(int on);

#endif
