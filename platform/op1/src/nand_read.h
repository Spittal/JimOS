/* The NAND, read only (M6 stage 4, docs/further-reading/plans/m6-storage.md; SAFETY.md S3, read-only NAND code). */
#ifndef JIM_OP1_NAND_READ_H
#define JIM_OP1_NAND_READ_H

#include <stdint.h>

#define JIM_NAND_PAGE 2048u      /* bytes of data a page (Micron MT29F4G08ABBDA) */
#define JIM_NAND_SPARE 64u       /* and of spare */
#define JIM_NAND_PAGES 64u       /* pages a block */
#define JIM_NAND_BLOCKS 4096u

/* RESET (FFh), then waits for the chip. 0, or -1 if it never came ready. */
int jim_nand_reset(void);
/* READ ID (90h, address 00h): five bytes (MT29F4G08ABBDA: 2C AC 90 15 56; byte 4 bit 7 is set when the internal ECC
 * is on). 0, or -1. */
int jim_nand_read_id(uint8_t id[5]);
/* `n` bytes of page `page` of `block` from `column` (0..2111: the spare at 2048), by the core (no DMA). 0, or -1. */
int jim_nand_read(uint32_t block, uint32_t page, uint32_t column, uint8_t *out, uint32_t n);
/* A page read begun (00h, the column and row, 30h) and the chip ready (its R/B risen): the bytes from `column` then
 * come out in order, by jim_nand_read_more or the controller's page mode (nand_write.c's jim_nand_read_parts). 0, or
 * -1. */
int jim_nand_read_begin(uint32_t block, uint32_t page, uint32_t column);
/* The next `n` bytes of the page read begun, by the core. 0, or -1. */
int jim_nand_read_more(uint8_t *out, uint32_t n);
/* READ STATUS (70h). 0..255, or -1. */
int jim_nand_status(void);
/* The controller's timing register, as TE-BOOT left it (this code never writes it). */
uint16_t jim_nand_ctl(void);
/* E376: NFC_STAT as it is (a read): for the log when the reset isn't answered. */
uint16_t jim_nand_stat(void);
/* E380: its interrupt status (HRM rev 1.2 p20-18: RD_RDY, WB_OVF, WB_EDGE, NBUSYIRQ), a read. */
uint16_t jim_nand_irqstat(void);

#endif
