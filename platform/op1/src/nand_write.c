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
 * addresses and data through the core's write buffer (NFC_DATA_WR), NFC_CTL's timing as TE-BOOT left it.
 *
 * Also here, because it writes the page-control register nand_read.c may not: page reads by the controller's page
 * mode (E136, jim_nand_read_parts): nand_read.c's read commands, then the data 256 bytes at a time by DMA, each with
 * the Hamming ECC the controller computed as it went. It sends no command itself, and writes only NFC_RST (the ECC
 * reset), NFC_PGCTL's page-read start bit and DMA channel 2.
 */
#include "nand_write.h"

#include "jim/platform/op1_cache.h"
#include "jim/platform/op1_cycles.h"
#include "nand_read.h"

#define MMR16(address) (*(volatile uint16_t *)(address))
#define MMR32(address) (*(volatile uint32_t *)(address))
#define NFC_CTL 0xFFC03700u
#define NFC_STAT 0xFFC03704u
#define NFC_IRQSTAT 0xFFC03708u
#define NFC_ECC0 0xFFC03710u
#define NFC_ECC1 0xFFC03714u
#define NFC_COUNT 0xFFC03720u
#define NFC_RST 0xFFC03724u
#define NFC_PGCTL 0xFFC03728u
#define NFC_ADDR 0xFFC03740u
#define NFC_CMD 0xFFC03744u
#define NFC_DATA_WR 0xFFC03748u

#define WB_FULL (1u << 1)
#define PG_RD_STAT (1u << 3) /* NFC_STAT: a page read started and not done (p. 20-17) */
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

#define PG_SIZE (1u << 9)     /* NFC_CTL: 0 256-byte pages, 1 512 (p. 20-17); the ECC is per 256 bytes either way */
#define ECC_RST (1u << 0)     /* NFC_RST: the ECC registers and the count reset; cleared by the NFC when done */
#define PG_RD_START (1u << 0) /* NFC_PGCTL (write only) */

/* DMA channel 2 (HRM rev 1.2 Table A-14: 0xFFC00C80; its registers Table A-15, ch. 6). */
#define DMA2(reg) (0xFFC00C80u + (reg))
#define DMA_START_ADDR 0x04u
#define DMA_CONFIG 0x08u
#define DMA_X_COUNT 0x10u
#define DMA_X_MODIFY 0x14u
#define DMA_IRQ_STATUS 0x28u
#define DMA_PERIPHERAL_MAP 0x2Cu
#define DMAEN 0x0001u
#define DMA_WNR 0x0002u       /* the channel writes memory */
#define DMA_WDSIZE_16 0x0004u /* the NFC's DAB FIFO is 16 bits wide (p. 20-3) */
#define DMA_DI_EN 0x0080u     /* DMA_DONE set at the end (Figure 6-7); polled, as bulk.c does */
#define SIC_IMASK0 0xFFC0010Cu
#define SIC_DMA2 (1u << 30)   /* DMA2's interrupt, IVG11 by default (Table 5-3): must stay masked */
#define DMA_DONE 0x0001u
#define DMA_ERR 0x0002u
#define PMAP_NFC 0x2u /* DMAx_PERIPHERAL_MAP's PMAP (bits 15-12): 2, the MAC's transmit or the NFC (Table 6-7) */
#define CTYPE 0x0040u /* 1: a memory DMA channel (Figure 6-5) */
#define PART 256u
#define PART_US 2000u /* 256 bytes take some 10-40 us; generous */
#define PENDING_US 2u /* PG_RD_STAT given 160 SCLKs (80 MHz, clocks.c) to clear after the DMA is done (op1emu never clears it) */

static const uint8_t allowed[] = { 0x80, 0x10, 0x60, 0xD0 }; /* program, its confirm, erase, its confirm */

/* E378 (the owner's approval, 2026-12-11): the blocks this driver erased since it started, and in each the next page
 * it has not programmed. A page is known erased without reading it back only when its block is here and it is that
 * next page: erased by this driver, every page before it programmed by this driver in order, nothing else writes the
 * NAND while this image runs, and the table starts empty at every start. It was one block: any other erase (the
 * collector's, a checkpoint's) dropped it, and every program after that read its 2,112 bytes back through the core
 * first (3 to 4 ms). An entry goes when its block is erased again, fails a program, takes a page out of order, is
 * marked bad, or is the oldest when another is added: all that costs is the read. Block 0 is never in the area: an
 * empty place. */
#define KEPT 16u
static struct {
    uint16_t block;
    uint8_t next;
} kept[KEPT];
static uint32_t kept_put;

static int kept_at(uint32_t block)
{
    for (unsigned i = 0; i < KEPT; i++) {
        if (kept[i].block == block && block) {
            return (int)i;
        }
    }
    return -1;
}

