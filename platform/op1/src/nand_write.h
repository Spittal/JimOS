/* The NAND, written, only in JimOS's region (M6; nand_write.c; SAFETY.md S3). */
#ifndef JIM_OP1_NAND_WRITE_H
#define JIM_OP1_NAND_WRITE_H

#include <stdint.h>

/* JimOS's region: in the application area (TE-BOOT's installer erases blocks 4-131 at every install), above where an
 * image may reach (8 MiB: blocks 4-67) with room for the installer's retries. docs/plans/m6-storage.md, region A. */
#define JIM_NAND_REGION_FIRST 80u
#define JIM_NAND_REGION_LAST 131u

/* Erases a block of the region; 0, or -1 (outside the region, marked bad, timed out, or the chip's FAIL). */
int jim_nand_erase(uint32_t block);
/* Programs a page of an erased block of the region: 2048 bytes of data, 64 of spare whose bytes 0 and 63 (the mark
 * bytes) must be 0xFF. 0, or -1. */
int jim_nand_program(uint32_t block, uint32_t page, const uint8_t *data, const uint8_t *spare);

#endif
