/*
 * The stock storage area's filesystem, read (M7 storage stage 3, docs/plans/m7-full-hardware.md): YAFFS2 as TE's code
 * lays it out on the OP-1's NAND, blocks 132-4095. Written from the on-NAND format as read from a unit (E119), not
 * from any YAFFS code. Read only: pages come through a callback, so the same code runs on the unit (nand_read.c), on
 * the host over an op1emu NAND image, and in tests.
 *
 * The format (E119):
 *   spare 0       the bad-block mark (page 0): 0xFF good, else retired
 *   spare 4-19    tags: sequence number, object id, chunk id, bytes (little-endian u32). A header chunk has bit 31
 *                 of the chunk id set and carries extra information: the object's type in the id's top 4 bits, its
 *                 parent in the chunk id's low 18 bits, a file's size in the bytes field
 *   spare 20-31   the tags' ECC (not checked here: a data chunk's tags are checked against the index on read)
 *   spare 32-63   the data's Hamming ECC, two 16-bit words (P1..P1024, then P1'..P1024') per 256 bytes (HRM 20-10)
 *   page 63       a block's summary when its tags say object 0x10: the tags of pages 0-62, 12 bytes each; an entry
 *                 of zeros is a page the summary doesn't know (written before a remount, E120): its tags are read
 *   sequence 0x21 a checkpoint block (skipped: this reader always scans)
 * A header page: type (u32), parent (u32), 2 bytes, the name (256 bytes, NUL-padded) at 10, a file's size (u32) at
 * 292 (checked against the tags for all 336 objects on a unit, E119).
 */
#ifndef JIM_OP1_YAFFS_READ_H
#define JIM_OP1_YAFFS_READ_H

#include <stdint.h>

#define JIM_YAFFS_FIRST_BLOCK 132u
#define JIM_YAFFS_BLOCKS 4096u
#define JIM_YAFFS_NAME_MAX 255u
#define JIM_YAFFS_ROOT 1u

enum { JIM_YAFFS_FILE = 1, JIM_YAFFS_SYMLINK = 2, JIM_YAFFS_DIR = 3, JIM_YAFFS_HARDLINK = 4, JIM_YAFFS_SPECIAL = 5 };

/* `n` bytes of page `page` of `block` from `column` (the spare at 2048): 0, or -1. */
typedef int (*jim_yaffs_page_fn)(void *ctx, uint32_t block, uint32_t page, uint32_t column, uint8_t *out, uint32_t n);

typedef struct {
    uint32_t id, parent, size, header; /* header: block << 6 | page; 0: none seen */
    uint32_t pages;                    /* its pages on the chip, every copy (for garbage collection) */
    uint32_t name;                     /* offset in the name pool */
    uint8_t type, live;
} jim_yaffs_object;

typedef struct {
    uint32_t key_obj, key_chunk, where; /* where: block << 6 | page, bytes << 18 */
} jim_yaffs_slot;

typedef struct {
    jim_yaffs_page_fn read;
    void *ctx;
    jim_yaffs_object *objects;
    uint32_t object_count, object_max;
    uint16_t *object_index; /* a hash of the objects by id: index + 1, 0 empty */
    uint32_t object_index_mask;
    char *names;
    uint32_t names_used, names_max;
    jim_yaffs_slot *slots;
    uint32_t slot_mask, chunks;
    uint8_t *page; /* 2048 + 64 */
    uint32_t *order; /* the used blocks: (sequence, block) */
    int phase;       /* 1-3 mounting, 0 mounted, -1 failed */
    uint32_t next, cleared;
    /* what the mount found */
    uint32_t blocks_used, blocks_free, blocks_retired, blocks_checkpoint, summaries, summary_gaps;
    uint32_t ecc_fixed, ecc_failed;
    /* for a writer (yaffs_write.c): the newest sequence number and the highest object id anywhere (deleted ones and
     * stray chunks included), the free blocks (erased at page 0: one bit each from block 132), the checkpoint's */
    uint32_t max_sequence, max_object;
    /* the fast mount (M7, E127): `jimos_only` set before stepping scans only blocks carrying JimOS's mark ("JIM" in
     * spare bytes 1-3), so it knows only JimOS's files. `te_max_sequence`: the newest sequence among the blocks
     * without the mark, in either mount: if it differs from what a save recorded, TE's code has written since. */
    int jimos_only;
    uint32_t te_max_sequence, order_count;
    /* E129: set before stepping, data chunks in blocks without JimOS's mark aren't indexed (headers still are): the
     * store never reads TE's files, and TE's 171,000 chunks took most of the index's memory. */
    int skip_te_data;
    uint8_t marked[(JIM_YAFFS_BLOCKS - JIM_YAFFS_FIRST_BLOCK + 7u) / 8u]; /* blocks carrying JimOS's mark */
    uint8_t free_map[(JIM_YAFFS_BLOCKS - JIM_YAFFS_FIRST_BLOCK + 7u) / 8u];
    uint16_t checkpoint[32];
} jim_yaffs;