static void kept_drop(uint32_t block)
{
    const int i = kept_at(block);
    if (i >= 0) {
        kept[i].block = 0;
    }
}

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

/* E380: every wait here tests its condition once more when its time is up: the audio's interrupt preempts these
 * waits for longer than they allow (2.1 ms measured with a heavy set), and a wait preempted between its test and
 * expired() gave up on a chip that had answered: a program that had succeeded was reported failed, and the filesystem
 * retired and marked a good block. */
static int room(void)
{
    const uint32_t start = jim_op1_cycles();
    while (MMR16(NFC_STAT) & WB_FULL) {
        if (expired(start, 2000u)) {
            return (MMR16(NFC_STAT) & WB_FULL) ? -1 : 0;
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
            if ((MMR16(NFC_STAT) & WB_EMPTY) && (MMR16(NFC_IRQSTAT) & NBUSYIRQ)) {
                break;
            }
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
    const int k = kept_at(block);
    if (k >= 0 && kept[k].next == page) {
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
    kept_drop(block);
    const uint32_t row = block * JIM_NAND_PAGES;
    MMR16(NFC_IRQSTAT) = NBUSYIRQ;
    if (command(0x60) || address((uint8_t)row) || address((uint8_t)(row >> 8)) || address((uint8_t)(row >> 16)) ||
        command(0xD0) || finish(ERASE_US)) {
        return -1;
    }
    kept[kept_put].block = (uint16_t)block; /* in the oldest's place */
    kept[kept_put].next = 0;
    kept_put = (kept_put + 1u) % KEPT;
    return 0;
}

int jim_nand_program(uint32_t block, uint32_t page, const uint8_t *data, const uint8_t *spare)
{
    if (!in_area(block) || page >= JIM_NAND_PAGES || !well_formed(data, spare) || !erased(block, page)) {
        return -1;
    }
    const int r = send_page(block, page, data, spare);
    const int k = kept_at(block);
    if (k >= 0) {
        if (r == 0 && page == kept[k].next) {
            kept[k].next = (uint8_t)(page + 1u); /* 64 after the last page: no page is that */
        } else {
            kept[k].block = 0; /* a failed program (what it left is unknown), or a page out of order: read from now on */
        }
    }
    return r;
}

int jim_nand_mark_bad(uint32_t block)
{
    if (!in_area(block)) {
        return -1;
    }
    kept_drop(block);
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

#ifdef JIM_NAND_UNMARK_SET
/* ---- E383: the marks JimOS put on good blocks taken off (SAFETY.md S3's one exception; the owner, 2026-12-11) ----
 *
 * E380: this driver's waits gave up when the audio preempted them, and the filesystem retired 41 blocks the chip had
 * not failed (E382's survey: each filled in order by JimOS, the next page blank, the mark on pages 0 and 1 as
 * jim_nand_mark_bad writes it; the 268 marks from before JimOS are on page 0 alone). Only a test image defines
 * JIM_NAND_UNMARK_SET: 1, the unit's 41 blocks (jimos-os-unmark, run from RAM once); 2, the emulator suite's. No block
 * number comes from outside this list. */
static const uint16_t unmark_blocks[] = {
#if JIM_NAND_UNMARK_SET == 1
    148, 149, 150, 151, 152, 153, 154, 156, 158, 160, 161, 164, 169, 193, 194, 196, 197, 199, 204, 208,
    214, 215, 216, 220, 221, 225, 226, 231, 234, 238, 239, 240, 257, 267, 268, 272, 276, 278, 280, 304,
    307,
#else
    4000, 4007, 4008, /* jimos-emu-nandwrite: 4000 marked on page 0 alone by the script, 4007 by this driver, 4008 not */
#endif
};

int jim_nand_unmark(uint32_t block)
{
    int listed = 0;
    for (unsigned i = 0; i < sizeof unmark_blocks / sizeof unmark_blocks[0]; i++) {
        listed |= unmark_blocks[i] == block;
    }
    if (!listed || !in_area(block)) {
        return -2; /* before any command */
    }
    uint8_t s0 = 0xFFu, s1 = 0xFFu;
    if (jim_nand_read(block, 0, JIM_NAND_PAGE, &s0, 1) || jim_nand_read(block, 1, JIM_NAND_PAGE, &s1, 1) || s0 != 0x00u ||
        s1 != 0x00u) {
        return 1; /* not as the survey found it (unreadable, unmarked, or another's mark): left */
    }
    kept_drop(block);
    const uint32_t row = block * JIM_NAND_PAGES;
    MMR16(NFC_IRQSTAT) = NBUSYIRQ;
    int failed = command(0x60) || address((uint8_t)row) || address((uint8_t)(row >> 8)) ||
                 address((uint8_t)(row >> 16)) || command(0xD0) || finish(ERASE_US);
    static uint8_t now[JIM_NAND_PAGE + JIM_NAND_SPARE] IN_SDRAM;
    for (uint32_t p = 0; p < JIM_NAND_PAGES && !failed; p++) { /* blank, every byte of it */
        failed = jim_nand_read(block, p, 0, now, sizeof now) || !all_ff(now, sizeof now);
    }
    if (failed) {
        (void)jim_nand_mark_bad(block); /* the chip's word this time: marked as any failed erase is */
        return -1;
    }
    return 0;
}
#endif

/* ---- page reads by the controller's page mode (E136) ----
 *
 * HRM rev 1.2 ch. 20, "Page Read" (p. 20-8) and its procedure (p. 20-14): the read command and address and R/B's
 * rising edge (nand_read.c's jim_nand_read_begin), then per 256 bytes (NFC_CTL's page size as TE-BOOT leaves it,
 * 0x0021 on the unit, E112: 256): the ECC registers reset (NFC_RST), the DMA channel set up to receive 256 bytes, the
 * page read started (NFC_PGCTL), the DMA done, the ECC read (NFC_ECC0/1: P1..P1024 and P1'..P1024', Figure 20-7: the
 * words TE's code stores in the spare, E119). The chip's column moves on with each byte, so the next 256 follow, then
 * the spare by the core (p. 20-14 step 7).
 *
 * The channel: DMA2. The NFC shares a DMA channel with the peripheral on its pins (ch. 6 p. 6-111: "whichever
 * peripheral is configured in PORTx_MUX to utilize the shared pins ... will get the shared DMA channel"): DMA0's PPI
 * or NFC (port F) or DMA2's Ethernet MAC transmit or NFC (port H; Table 6-7). On the OP-1 port F is the panel's PPI
 * (E23) and the NAND is on port H (PORTH_MUX bits 1-0 00: NFC D0-7, Table 9-4; E28), so the NFC is peripheral 2, on
 * DMA2 by default. Checked before the first use: DMA2's PERIPHERAL_MAP reads PMAP 2 and a peripheral channel, it is
 * not enabled, and no other channel (1, 3-11) maps peripheral 2. DMA0 (the panel's video), DMA3 and DMA4 (the audio)
 * are never written. (The stock application reads its NAND by DMA too, 512 bytes at a time, with its own channel
 * map: its code writes DMA3's PERIPHERAL_MAP 0x2000, the audio on 1 and 2.)
 *
 * The data cache is off (DMEM_CONTROL 0x00001001, op1.ld), so memory holds what the DMA wrote. The scratchpad
 * (0xFFB00000, the stack) is out of the DMA's reach (ch. 6), so a buffer must be in SDRAM or L1 data banks A or B.
 */

static int dma_state; /* 0 not yet checked, 1 usable, < 0 off (jim_nand_dma_state) */
static uint16_t dma_pmap;

static int dma_reachable(const uint8_t *p, uint32_t n)
{
    const uint32_t a = (uint32_t)(uintptr_t)p, end = a + n;
    if ((a & 1u) || end < a) {
        return 0;
    }
    return end <= 0x04000000u ||                       /* SDRAM, 64 MB */
           (a >= 0xFF800000u && end <= 0xFF808000u) || /* L1 data bank A */
           (a >= 0xFF900000u && end <= 0xFF908000u);   /* L1 data bank B */
}

static int dma_check(void)
{
    if (dma_state) {
        return dma_state;
    }
    dma_pmap = MMR16(DMA2(DMA_PERIPHERAL_MAP));
    if ((dma_pmap >> 12) != PMAP_NFC || (dma_pmap & CTYPE) || (MMR16(DMA2(DMA_CONFIG)) & DMAEN)) {
        return dma_state = -1;
    }
    for (uint32_t ch = 1; ch < 12u; ch++) { /* reads only; DMA0 not even read */
        if (ch != 2u && (MMR16(0xFFC00C00u + 0x40u * ch + DMA_PERIPHERAL_MAP) >> 12) == PMAP_NFC) {
            return dma_state = -1;
        }
    }
    if (MMR32(SIC_IMASK0) & SIC_DMA2) {
        return dma_state = -1; /* its DMA_DONE would interrupt (IVG11 by default: the audio's level) */
    }
    const uint16_t ctl = MMR16(NFC_CTL);
    if (ctl & PG_SIZE) {
        MMR16(NFC_CTL) = (uint16_t)(ctl & ~PG_SIZE); /* 256-byte pages; the timing fields as found */
    }
    return dma_state = 1;
}

int jim_nand_dma_state(uint16_t *pmap)
{
    const int s = dma_check();
    if (pmap) {
        *pmap = dma_pmap;
    }
    return s;
}

static void dma_stop(void)
{
    MMR16(DMA2(DMA_CONFIG)) = 0;
    MMR16(DMA2(DMA_IRQ_STATUS)) = DMA_DONE | DMA_ERR;
}

/* One 256-byte page read by DMA into `out`, its ECC into ecc[0..1]: 0, or -1. */
static int dma_part(uint8_t *out, uint16_t *ecc)
{
    jim_op1_dcache_before_dma(out, PART); /* E171: no write-back line lands over the page read */
    dma_stop();
    MMR16(NFC_RST) = ECC_RST; /* p. 20-22: before each page, or the ECC is wrong */
    uint32_t start = jim_op1_cycles();
    while (MMR16(NFC_RST) & ECC_RST) {
        if (expired(start, PART_US)) {
            if (!(MMR16(NFC_RST) & ECC_RST)) {
                break;
            }
            return -1;
        }
    }
    MMR32(DMA2(DMA_START_ADDR)) = (uint32_t)(uintptr_t)out;
    MMR16(DMA2(DMA_X_COUNT)) = (uint16_t)(PART / 2u);
    MMR16(DMA2(DMA_X_MODIFY)) = 2;
    MMR16(DMA2(DMA_CONFIG)) = DMA_WNR | DMA_WDSIZE_16 | DMA_DI_EN | DMAEN; /* p. 20-14 step 1 */
    MMR16(NFC_PGCTL) = PG_RD_START;                                       /* step 6 */
    start = jim_op1_cycles();
    for (;;) {
        const uint16_t s = MMR16(DMA2(DMA_IRQ_STATUS));
        if (s & DMA_ERR) {
            return -1;
        }
        if (s & DMA_DONE) { /* the last word in memory (ch. 6, DMAx_IRQ_STATUS) */
            break;
        }
        if (expired(start, PART_US)) {
            const uint16_t last = MMR16(DMA2(DMA_IRQ_STATUS)); /* E380: once more */
            if ((last & DMA_DONE) && !(last & DMA_ERR)) {
                break;
            }
            return -1;
        }
    }
    /* The page read over before the next starts (p. 20-3: a start while one is pending is ignored, p. 20-23) and the
     * ECC registers read (p. 20-16). op1emu moves the data as the channel is enabled, before the start bit, and then
     * leaves PG_RD_STAT set: after a while its count, which shows the 256 bytes went, will do. */
    const uint32_t done = jim_op1_cycles();
    while (MMR16(NFC_STAT) & PG_RD_STAT) {
        if (expired(done, PENDING_US) && (MMR16(NFC_COUNT) & 0x3FFu) >= PART) {
            break;
        }
        if (expired(done, PART_US)) {
            if (!(MMR16(NFC_STAT) & PG_RD_STAT)) {
                break;
            }
            return -1;
        }
    }
    ecc[0] = MMR16(NFC_ECC0);
    ecc[1] = MMR16(NFC_ECC1);
    dma_stop();
    return 0;
}

/* After a failure: a page read the controller still holds would block the core's path (p. 20-4: the write buffer
 * waits for the page access), so it is drained into a scratch buffer, once. The page mode then stays off. */
static void dma_fail(void)
{
    static uint8_t drain[PART] IN_SDRAM;
    uint16_t ecc[2];
    if (MMR16(NFC_STAT) & PG_RD_STAT) {
        (void)dma_part(drain, ecc);
    }
    dma_stop();
    dma_state = (MMR16(NFC_STAT) & PG_RD_STAT) ? -3 : -2;
}

int jim_nand_read_parts(uint32_t block, uint32_t page, uint32_t first, uint32_t count, uint8_t *out, uint16_t *ecc,
                        uint8_t *spare, uint32_t spare_n)
{
    if (!count || first + count > JIM_NAND_PAGE / PART || (spare_n && first + count != JIM_NAND_PAGE / PART) ||
        spare_n > JIM_NAND_SPARE || !dma_reachable(out, PART * count) || dma_check() != 1) {
        return -1; /* the core's path instead */
    }
    if (jim_nand_read_begin(block, page, PART * first)) {
        return -1;
    }
    for (uint32_t k = 0; k < count; k++) {
        if (dma_part(out + PART * k, ecc + 2u * k)) {
            jim_op1_dcache_invalidate(out, PART * count); /* E156: whatever the DMA wrote, not the cache's copies */
            dma_fail();
            return -1;
        }
    }
    jim_op1_dcache_invalidate(out, PART * count); /* E156: the core reads what the DMA wrote (E171: flushed before) */
    return spare_n ? jim_nand_read_more(spare, spare_n) : 0;
}
