/*
 * The storage area's on-NAND format (ADR 0011): YAFFS2 as TE-BOOT reads it on the OP-1's NAND, blocks 132-4095.
 * Written from the format read off a unit (E119-E121), not from any YAFFS code. Portable C, no hardware.
 *
 * A page: 2048 bytes of data, 64 of spare:
 *   spare 0       the bad-block mark (pages 0 and 1): 0xFF good, else retired. Always 0xFF in a page JimOS writes
 *   spare 1-3     0xFF
 *   spare 4-19    tags: sequence number, object id, chunk id, bytes (little-endian u32). A header chunk has bit 31 of
 *                 the chunk id set and carries extra information: the object's type in the id's top 4 bits, its
 *                 parent in the chunk id's low 18 bits (bit 30: a shrink header), a file's size in the bytes field
 *   spare 20-31   the tags' ECC (E121): a column parity byte, three 0xFF, two 32-bit line parities
 *   spare 32-63   the data's Hamming ECC, the NFC's (HRM rev 1.2 p. 20-10): per 256 bytes ECC0 (P1..P1024) then
 *                 ECC1 (P1'..P1024'), little-endian 16-bit words
 * Page 63 of a block, tagged object 0x10, holds its summary: the tags (object, chunk, bytes) of pages 0-62, 12 bytes
 * each; an entry of zeros is a page the summary doesn't know (E120). Sequence 0x21 marks a checkpoint's block (TE-BOOT
 * writes one at every start, E118).
 * A header's data: type (u32), parent (u32), 2 bytes, the name (NUL-padded, bytes 10-265), mode at 268, a file's
 * size at 292, the shrink flag at 508 (E121).
 */
#ifndef JIM_OP1_YAFFS_FORMAT_H
#define JIM_OP1_YAFFS_FORMAT_H

#include <stdint.h>

#define JIM_YAFFS_PAGE 2048u
#define JIM_YAFFS_SPARE 64u
#define JIM_YAFFS_PAGES 64u
#define JIM_YAFFS_FIRST_BLOCK 132u /* SAFETY.md S3: blocks 0-131 are TE-BOOT's and its installer's, never JimOS's */
#define JIM_YAFFS_BLOCKS 4096u
#define JIM_YAFFS_NAME_MAX 255u
#define JIM_YAFFS_SUMMARY_OBJECT 0x10u
#define JIM_YAFFS_SUMMARY_BYTES (63u * 12u)
#define JIM_YAFFS_CHECKPOINT_SEQUENCE 0x21u
#define JIM_YAFFS_HEADER_FLAG 0x80000000u
#define JIM_YAFFS_SHRINK_FLAG 0x40000000u

/* YAFFS2's fixed objects: the root, lost+found, the unlinked and the deleted directories. */
enum { JIM_YAFFS_ROOT = 1, JIM_YAFFS_LOST = 2, JIM_YAFFS_UNLINKED = 3, JIM_YAFFS_DELETED = 4 };
enum { JIM_YAFFS_FILE = 1, JIM_YAFFS_SYMLINK = 2, JIM_YAFFS_DIR = 3, JIM_YAFFS_HARDLINK = 4, JIM_YAFFS_SPECIAL = 5 };

typedef struct {
    uint32_t sequence, object, chunk, bytes;
} jim_yaffs_tags;

uint32_t jim_yaffs_le32(const uint8_t *p);
void jim_yaffs_put32(uint8_t *p, uint32_t v);

/* The NFC's Hamming ECC of 256 bytes: ECC0 (P1..P1024) and ECC1 (P1'..P1024'), 11 bits each. */
void jim_yaffs_hamming(const uint8_t *data, uint16_t *ecc0, uint16_t *ecc1);
/* 256 bytes checked against their stored ECC: 0 clean (or no ECC stored: 0xFFFF, as mkyaffs2 writes), 1 one bit
 * corrected (in place, or in the ECC itself), -1 uncorrectable. */
int jim_yaffs_correct(uint8_t *data, uint16_t ecc0, uint16_t ecc1);
/* As jim_yaffs_correct, with the data's ECC already computed (c0, c1: by jim_yaffs_hamming, or by the NFC as it read
 * the data, E136). */
int jim_yaffs_correct_ecc(uint8_t *data, uint16_t ecc0, uint16_t ecc1, uint16_t c0, uint16_t c1);
/* The `part`-th 256 bytes of a page checked against its spare's ECC words: as jim_yaffs_correct. */
int jim_yaffs_correct_part(uint8_t *data, const uint8_t *spare, uint32_t part);
/* The same with the data's ECC already computed (ecc[0] ECC0, ecc[1] ECC1). */
int jim_yaffs_correct_part_ecc(uint8_t *data, const uint8_t *spare, uint32_t part, const uint16_t ecc[2]);

/* The tags' ECC (spare 20-31) over the 16 tag bytes (spare 4-19), fitted to 5,433 tags from a unit (E121). */
void jim_yaffs_tags_ecc(const uint8_t tags[16], uint8_t out[12]);
/* The 16 tag bytes checked against their ECC: 0 clean (or no ECC stored), 1 one bit corrected (in place, or one in
 * the ECC), -1 uncorrectable. */
int jim_yaffs_tags_correct(uint8_t tags[16], const uint8_t ecc[12]);
/* The tags from a spare (bytes 4-31 at least: `spare` points at byte 0), corrected: 0, or -1 (uncorrectable). */
int jim_yaffs_tags_of(const uint8_t *spare, jim_yaffs_tags *out);

/* A page's spare as JimOS writes it: bytes 0-3 0xFF, the tags, their ECC, the data's Hamming ECC. */
void jim_yaffs_spare(const jim_yaffs_tags *t, const uint8_t data[JIM_YAFFS_PAGE], uint8_t spare[JIM_YAFFS_SPARE]);

/* A header's data as TE's code lays it out (E121): `name` at most JIM_YAFFS_NAME_MAX bytes; `shrink` 1 for a
 * removal's header. Its tags: jim_yaffs_header_tags. */
void jim_yaffs_header(uint8_t data[JIM_YAFFS_PAGE], uint32_t type, uint32_t parent, const char *name, uint32_t size,
                      int shrink);
void jim_yaffs_header_tags(jim_yaffs_tags *t, uint32_t sequence, uint32_t id, uint32_t type, uint32_t parent,
                           uint32_t size, int shrink);

#endif
