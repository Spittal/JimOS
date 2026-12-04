/*
 * The NAND, written (SAFETY.md S3, ADR 0011): the storage area only, blocks 132-4095, every erase and program checked
 * before any command reaches the chip:
 *   - the block is in the storage area and not marked bad (Micron's mark: spare byte 0 of page 0 or 1 not 0xFF; the
 *     way TE's code retires a block, E119); blocks 0-131 (TE-BOOT, and the application area its installer manages) are
 *     never reached;
 *   - a page is programmed only well-formed (E124: TE-BOOT's installer hangs over a malformed page): spare bytes 0-3
 *     0xFF, an object id from 0x10, a chunk id other than 0, a sequence neither erased nor a checkpoint's, and the
 *     tags' ECC and the data's Hamming ECC as this file computes them itself (a second implementation of
 *     yaffs_format.c's, on purpose);
 *   - a page is programmed only if erased: this driver remembers the block it last erased and the pages it has
 *     programmed there since, in order; any other page is read from the chip first (data and spare all 0xFF).
 * That a block holds nothing live before its erase is the filesystem's rule (yaffs_fs.c checks every page's tags
 * against its index first). A failed program or erase is left to the filesystem, which marks the block bad
 * (jim_nand_mark_bad) once its live pages are elsewhere.
 * The commands: program (80h/10h) and erase (60h/D0h), with nand_read.c's reset, read, status. Never SET FEATURES,
 * never OTP, never random data input. The controller as nand_read.c drives it (HRM rev 1.2 ch. 20): commands,
 * addresses and data through the core's write buffer (NFC_DATA_WR), no DMA, NFC_CTL as TE-BOOT left it.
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
#define CHECKPOINT_SEQUENCE 0x21u

#if defined(__bfin__)
#define IN_SDRAM __attribute__((section(".sdram"))) /* main loop only; L1 data is full */
#else
#define IN_SDRAM
#endif

static const uint8_t allowed[] = { 0x80, 0x10, 0x60, 0xD0 }; /* program, its confirm, erase, its confirm */

/* The block this driver erased last, and its next page: every page from there on is erased, as the erase left it. */
static uint32_t erased_block, erased_next;

static int in_area(uint32_t block)
{
    return block >= JIM_NAND_STORAGE_FIRST && block <= JIM_NAND_STORAGE_LAST;
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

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

/* 1 if the block carries a bad-block mark (spare byte 0 of page 0 or 1), or can't be read. */
static int marked(uint32_t block)
{
    uint8_t s0, s1;
    if (jim_nand_read(block, 0, JIM_NAND_PAGE, &s0, 1) || jim_nand_read(block, 1, JIM_NAND_PAGE, &s1, 1)) {
        return 1;
    }
    return s0 != 0xFFu || s1 != 0xFFu;
}

static int all_ff(const uint8_t *p, uint32_t n)
{
    unsigned v = 0xFFu;
    for (uint32_t i = 0; i < n; i++) {
        v &= p[i];
    }
    return v == 0xFFu;
}

static unsigned parity8(unsigned v)
{
    v ^= v >> 4;
    v ^= v >> 2;
    v ^= v >> 1;
    return v & 1u;
}

/* The page well-formed in the format TE-BOOT reads (E119, E121, E124): see the top of this file. */
static int well_formed(const uint8_t *data, const uint8_t *spare)
{
    const uint32_t sequence = le32(spare + 4), object = le32(spare + 8) & 0x0FFFFFFFu, chunk = le32(spare + 12);
    if (spare[0] != 0xFFu || spare[1] != 0xFFu || spare[2] != 0xFFu || spare[3] != 0xFFu || object < 0x10u ||
        chunk == 0 || sequence == 0xFFFFFFFFu || sequence == CHECKPOINT_SEQUENCE) {
        return 0;
    }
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
    if (spare[20] != col || spare[21] != 0xFFu || spare[22] != 0xFFu || spare[23] != 0xFFu ||
        le32(spare + 24) != line || le32(spare + 28) != line_prime) {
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

/* The page erased, in a block not marked bad. */
static int erased(uint32_t block, uint32_t page)
{
    if (block == erased_block && page == erased_next) {
        return 1; /* this driver erased the block, and has programmed its pages in order since */
    }
    static uint8_t now[JIM_NAND_PAGE + JIM_NAND_SPARE] IN_SDRAM;
    return !marked(block) && !jim_nand_read(block, page, 0, now, sizeof now) && all_ff(now, sizeof now);
}

/* Sends a page: 0, or -1. */
static int send_page(uint32_t block, uint32_t page, const uint8_t *data, const uint8_t *spare)
{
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

int jim_nand_erase(uint32_t block)
{
    if (!in_area(block) || marked(block)) {
        return -1; /* outside the storage area, or a bad block: refused before any command */
    }
    erased_block = 0;
    const uint32_t row = block * JIM_NAND_PAGES;
    MMR16(NFC_IRQSTAT) = NBUSYIRQ;
    if (command(0x60) || address((uint8_t)row) || address((uint8_t)(row >> 8)) || address((uint8_t)(row >> 16)) ||
        command(0xD0) || finish(ERASE_US)) {
        return -1;
    }
    erased_block = block;
    erased_next = 0;
    return 0;
}

int jim_nand_program(uint32_t block, uint32_t page, const uint8_t *data, const uint8_t *spare)
{
    if (!in_area(block) || page >= JIM_NAND_PAGES || !well_formed(data, spare) || !erased(block, page)) {
        return -1;
    }
    const int r = send_page(block, page, data, spare);
    if (block == erased_block) {
        if (r == 0 && page >= erased_next) {
            erased_next = page + 1u;
        } else if (r) {
            erased_block = 0; /* a failed program: what it left is unknown */
        }
    }
    return r;
}

int jim_nand_mark_bad(uint32_t block)
{
    if (!in_area(block)) {
        return -1;
    }
    if (block == erased_block) {
        erased_block = 0;
    }
    static uint8_t ff[JIM_NAND_PAGE] IN_SDRAM;
    uint8_t spare[JIM_NAND_SPARE];
    for (uint32_t i = 0; i < JIM_NAND_PAGE; i++) {
        ff[i] = 0xFFu; /* programming 1s changes nothing: only the mark goes in */
    }
    for (uint32_t i = 0; i < JIM_NAND_SPARE; i++) {
        spare[i] = 0xFFu;
    }
    spare[0] = 0x00; /* the bad-block mark, at the first spare byte */
    const int r0 = send_page(block, 0, ff, spare), r1 = send_page(block, 1, ff, spare);
    return r0 && r1 ? -1 : 0;
}
