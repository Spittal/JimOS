/*
 * The RAM store kept in the stock storage area (M7 storage stage 7, docs/plans/m7-full-hardware.md): a snapshot of
 * it as the file /jimos/store in TE's YAFFS2 (yaffs_read.c, yaffs_write.c), which TE-BOOT's installer never erases,
 * so the store outlives firmware updates. Main loop only, a step a call.
 *
 * The snapshot: a 32-byte header (magic "JYS1", the table's and the data's sizes, an FNV-1a of each), the RAM store's
 * file table, its used memory. A save writes a new /jimos/store (its first header, a page a step, its last header),
 * then removes the older ones, then sweeps JimOS's garbage once. A change to the store during a save abandons it
 * (the partial file removed); the next quiet moment starts again.
 *
 * The mount is fast (E127): only blocks carrying JimOS's mark are scanned, and a snapshot is trusted only if what it
 * recorded about TE's blocks (their newest sequence number) still holds; otherwise, or with no snapshot found, the
 * mount scans everything, and the next save records the state again. JimOS's /jimos directory is moved into a marked
 * block at the first save after a full mount.
 *
 * At start, after the mount (steps): the newest /jimos/store whose header and checksums hold is loaded file by file
 * into the RAM store, each file read straight into the store's free memory and adopted there; a file already in the
 * RAM store (saved since start) is kept. No snapshot: what the store holds (region A's, loaded at start) is saved
 * there, then region A is retired (`retire`: its snapshots erased, so a stale copy never loads again).
 */
#ifndef JIM_OP1_YAFFS_STORE_H
#define JIM_OP1_YAFFS_STORE_H

#include <stdint.h>

#include "yaffs_read.h"
#include "yaffs_write.h"

enum { JIM_YAFFS_STORE_MOUNTING, JIM_YAFFS_STORE_LOADING, JIM_YAFFS_STORE_READY, JIM_YAFFS_STORE_FAILED };

/* At start: `memory` for the index (4 MB for a unit's filesystem); the flash; `retire` erases region A (may be null).
 * 0, or -1 (too little memory: the store stays in RAM and region A). */
int jim_op1_yaffs_store_begin(jim_yaffs_page_fn read, jim_yaffs_flash flash, void *memory, uint32_t bytes,
                              int (*retire)(void));
/* Every main-loop pass. */
void jim_op1_yaffs_store_tick(uint32_t now_ms);
/* Where it is (JIM_YAFFS_STORE_*); 1 while saving; the files loaded at start; snapshots saved since start. */
int jim_op1_yaffs_store_state(void);
int jim_op1_yaffs_store_saving(void);
uint32_t jim_op1_yaffs_store_loaded(void);
uint32_t jim_op1_yaffs_store_saves(void);
/* M7 (ADR 0010): big files at /jimos/files/<path>, outside the snapshot: jim/hal.h's streaming (one at a time; -1
 * until the store is ready), a read in pieces (at most a few pages a call; -1: no such file), removal. */
int jim_op1_yaffs_store_stream_begin(const char *path, uint32_t head_bytes);
int32_t jim_op1_yaffs_store_stream(int handle, const void *data, uint32_t bytes);
int jim_op1_yaffs_store_stream_end(int handle, const void *head);
int32_t jim_op1_yaffs_store_read(const char *path, uint32_t offset, void *buf, uint32_t max);
int jim_op1_yaffs_store_remove(const char *path);
/* The mount's numbers, for the log; 1 if it scanned everything (0: only JimOS's blocks, E127). */
const jim_yaffs *jim_op1_yaffs_store_fs(void);
int jim_op1_yaffs_store_full(void);
/* jim/hal.h's jim_hal_storage_info, the stock area's part (its fields but the small-file store's): the block counts
 * as the mount found them and the writer keeps them, the big files' sizes. Cheap; no NAND access. */
struct jim_storage_info;
void jim_op1_yaffs_store_area(struct jim_storage_info *out);
/* jim/hal.h's jim_hal_storage_item: the stock firmware's top-level items. Computed from the index when the mount read
 * everything (TE's headers too) and kept in the store as STOCK_ITEMS_PATH, so a fast start (which reads only JimOS's
 * blocks, and is trusted only while TE's code hasn't written since) knows them too. A fast start that finds no such
 * file has its next start read everything, once. */
#define JIM_OP1_STOCK_ITEMS_PATH "system/stock-items"
int jim_op1_yaffs_store_item(uint32_t index, char *name, uint32_t name_max, uint32_t *bytes);

#endif
