/*
 * The NAND, written (M6 stage 2, docs/plans/m6-storage.md; SAFETY.md S3). Two places, every erase and program checked
 * against them (and the chip read) before any command reaches it:
 *   - JimOS's region, blocks 80-131 of the application area, which TE-BOOT's own installer erases at every install:
 *     a block that carries a bad-block mark (Micron's: spare byte 0 of page 0; the boot ROM's: spare byte 63 of
 *     pages 0 and 1) is refused, and JimOS never writes those spare bytes, so a mark there is never its own;
 *   - the stock storage area, TE's YAFFS2, blocks 132-4095 (M7, E122; the owner's approval 2026-12-03): there byte 63
 *     is the last Hamming word's (TE's format, E119) and a mark is spare byte 0 of page 0 or 1 (Micron's, and how
 *     TE's code retires a block). Only a free block (page 0 erased) or a checkpoint's (sequence 0x21) may be erased;
 *     only an erased page may be programmed, page 0 only in a free block, a later page only in a block whose page 0
 *     has the same sequence number: so nothing holding TE's or the stock's data, nor TE's half-written block, can be
 *     reached, whatever the caller asks. Every page programmed there carries JimOS's mark ("JIM" in spare bytes 1-3,
 *     E124), and a used block may be erased only if every written page in it does: a block JimOS wrote whole.
 * Blocks 0-79 (TE-BOOT, the application) are never reached. Never SET FEATURES, never OTP, never random data input:
 * the commands are reset, read ID, read, status, program (80h/10h) and erase (60h/D0h).
 *
 * Proved in op1emu first (jimos-emu-nandwrite, E113); the first program or erase on a unit waits for the owner.
 * The controller as nand_read.c drives it (HRM rev 1.2 ch. 20): commands, addresses and data through the core's
 * write buffer (NFC_DATA_WR), no DMA, NFC_CTL as TE-BOOT left it.
 */
#include "nand_write.h"

#include "jim/platform/op1_cycles.h"
#include "nand_read.h"

#define MMR16(address) (*(volatile uint16_t *)(address))
#define NFC_STAT 0xFFC03704u
#define NFC_IRQSTAT 0xFFC03708u
#define NFC_ADDR 0xFFC03740u
#define NFC_CMD 0xFFC03744u
#define NFC_DATA_WR 0xFFC03748u

#define WB_FULL (1u << 1)
#define WB_EMPTY (1u << 4)
#define NBUSYIRQ (1u << 0)
#define STATUS_FAIL (1u << 0) /* READ STATUS: the last program or erase failed */

#define PROGRAM_US 2000u /* tPROG: 600 us at most (datasheet, AC characteristics) */
#define ERASE_US 10000u  /* tBERS: 3 ms at most */

static const uint8_t allowed[] = { 0x80, 0x10, 0x60, 0xD0 }; /* program, its confirm, erase, its confirm */

static int in_region(uint32_t block)
{
    return block >= JIM_NAND_REGION_FIRST && block <= JIM_NAND_REGION_LAST;
}

