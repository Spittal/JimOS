/*
 * JimOS's filesystem on the OP-1's NAND (ADR 0011): one YAFFS2 filesystem over blocks 132-4095, every file in it
 * JimOS's. Written from the on-NAND format (yaffs_format.h; E119-E124), not from any YAFFS code. Portable C: the flash
 * comes through callbacks (nand_read.c and nand_write.c on the unit; memory in tests; an op1emu NAND image on the
 * host), so the same code is tested on the host.
 *
 * The index (all in the memory given to jim_fs_begin, 1.5 MB on the unit):
 *   - a table of objects (YAFFS2 object id, type, parent, size, its newest header's page, its pages on the chip, name);
 *   - per file, a chunk map: a 3-byte page address (block << 6 | page) per 2 KB chunk, in one pool;
 *   - per block: its sequence number, pages written, pages live, state (free, used, bad, checkpoint).
 * Lookups go through two hashes (object id; parent and name). A directory's listing is sorted once and kept until
 * the namespace changes.
 *
 * Mounting (jim_fs_tick while mounting, a bounded step a call: about a page's worth of reads):
 *   1. every block's first spare (8 bytes): bad, free, TE-BOOT's checkpoint, or used with its sequence number;
 *   2. the used blocks newest first, as YAFFS2 scans them: each block's summary (page 63: one 768-byte read) or, without
 *      one, its pages' tags; the first header seen for an object is its newest, so its type, parent and size (the
 *      tags carry them) are known before its older data: a live file's map is sized once, a removed one's data is
 *      only counted;
 *   3. the live objects' names (each header's first 256 bytes);
 *   4. the namespace: what hangs from the root; leftover temporary files (".jimos.<id>.tmp": a write cut by a power
 *      cut) and older duplicates (a rename-over cut before the old file's removal) are queued for removal;
 *   5. the pages live in each block.
 *
 * Writing goes through a queue: a call copies the data into the queue's memory and returns; jim_fs_tick programs a
 * page a call. A whole file is atomic: its header under a temporary name (size 0), its chunks, its header under its
 * name with its size (the rename), then the file it replaces removed. Reads see the queue: a file still queued is read
 * from there (read-your-writes). A file written while it grows (jim_fs_stream_*) goes the same way, its first chunk
 * (the header's place) held until the end and written last.
 *
 * The rules (SAFETY.md S3), each checked here before the driver checks its own:
 *   - only blocks 132-4095; never a block marked bad; a block whose program or erase fails is marked bad (its live
 *     pages moved out first);
 *   - only pages JimOS erased this session are programmed, in order (a block is always erased before it is used);
 *   - a block is erased only when the index shows nothing live in it, checked page by page against its tags just
 *     before; TE-BOOT's checkpoint is erased before the first change of a session;
 *   - /OP1_vdk.ldr and /samsung.dat are never written or removed, and a block holding a live page of them is never
 *     collected;
 *   - JIM_YAFFS_RESERVE free blocks always stay (TE-BOOT's installer and its own garbage collection need them).
 *
 * Garbage collection: in the background, the used block with the fewest live pages first (any block); its live pages
 * copied a page a call, then it is erased. Blocks without a summary are rewritten when there is room, so mounts read one
 * page a block. When the free blocks near the reserve, it comes before the queue.
 */
#ifndef JIM_OP1_YAFFS_FS_H
#define JIM_OP1_YAFFS_FS_H

#include <stdint.h>

#include "yaffs_format.h"

#define JIM_YAFFS_RESERVE 32u /* free blocks never written by JimOS (SAFETY.md S3) */
#define JIM_FS_OBJECTS 4096u  /* objects in the index: files, directories, removed ones with pages left */
#define JIM_FS_OPS 512u       /* queued operations */
#define JIM_FS_LIST_MAX 1024u /* entries of one directory listed */

typedef struct {
    /* `n` bytes of page `page` of `block` from `column` (the spare at 2048): 0, or -1 */
    int (*read)(void *ctx, uint32_t block, uint32_t page, uint32_t column, uint8_t *out, uint32_t n);
    int (*erase)(void *ctx, uint32_t block);                                                          /* 0, or -1 */
    int (*program)(void *ctx, uint32_t block, uint32_t page, const uint8_t *data, const uint8_t *spare); /* 0, -1 */
    int (*mark_bad)(void *ctx, uint32_t block);                                                       /* 0, or -1 */
    void *ctx;
    /* Optional (0: `read`, the ECC computed here): `count` 256-byte parts of a page's data from part `first` into
     * `out`, with the Hamming ECC of each as read (ecc[2k], ecc[2k + 1]: ECC0, ECC1; the NFC's own on the unit, E136),
     * then, when the parts reach the data's end, `spare_n` spare bytes into `spare` in the same read. 1 read by the
     * controller (DMA: its bytes count for less in a mount step), 0 read by the core, -1 failed */
    int (*read_parts)(void *ctx, uint32_t block, uint32_t page, uint32_t first, uint32_t count, uint8_t *out,
                      uint16_t *ecc, uint8_t *spare, uint32_t spare_n);
} jim_fs_flash;