/* Scans blocks 132-4095 and indexes every object and data chunk, in `memory` (a few MB for a full unit: objects,
 * names and a hash of the chunks). 0, or -1: a read failed, or the memory was too small. All at once: */
int jim_yaffs_mount(jim_yaffs *fs, jim_yaffs_page_fn read, void *ctx, void *memory, uint32_t bytes);
/* Or a little at a time, for the main loop (the audio is serviced there): begin (0, or -1: too little memory), then
 * step until it returns 0 (mounted) or -1 (failed); 1 while there is more. A step reads at most 16 spares or one
 * block's summary or one header (on the unit a few milliseconds). */
int jim_yaffs_begin(jim_yaffs *fs, jim_yaffs_page_fn read, void *ctx, void *memory, uint32_t bytes);
int jim_yaffs_step(jim_yaffs *fs);
/* The object at `path` ("/content/audio/drum/drum_0.raw"; "/" the root), or 0. */
uint32_t jim_yaffs_lookup(const jim_yaffs *fs, const char *path);
/* The `index`-th live entry of directory `dir` (in the index's order): its object; 0 past the end. */
uint32_t jim_yaffs_entry(const jim_yaffs *fs, uint32_t dir, uint32_t index);
/* An object's type, size, name (null if no such live object). */
const jim_yaffs_object *jim_yaffs_object_of(const jim_yaffs *fs, uint32_t id);
const char *jim_yaffs_name(const jim_yaffs *fs, const jim_yaffs_object *o);
/* Up to `n` bytes of a file from `offset`, each page's data corrected by its Hamming ECC: bytes read (0 at the
 * end), or -1 (no such file, a read failed, or an error the ECC can't correct). */
int32_t jim_yaffs_read(jim_yaffs *fs, uint32_t id, uint32_t offset, void *buf, uint32_t n);

/* For the writer (yaffs_write.c): a page it wrote, into the index as the mount's scan would take it (0, or -1: no
 * room); then, for a header, the object as that header says (its name copied). */
int jim_yaffs_note_chunk(jim_yaffs *fs, uint32_t block, uint32_t page, uint32_t obj, uint32_t chunk, uint32_t bytes);
int jim_yaffs_note_header(jim_yaffs *fs, uint32_t id, uint32_t type, uint32_t parent, const char *name, uint32_t size);

/* For garbage collection (yaffs_write.c): 1 if nothing in `block` is live, given its 64 pages' spares (a header
 * that is an object's newest and live, or a deleted object's newest while other pages of it remain elsewhere; a data
 * chunk that is the newest copy of a live file's, within its size: those are live). Then, once it's erased, its
 * pages forgotten. */
int jim_yaffs_block_dead(const jim_yaffs *fs, uint32_t block, const uint8_t spares[64][64]);
void jim_yaffs_forget_block(jim_yaffs *fs, uint32_t block, const uint8_t spares[64][64]);

/* The NFC's Hamming ECC of 256 bytes: ECC0 (P1..P1024) and ECC1 (P1'..P1024'). */
void jim_yaffs_hamming(const uint8_t *data, uint16_t *ecc0, uint16_t *ecc1);
/* 256 bytes checked against their stored ECC: 0 clean, 1 one bit corrected (in place), -1 uncorrectable. */
int jim_yaffs_correct(uint8_t *data, uint16_t ecc0, uint16_t ecc1);

#endif
