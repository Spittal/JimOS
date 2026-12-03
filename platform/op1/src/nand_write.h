/* The NAND, written, only in JimOS's region (M6; nand_write.c; SAFETY.md S3). */
#ifndef JIM_OP1_NAND_WRITE_H
#define JIM_OP1_NAND_WRITE_H

#include <stdint.h>

/* JimOS's region: in the application area (TE-BOOT's installer erases blocks 4-131 at every install), above where an
 * image may reach (8 MiB: blocks 4-67) with room for the installer's retries. docs/plans/m6-storage.md, region A. */
#define JIM_NAND_REGION_FIRST 80u
#define JIM_NAND_REGION_LAST 131u
/* The stock storage area, TE's YAFFS2 (M7, docs/plans/m7-full-hardware.md; the owner's approval 2026-12-03, SAFETY.md
 * S3): written only as the guards in nand_write.c allow, which keep every block holding TE's or the stock's data out
 * of reach. */
#define JIM_NAND_YAFFS_FIRST 132u
#define JIM_NAND_YAFFS_LAST 4095u

/* Erases a block; 0, or -1 (refused, timed out, or the chip's FAIL). Region A: any unmarked block. The YAFFS2 area:
 * only an unmarked block whose page 0 is erased (free), a checkpoint's (sequence 0x21), or one whose every written
 * page carries JimOS's mark ("JIM" in spare bytes 1-3: a block JimOS wrote whole). */
int jim_nand_erase(uint32_t block);
/* Programs a page: 2048 bytes of data, 64 of spare. 0, or -1. Region A: an unmarked block, spare bytes 0 and 63 (the
 * mark bytes) 0xFF. The YAFFS2 area: an unmarked block, the page reading erased (data and spare), spare byte 0 0xFF
 * and bytes 1-3 JimOS's mark, well-formed (an object id from 0x10, a chunk id not 0, the tags' ECC and the data's
 * Hamming ECC both right: E124), a sequence number that is neither erased nor a checkpoint's; page 0 only in a free block, a later page only
 * where page 0 carries the same sequence number (a block JimOS started, never TE's). */
int jim_nand_program(uint32_t block, uint32_t page, const uint8_t *data, const uint8_t *spare);

#endif
