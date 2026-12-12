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

#ifdef JIM_NAND_UNMARK_SET
/* E383 (SAFETY.md S3's exception): erases a block JimOS marked through E380's fault, if it is one of the blocks listed
 * in nand_write.c and both its marks are still 00h: 0 erased and read back blank; 1 left (not marked as the survey
 * found); -1 the erase failed or left a byte, the block marked again; -2 not a listed block, nothing sent. */
int jim_nand_unmark(uint32_t block);
#endif

/* Page reads by the controller's page mode (E136; HRM rev 1.2 p. 20-8, 20-14): `count` 256-byte parts of page `page`
 * of `block` from part `first` into `out` by DMA channel 2, and the Hamming ECC the controller computed over each
 * (ecc[2k] ECC0, P1..P1024; ecc[2k + 1] ECC1, P1'..P1024'; as the spare stores them, E119); then, when the parts reach
 * the page's end, `spare_n` spare bytes by the core, in the same read. Only read commands reach the chip (nand_read.c's).
 * `out` in SDRAM or L1 data banks A or B, 2-byte aligned (the DMA can't reach the scratchpad). 0, or -1: not done
 * (refused, or the page mode off or failed): the caller reads by the core (jim_nand_read). */
int jim_nand_read_parts(uint32_t block, uint32_t page, uint32_t first, uint32_t count, uint8_t *out, uint16_t *ecc,
                        uint8_t *spare, uint32_t spare_n);
/* The page mode: 1 usable; -1 off, DMA2 not the NFC's (its PERIPHERAL_MAP into *pmap); -2 off after a failed read;
 * -3 off, the controller left holding a page read (the core's path blocked until a restart). */
int jim_nand_dma_state(uint16_t *pmap);

#endif