typedef struct {
    uint32_t id, parent, size, header; /* header: its newest header's page (block << 6 | page), 0 none */
    uint32_t name;                     /* in the name pool */
    uint32_t map, map_n;               /* its chunk map: entries map..map + map_n - 1 of the pool */
    uint32_t pages;                    /* its pages on the chip, every copy */
    uint16_t next;                     /* the name hash's chain: slot + 1 */
    uint16_t op;                       /* its queued write: op + 1 */
    uint8_t type, flags;
} jim_fs_object;

typedef struct {
    uint32_t sequence;
    uint16_t live;  /* pages the index needs */
    uint8_t used;   /* pages written */
    uint8_t state;  /* JIM_FS_B_* and the flags below */
} jim_fs_block;

typedef struct {
    uint8_t kind, state;
    uint16_t obj;
    uint32_t at, bytes; /* its data in the queue's memory */
    uint32_t step, chunk, pages; /* pages: what it will program at most (the room it holds) */
} jim_fs_op;

typedef struct {
    uint32_t blocks_free, blocks_used, blocks_bad, blocks_checkpoint;
    uint32_t objects, chunks, live_pages, dead_pages;
    uint32_t mount_reads, mount_bytes, mount_steps, summaries, no_summary, summary_gaps;
    uint32_t ecc_fixed, ecc_failed;
    uint32_t queued_bytes, queued_ops, queued_pages;
    uint32_t programs, erases, reads, gc_copies, gc_erases, marked_bad, cleanups;
    uint32_t fail; /* why a mount failed: 1 objects full, 3/4 the chunk pool full */
    uint32_t odd_headers; /* headers with an impossible size: kept as unreadable */
    uint32_t pool_used, pool_max;
} jim_fs_stats;

typedef struct {
    jim_fs_flash flash;
    int state; /* JIM_FS_MOUNTING, JIM_FS_READY, JIM_FS_FAILED */
    /* the index */
    jim_fs_block *blocks; /* indexed by block number */
    int space_ok;         /* E308: space_dead is the dead pages' count as the blocks are now (cleared by any change) */
    uint32_t space_dead;
    jim_fs_object *objects;
    uint16_t *id_hash, *name_hash, *order, *list;
    char *names;
    uint8_t *pool; /* chunk maps */
    uint32_t names_used, names_max, names_garbage, pool_used, pool_max, pool_garbage;
    uint32_t free_slot, max_sequence, next_id, gen;
    /* the queue */
    uint8_t *ring;
    uint32_t ring_size, ring_head, ring_tail, ring_live;
    jim_fs_op *ops;
    uint32_t op_head, op_count;
    /* writing */
    uint32_t cur, cur_page, cur_sequence, alloc_next;
    int checkpoint_dropped;
    uint8_t *summary, *data, *spare; /* the current block's summary; a page being written */
    /* garbage collection: the victim, its pages' tags, a page read to be copied */
    uint32_t gc_block, gc_page, gc_phase, gc_quiet, gc_idle_gen;
    jim_yaffs_tags *gc_tags;
    uint8_t *gc_valid, *gc_copy;
    int gc_urgent, gc_hard; /* gc_hard: collect anything with a dead page (jim_fs_collect_all) */
    uint32_t gc_have;        /* gc_copy holds this page + 1 */
    /* reads: the last page read, its parts checked */
    uint8_t *cache;
    uint32_t cache_addr, cache_parts;
    jim_yaffs_tags cache_tags;
    /* a whole file handed over in parts (one at a time, E306): its object, the bytes here so far */
    int fill;
    uint16_t fill_obj;
    uint32_t fill_bytes;
    /* the stream (one at a time) */
    int stream;
    uint16_t stream_obj;
    uint32_t stream_head, stream_fill, stream_chunks, stream_total, stream_close;
    uint8_t *stream_page, *stream_first;
    /* mounting */
    uint32_t phase, at, page, budget, tag_count, list_dir, list_gen, list_count;
    uint32_t sort_gap, sort_i; /* E150: the mount's sort of the blocks, resumed a step at a time */
    jim_fs_stats stats;
    uint32_t live_c; /* mounting's live count: the next chunk of the object at `at` (0: its header first) */
} jim_fs;

enum { JIM_FS_MOUNTING, JIM_FS_READY, JIM_FS_FAILED };

