/* The NAND, written: the storage area only (nand_write.c; SAFETY.md S3, ADR 0011). */
#ifndef JIM_OP1_NAND_WRITE_H
#define JIM_OP1_NAND_WRITE_H

#include <stdint.h>

/* The storage area: one YAFFS2 filesystem, JimOS's. Blocks 0-131 (TE-BOOT, 0-3, and the application area its
 * installer manages, 4-131) are never programmed or erased. */
#define JIM_NAND_STORAGE_FIRST 132u
#define JIM_NAND_STORAGE_LAST 4095u

/* Erases a block of the storage area that isn't marked bad (spare byte 0 of pages 0 and 1 0xFF): 0, or -1 (refused,
 * timed out, or the chip's FAIL). That the block holds nothing live is the filesystem's to know (yaffs_fs.c). */
int jim_nand_erase(uint32_t block);
/* Programs a page of the storage area: 2048 bytes of data, 64 of spare. 0, or -1. Refused unless well-formed (E124):
 * spare bytes 0-3 0xFF, an object id from 0x10, a chunk id other than 0, a sequence number neither erased nor a
 * checkpoint's, the tags' ECC (spare 20-31) and the data's Hamming ECC (spare 32-63) both right; and unless the page
 * is erased in a block not marked bad: known when this driver erased the block and has programmed its pages in order
 * since, else read from the chip first. */
int jim_nand_program(uint32_t block, uint32_t page, const uint8_t *data, const uint8_t *spare);
/* Marks a block of the storage area bad as the datasheet says (Micron MT29F4G08ABBDA, "Error Management", p. 107:
 * 00h at the first spare byte; on pages 0 and 1, as TE's code retires a block, E119): after a failed program or erase.
 * 0, or -1. */
int jim_nand_mark_bad(uint32_t block);

#endif
