/*
 * The stock storage area's YAFFS2, written (M7 storage stage 4, docs/plans/m7-full-hardware.md): new files and
 * directories, and removal, in the format TE's code writes (E119-E121), over a mounted reader (yaffs_read.h). Written
 * from that format, not from any YAFFS code. Erase and program come through callbacks: on the host over an op1emu
 * NAND image, in tests over memory; on the unit only once the owner approves (SAFETY.md S3).
 *
 * The rules, so TE-BOOT and the stock firmware keep reading the filesystem:
 *   - before the first write, TE's checkpoint is erased (its blocks become free): TE's next mount scans everything,
 *     as JimOS's reader does, instead of trusting a checkpoint that doesn't know JimOS's blocks;
 *   - only free blocks are written (erased first), each with a sequence number above every one in use; a used,
 *     retired or checkpoint block is never touched, nor any block below 132;
 *   - JIM_YAFFS_RESERVE free blocks are always left for TE's own garbage collection;
 *   - a file is a header (size 0), its data, then a header with its size: cut anywhere, it is absent, empty or
 *     whole up to its last header; a full block gets a summary (page 63), as TE's do;
 *   - a removal is TE's: one header moving the object to the deleted directory, named "deleted", size 0, shrinking.
 * Tags carry TE's tags ECC (spare 20-31) and the data the NFC's Hamming ECC (spare 32-63).
 */
#ifndef JIM_OP1_YAFFS_WRITE_H
#define JIM_OP1_YAFFS_WRITE_H

#include "yaffs_read.h"

#define JIM_YAFFS_RESERVE 32u
/* Every page JimOS writes carries "JIM" in spare bytes 1-3 (TE's code leaves them 0xFF and ignores them, E124), so
 * the driver can tell a block JimOS wrote from TE's by reading it (nand_write.c). */
#define JIM_YAFFS_MARK_1 'J'
#define JIM_YAFFS_MARK_2 'I'
#define JIM_YAFFS_MARK_3 'M'

typedef struct {
    int (*erase)(void *ctx, uint32_t block);                       /* 0, or -1 (failed) */
    int (*program)(void *ctx, uint32_t block, uint32_t page, const uint8_t *data, const uint8_t *spare); /* same */
    void *ctx;
} jim_yaffs_flash;

typedef struct {
    jim_yaffs *fs;
    jim_yaffs_flash flash;
    uint32_t block, page, sequence; /* the block being written (0: none yet) and its next page */
    uint32_t collect_next;          /* garbage collection: the next block to look at */
    uint8_t spares[64][64];
    int checkpoint_gone;
    uint8_t summary[63u * 12u];
    uint8_t data[2048], spare[64], keep[2048]; /* keep: a page's data while the summary goes out */
    char name[256];
} jim_yaffs_writer;

/* A step due before the next page can be written (TE's checkpoint dropped, a block's summary, a new block erased),
 * taken now: 1 if one was taken, 0 if none is due, -1 on a failure. A caller that writes a page a main-loop pass calls
 * it first and writes only when it returns 0, so no pass holds more than one NAND operation. */
int jim_yaffs_ready_step(jim_yaffs_writer *w);

void jim_yaffs_writer_init(jim_yaffs_writer *w, jim_yaffs *fs, jim_yaffs_flash flash);
/* A new file `name` in directory `dir` ("/" or "/a/b") holding `bytes` bytes: its object id, or 0 (no such
 * directory, the name taken or invalid, no room, or a flash error). */
uint32_t jim_yaffs_create(jim_yaffs_writer *w, const char *dir, const char *name, const void *data, uint32_t bytes);
/* The same a step at a time (a main-loop step a page): a new file's first header (size 0; `duplicate_ok`: even if the
 * name is taken, for a file replaced by writing its new copy before removing the old), its object id or 0; then its
 * chunks (1, 2, ...: at most 2048 bytes each, all but the last full), 0 or -1; then its last header with its size.
 * Cut anywhere, the file is there with size 0, or whole. */
uint32_t jim_yaffs_open_new(jim_yaffs_writer *w, const char *dir, const char *name, int duplicate_ok);
int jim_yaffs_append(jim_yaffs_writer *w, uint32_t id, uint32_t chunk, const void *data, uint32_t bytes);
int jim_yaffs_close_new(jim_yaffs_writer *w, uint32_t id, uint32_t bytes);
/* A new directory: its object id, or 0. */
uint32_t jim_yaffs_mkdir(jim_yaffs_writer *w, const char *dir, const char *name);
/* Removes a file or an empty directory, by path or by object id: 0, or -1. */
int jim_yaffs_remove(jim_yaffs_writer *w, const char *path);
int jim_yaffs_remove_id(jim_yaffs_writer *w, uint32_t id);

/* Free blocks now (the writer keeps JIM_YAFFS_RESERVE of them for TE's garbage collection). */
uint32_t jim_yaffs_free_blocks(const jim_yaffs *fs);

/* An object's header written again as it is, into JimOS's current block (a directory's header moved into a block
 * carrying JimOS's mark, so the fast mount finds it, E127): 0, or -1. */
int jim_yaffs_touch(jim_yaffs_writer *w, uint32_t id);

/* JimOS's garbage collection, a block a call (a main-loop step: 64 spares read, perhaps an erase): the next used block
 * after the last one looked at, if every written page in it is JimOS's (its mark) and nothing in it is live
 * (jim_yaffs_block_dead), is erased and becomes free. TE's blocks are never touched (and the driver refuses them).
 * 1 a block erased, 0 none (this one kept, or not JimOS's), -1 a flash error. */
int jim_yaffs_collect(jim_yaffs_writer *w);

/* The tags ECC TE's code keeps in spare 20-31 (fitted to 5,433 tags read from a unit, E121): over the 16 tag bytes,
 * a column parity byte, then two line parities. */
void jim_yaffs_tags_ecc(const uint8_t tags[16], uint8_t out[12]);

#endif