/* Starts a mount: `index` for the index (1.5 MB for a unit's 3,000 objects and 200,000 chunks), `queue` for queued
 * writes (the largest file written whole must fit). 0, or -1 (too little memory). */
int jim_fs_begin(jim_fs *fs, jim_fs_flash flash, void *index, uint32_t index_bytes, void *queue, uint32_t queue_bytes);
/* Every main-loop pass: while mounting, a step (about a page's worth of reads); then the background's work, at most
 * one NAND operation (a page read, a program, an erase; up to 16 spare reads count as one): the queue's next page,
 * or garbage collection. 1 if it did something, 0 if there was nothing to do, -1 failed (the mount). */
int jim_fs_tick(jim_fs *fs);
/* Nothing queued and nothing in the background due. */
int jim_fs_idle(const jim_fs *fs);

/* Paths from the root, '/'-separated ("samples/kick.wav"; "" the root; a leading '/' is ignored). */
/* The `index`-th entry of `dir` in name order (bytes): its name (cut to name_max), size, whether a directory. 0, or -1
 * past the end or no such directory. */
int jim_fs_list(jim_fs *fs, const char *dir, uint32_t index, char *name, uint32_t name_max, uint32_t *bytes,
                int *is_dir);
/* Up to `max` bytes of a file from `offset`: bytes read (0 at the end), -1 no such file or unreadable, -2 mounting. */
int32_t jim_fs_read(jim_fs *fs, const char *path, uint32_t offset, void *buf, uint32_t max);
/* A whole file, `head` then `body`, queued; atomic; its directories made. 0, or -1 (no room in the queue or on the
 * NAND, a protected file, a bad name, a directory there, or not mounted). */
int jim_fs_write(jim_fs *fs, const char *path, const void *head, uint32_t head_bytes, const void *body,
                 uint32_t body_bytes);
/* E306: the same whole file, handed over in parts so that no call copies more than the caller chooses (a 128 KB copy
 * held the main loop 9 ms on the unit). One at a time.
 *   begin  the file queued, `bytes` long, its directories made: 0, or -1 (jim_fs_write's refusals, or one is open).
 *          Nothing queued after it is written until it is whole, so its place in the order is this call's;
 *   part   its next bytes, copied before the call returns: 1 more to come, 0 all here (from now on it is written a
 *          page a tick and read as the file; until now the old file was), -1 failed (dropped: nothing of it written);
 *   abort  dropped, nothing of it written; the old file stays.
 * On the chip it is exactly what jim_fs_write leaves: the same pages in the same order. */
int jim_fs_write_begin(jim_fs *fs, const char *path, uint32_t bytes);
int jim_fs_write_part(jim_fs *fs, const void *data, uint32_t bytes);
void jim_fs_write_abort(jim_fs *fs);
/* A directory (and its parents) made; 0 also if it is there, -1 (a file there, a bad name, no room). */
int jim_fs_mkdir(jim_fs *fs, const char *path);
/* A file or a directory renamed or moved to `to` (its directories made), one header written; a file at `to` is
 * replaced (only a file, and removed after the header: a power cut between keeps the newer, as a write's rename does).
 * 0, or -1 (none, protected, a write of either still queued, a directory at `to`, a directory into itself, no room). */
int jim_fs_rename(jim_fs *fs, const char *from, const char *to);
/* A file, or an empty directory, queued for removal: 0, or -1 (none, protected, not empty). */
int jim_fs_remove(jim_fs *fs, const char *path);
/* 1 if `path` is one of TE-BOOT's files (/OP1_vdk.ldr, /samsung.dat): never written or removed. */
int jim_fs_protected(const char *path);
/* A file written while it grows (jim/hal.h): begin (0, or -1), stream (bytes taken, 0 come again, -1 no room), end
 * (1 more to do, 0 done, -1 failed), abort (the old file stays). */
int jim_fs_stream_begin(jim_fs *fs, const char *path, uint32_t head_bytes);
int32_t jim_fs_stream(jim_fs *fs, const void *data, uint32_t bytes);
int jim_fs_stream_end(jim_fs *fs, const void *head);
void jim_fs_stream_abort(jim_fs *fs);

/* What the index knows (no NAND access). */
void jim_fs_stats_of(const jim_fs *fs, jim_fs_stats *out);
/* The area's bytes: total (good blocks), free (erased, plus dead pages to reclaim), bad, the reserve. (Its count of
 * dead pages is kept between calls until the index changes: E308.) */
void jim_fs_space(jim_fs *fs, uint32_t *total, uint32_t *free_bytes, uint32_t *bad, uint32_t *reserve);
/* Collects every block it can (the host tool's gc): blocks erased. */
uint32_t jim_fs_collect_all(jim_fs *fs);

#endif