static int in_yaffs(uint32_t block)
{
    return block >= JIM_NAND_YAFFS_FIRST && block <= JIM_NAND_YAFFS_LAST;
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

#define CHECKPOINT_SEQUENCE 0x21u
#if defined(__bfin__)
#define IN_SDRAM __attribute__((section(".sdram"))) /* main loop only; L1 data is full */
#else
#define IN_SDRAM
#endif

static int expired(uint32_t start, uint32_t us)
{
    return jim_op1_cycles() - start > us * (JIM_OP1_CYCLES_PER_MS / 1000u);
}

static int room(void)
{
    const uint32_t start = jim_op1_cycles();
    while (MMR16(NFC_STAT) & WB_FULL) {
        if (expired(start, 2000u)) {
            return -1;
        }
    }
    return 0;
}

static int command(uint8_t c)
{
    unsigned ok = 0;
    for (unsigned i = 0; i < sizeof allowed; i++) {
        ok |= allowed[i] == c;
    }
    if (!ok || room()) {
        return -1;
    }
    MMR16(NFC_CMD) = c;
    return 0;
}

static int address(uint8_t a)
{
    if (room()) {
        return -1;
    }
    MMR16(NFC_ADDR) = a;
    return 0;
}

static int data_out(uint8_t d)
{
    if (room()) {
        return -1;
    }
    MMR16(NFC_DATA_WR) = d;
    return 0;
}

/* The write buffer drained and R/B risen (NBUSYIRQ, cleared before the confirm), then the status: 0 or -1. */
static int finish(uint32_t us)
{
    const uint32_t start = jim_op1_cycles();
    while (!(MMR16(NFC_STAT) & WB_EMPTY) || !(MMR16(NFC_IRQSTAT) & NBUSYIRQ)) {
        if (expired(start, us)) {
            return -1;
        }
    }
    const int status = jim_nand_status();
    return status < 0 || (status & STATUS_FAIL) ? -1 : 0;
}

/* 1 if the block carries a bad-block mark (read before any erase or program). */
static int marked(uint32_t block)
{
    uint8_t s0[64], s1[64];
    if (jim_nand_read(block, 0, JIM_NAND_PAGE, s0, sizeof s0) || jim_nand_read(block, 1, JIM_NAND_PAGE, s1, sizeof s1)) {
        return 1; /* unreadable: treat as marked */
    }
    return s0[0] != 0xFFu || s0[63] != 0xFFu || s1[63] != 0xFFu;
}

/* The YAFFS2 area: 1 if spare byte 0 of page 0 or 1 isn't 0xFF (Micron's mark, TE's retiring), or unreadable. Page
 * 0's spare into `s0`. */
static int yaffs_marked(uint32_t block, uint8_t s0[64])
{
    uint8_t s1[64];
    if (jim_nand_read(block, 0, JIM_NAND_PAGE, s0, 64) || jim_nand_read(block, 1, JIM_NAND_PAGE, s1, sizeof s1)) {
        return 1;
    }
    return s0[0] != 0xFFu || s1[0] != 0xFFu;
}

static int all_ff(const uint8_t *p, uint32_t n)
{
    unsigned v = 0xFFu;
    for (uint32_t i = 0; i < n; i++) {
        v &= p[i];
    }
    return v == 0xFFu;
}

static int jimos_page(const uint8_t *spare)
{
    return spare[1] == 'J' && spare[2] == 'I' && spare[3] == 'M'; /* JimOS's mark (yaffs_write.h, E124) */
}

/* Erasable in the YAFFS2 area: unmarked, and page 0 erased (a free block; its data too), a checkpoint's, or every
 * written page JimOS's (its mark in spare bytes 1-3: a block JimOS wrote whole, E124). */
static int yaffs_erasable(uint32_t block)
{
    static uint8_t page0[JIM_NAND_PAGE] IN_SDRAM;
    uint8_t s0[64];
    if (yaffs_marked(block, s0)) {
        return 0;
    }
    if (le32(s0 + 4) == CHECKPOINT_SEQUENCE) {
        return 1;
    }
    if (all_ff(s0, sizeof s0)) {
        return !jim_nand_read(block, 0, 0, page0, sizeof page0) && all_ff(page0, sizeof page0);
    }
    for (uint32_t p = 0; p < JIM_NAND_PAGES; p++) {
        uint8_t s[64];
        if (jim_nand_read(block, p, JIM_NAND_PAGE, s, sizeof s) || !(jimos_page(s) || all_ff(s, sizeof s))) {
            return 0; /* unreadable, or a page that isn't JimOS's */
        }
    }
    return 1;
}

static unsigned parity8(unsigned v)
{
    v ^= v >> 4;
    v ^= v >> 2;
    v ^= v >> 1;
    return v & 1u;
}

/* The page well-formed in TE's format (E119, E121): spare 20-31 the tags' ECC, spare 32-63 the data's Hamming ECC
 * (HRM 20-10), both recomputed here. E124: TE-BOOT's installer hangs over a page whose tags claim object 0 with a
 * wrong tags ECC and data its ECC doesn't match; nothing JimOS programs can be like that. */
static int well_formed(const uint8_t *data, const uint8_t *spare)
{
    const uint8_t *tags = spare + 4;
    unsigned columns = 0;
    uint32_t line = 0, line_prime = 0;
    for (uint32_t i = 0; i < 16u; i++) {
        columns ^= tags[i];
        if (parity8(tags[i])) {
            line ^= i;
            line_prime ^= ~i;
        }
    }
    static const uint8_t masks[6] = { 0x55, 0xAA, 0x33, 0xCC, 0x0F, 0xF0 };
    unsigned col = 0;
    for (unsigned b = 0; b < 6u; b++) {
        col |= parity8(columns & masks[b]) << b;
    }
    if (spare[20] != col || le32(spare + 24) != line || le32(spare + 28) != line_prime) {
        return 0;
    }
    for (uint32_t k = 0; k < 8u; k++) {
        const uint8_t *d = data + 256u * k;
        unsigned cols = 0, p = 0, q = 0;
        for (unsigned i = 0; i < 256u; i++) {
            cols ^= d[i];
            if (parity8(d[i])) {
                p ^= i << 3;
                q ^= ~i << 3;
            }
        }
        for (unsigned bit = 0; bit < 8u; bit++) {
            if (cols >> bit & 1u) {
                for (unsigned j = 0; j < 3u; j++) {
                    if (bit >> j & 1u) {
                        p ^= 1u << j;
                    } else {
                        q ^= 1u << j;
                    }
                }
            }
        }
        const uint8_t *e = spare + 32u + 4u * k;
        if ((unsigned)(e[0] | e[1] << 8) != (p & 0x7FFu) || (unsigned)(e[2] | e[3] << 8) != (q & 0x7FFu)) {
            return 0;
        }
    }
    return 1;
}

/* Programmable in the YAFFS2 area: see nand_write.h. */
static int yaffs_programmable(uint32_t block, uint32_t page, const uint8_t *data, const uint8_t *spare)
{
    const uint32_t object = le32(spare + 8) & 0x0FFFFFFFu, chunk = le32(spare + 12);
    if (object < 0x10u || chunk == 0 || !well_formed(data, spare)) {
        return 0; /* not a page TE's code is known to take (E124) */
    }
    static uint8_t now[JIM_NAND_PAGE + JIM_NAND_SPARE] IN_SDRAM;
    uint8_t s0[64];
    const uint32_t sequence = le32(spare + 4);
    if (page >= JIM_NAND_PAGES || spare[0] != 0xFFu || !jimos_page(spare) || sequence == 0xFFFFFFFFu ||
        sequence == CHECKPOINT_SEQUENCE ||
        yaffs_marked(block, s0)) {
        return 0;
    }
    if (jim_nand_read(block, page, 0, now, sizeof now) || !all_ff(now, sizeof now)) {
        return 0; /* the page isn't erased */
    }
    return page == 0 || le32(s0 + 4) == sequence; /* page 0 erased (read just now); or the block JimOS started */
}

int jim_nand_erase(uint32_t block)
{
    if (in_yaffs(block) ? !yaffs_erasable(block) : !in_region(block) || marked(block)) {
        return -1; /* outside both, a bad block, or a block holding data: refused before any command */
    }
    const uint32_t row = block * JIM_NAND_PAGES;
    MMR16(NFC_IRQSTAT) = NBUSYIRQ;
    if (command(0x60) || address((uint8_t)row) || address((uint8_t)(row >> 8)) || address((uint8_t)(row >> 16)) ||
        command(0xD0)) {
        return -1;
    }
    return finish(ERASE_US);
}

int jim_nand_program(uint32_t block, uint32_t page, const uint8_t *data, const uint8_t *spare)
{
    if (in_yaffs(block)) {
        if (!yaffs_programmable(block, page, data, spare)) {
            return -1;
        }
    } else if (!in_region(block) || page >= JIM_NAND_PAGES || spare[0] != 0xFFu || spare[63] != 0xFFu ||
               (page < 2u && marked(block))) {
        return -1; /* outside the region, a write into the mark bytes, or a bad block: refused */
    }
    const uint32_t row = block * JIM_NAND_PAGES + page;
    MMR16(NFC_IRQSTAT) = NBUSYIRQ;
    if (command(0x80) || address(0) || address(0) || address((uint8_t)row) || address((uint8_t)(row >> 8)) ||
        address((uint8_t)(row >> 16))) {
        return -1;
    }
    for (uint32_t i = 0; i < JIM_NAND_PAGE; i++) {
        if (data_out(data[i])) {
            return -1;
        }
    }
    for (uint32_t i = 0; i < JIM_NAND_SPARE; i++) {
        if (data_out(spare[i])) {
            return -1;
        }
    }
    if (command(0x10)) {
        return -1;
    }
    return finish(PROGRAM_US);
}
