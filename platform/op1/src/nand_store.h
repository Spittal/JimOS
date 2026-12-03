/* The RAM store kept on the NAND as snapshots (M6 stage 3, docs/plans/m6-storage.md). Main loop only. */
#ifndef JIM_OP1_NAND_STORE_H
#define JIM_OP1_NAND_STORE_H

#include <stdint.h>

/* At start, after jim_op1_store_init and jim_bch_init: the newest whole snapshot into the RAM store. 0 loaded, 1 none
 * found (the store stays empty), -1 a snapshot found but none readable. */
int jim_op1_nand_store_load(void);
/* Every main-loop pass: once the store has changed and been quiet for a while, a snapshot is saved, a step a pass
 * (an erase or a page). */
void jim_op1_nand_store_tick(uint32_t now_ms);
/* 1 while a snapshot is being saved; the sequence number of the newest saved (0: none). */
int jim_op1_nand_store_saving(void);
uint32_t jim_op1_nand_store_sequence(void);
/* 1 if the store's newest version was too big for an area, so not saved (it stays in RAM until restart). */
int jim_op1_nand_store_too_big(void);
/* M7 (yaffs_store.c): the store moved to the stock area, region A's snapshots erased, a block a call: 1 while more,
 * 0 done (at once if there was no snapshot). */
int jim_op1_nand_store_retire_step(void);

#endif
