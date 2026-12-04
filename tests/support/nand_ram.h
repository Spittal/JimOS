/*
 * A NAND in memory for the storage tests (platform/op1/src/yaffs_fs.c): blocks 132 to 132 + held - 1 kept; every other
 * block reads as marked bad, so the filesystem never goes there. It enforces what the chip and SAFETY.md S3 demand and
 * counts every breach in `violations`: nothing below block 132, never a bad block, a page programmed only when erased,
 * only well-formed pages (bytes 0-3 0xFF, an object from 0x10, a chunk not 0, the tags' ECC and the data's Hamming ECC
 * right). `cut_after` stops the flash after that many programs and erases (a power cut: those after it fail and
 * change nothing); `fail_program`/`fail_erase` make the Nth such operation fail as a worn block would.
 */
#ifndef JIM_TEST_NAND_RAM_H
#define JIM_TEST_NAND_RAM_H

#include <stdint.h>

#include "yaffs_fs.h"

#define NAND_RAM_PAGE (JIM_YAFFS_PAGE + JIM_YAFFS_SPARE)

typedef struct {
    uint8_t *mem; /* held * 64 * 2112 bytes */
    uint32_t held;
    long cut_after;          /* -1: never */
    long fail_program, fail_erase; /* the Nth program / erase fails (1-based); 0 never */
    uint32_t programs, erases, reads, marks, violations;
    uint32_t part_reads; /* reads of whole 256-byte parts (read_parts, as the unit's page mode, E136) */
    int core_only;       /* 1: no read_parts (the filesystem computes the ECC itself, as with the core's reads) */
    int cut;
} nand_ram;

void nand_ram_init(nand_ram *n, uint8_t *mem, uint32_t held);
jim_fs_flash nand_ram_flash(nand_ram *n);
/* The page's 2112 bytes (null outside the held blocks). */
uint8_t *nand_ram_page(nand_ram *n, uint32_t block, uint32_t page);
/* A page as TE's code writes it (tests' fixtures): data (null: 0xFF) and well-formed spare with these tags. */
void nand_ram_put(nand_ram *n, uint32_t block, uint32_t page, uint32_t seq, uint32_t obj, uint32_t chunk,
                  uint32_t bytes, const uint8_t *data);
/* A header page as TE's code writes it. */
void nand_ram_header(nand_ram *n, uint32_t block, uint32_t page, uint32_t seq, uint32_t id, uint32_t type,
                     uint32_t parent, const char *name, uint32_t size);
/* A hash of blocks a..b (data and spare). */
uint32_t nand_ram_hash(nand_ram *n, uint32_t a, uint32_t b);

#endif
