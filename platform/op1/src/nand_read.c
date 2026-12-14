/*
 * The NAND, read only (M6 stage 4, docs/further-reading/plans/m6-storage.md). SAFETY.md S3 lists this file among the read-only NAND
 * files: it may touch the NAND flash controller (NFC) to read, and check_safety.py refuses in it any program, erase,
 * feature or OTP command and the controller's data-write and page-control registers. It also refuses, at run time,
 * any command outside its read list, before anything reaches the chip.
 *
 * The controller (ADSP-BF52x HRM rev 1.2, ch. 20): commands and addresses go through its 4-entry write buffer
 * (p. 20-3); a byte is read by writing NFC_DATA_RD, waiting for RD_RDY in NFC_IRQSTAT, then reading NFC_READ
 * (p. 20-9, "Additional Operations"; NFC_READ is at 0xFFC0372C, which Table 20-5 misprints). No DMA here: the
 * controller's page mode (DMA2, E136) starts with a write to NFC_PGCTL, which this file may not make, so it lives in
 * nand_write.c (jim_nand_read_parts), after this file's jim_nand_read_begin. NFC_CTL is never written here.
 *
 * The chip (Micron MT29F4G08ABBDA): 2048 + 64 bytes a page, 64 pages a block, 4096 blocks; a page read is 00h, two
 * column and three row address cycles, 30h, then the chip is busy (tR) and the bytes come out in order (datasheet,
 * READ PAGE).
 */
#include "nand_read.h"

#include "jim/platform/op1_cycles.h"

#define MMR16(address) (*(volatile uint16_t *)(address))
#define NFC_CTL 0xFFC03700u
#define NFC_STAT 0xFFC03704u
#define NFC_IRQSTAT 0xFFC03708u
#define NFC_READ 0xFFC0372Cu
#define NFC_ADDR 0xFFC03740u
#define NFC_CMD 0xFFC03744u
#define NFC_DATA_RD 0xFFC0374Cu

#define NBUSY (1u << 0)    /* NFC_STAT: the chip's R/B pin, high: ready */
#define WB_FULL (1u << 1)  /* NFC_STAT: the write buffer is full */
#define WB_EMPTY (1u << 4) /* NFC_STAT */
#define NBUSYIRQ (1u << 0) /* NFC_IRQSTAT, write 1 to clear: R/B rose */
#define RD_RDY (1u << 3)   /* NFC_IRQSTAT, write 1 to clear: a byte is in NFC_READ */

#define TIMEOUT_US 2000u /* a page read's tR is 25 us at most; reset's tRST up to 1 ms: generous */

/* The only commands this file sends: RESET, READ ID, READ PAGE (and its confirm), READ STATUS. */
static const uint8_t reads[] = { 0xFF, 0x90, 0x00, 0x30, 0x70 };

static int expired(uint32_t start, uint32_t us)
{
    return jim_op1_cycles() - start > us * (JIM_OP1_CYCLES_PER_MS / 1000u);
}

/* E380: every wait here tests its condition once more when its time is up. The waits run in the main loop and the
 * audio's interrupt preempts them, for longer than TIMEOUT_US with a heavy set (2.1 ms measured): a wait preempted
 * between its test and expired() gave up on a chip that had answered long before, and a byte's wait that gave up left
 * its read request in the write buffer for good (p. 20-3: it stays until NFC_READ is read). */

/* A write-buffer slot free (p. 20-3: software must not overflow it). */
static int room(void)
{
    const uint32_t start = jim_op1_cycles();
    while (MMR16(NFC_STAT) & WB_FULL) {
        if (expired(start, TIMEOUT_US)) {
            return (MMR16(NFC_STAT) & WB_FULL) ? -1 : 0;
        }
    }
    return 0;
}

static int command(uint8_t c)
{
    unsigned ok = 0;
    for (unsigned i = 0; i < sizeof reads; i++) {
        ok |= reads[i] == c;
    }
    if (!ok || room()) {
        return -1; /* not a read: refused before it reaches the chip */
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

/* The buffer empty and the chip ready again after a command that makes it busy (its R/B rose: NBUSYIRQ). */
static int ready(void)
{
    const uint32_t start = jim_op1_cycles();
    while (!(MMR16(NFC_STAT) & WB_EMPTY) || !(MMR16(NFC_IRQSTAT) & NBUSYIRQ)) {
        if (expired(start, TIMEOUT_US)) {
            return (MMR16(NFC_STAT) & WB_EMPTY) && (MMR16(NFC_IRQSTAT) & NBUSYIRQ) ? 0 : -1;
        }
    }
    return 0;
}

static int byte_in(uint8_t *out)
{
    if (room()) {
        return -1;
    }
    MMR16(NFC_DATA_RD) = 0;
    const uint32_t start = jim_op1_cycles();
    while (!(MMR16(NFC_IRQSTAT) & RD_RDY)) {
        if (expired(start, TIMEOUT_US)) {
            if (MMR16(NFC_IRQSTAT) & RD_RDY) {
                break;
            }
            return -1;
        }
    }
    *out = (uint8_t)MMR16(NFC_READ);
    MMR16(NFC_IRQSTAT) = RD_RDY;
    return 0;
}

int jim_nand_reset(void)
{
    MMR16(NFC_IRQSTAT) = NBUSYIRQ | RD_RDY;
    if (command(0xFF)) {
        return -1;
    }
    /* R/B may rise before the controller sees it fall: wait for ready rather than for the edge alone */
    const uint32_t start = jim_op1_cycles();
    while (!(MMR16(NFC_STAT) & WB_EMPTY) || !(MMR16(NFC_STAT) & NBUSY)) {
        if (expired(start, TIMEOUT_US)) {
            return (MMR16(NFC_STAT) & WB_EMPTY) && (MMR16(NFC_STAT) & NBUSY) ? 0 : -1;
        }
    }
    return 0;
}

int jim_nand_read_id(uint8_t id[5])
{
    MMR16(NFC_IRQSTAT) = RD_RDY;
    if (command(0x90) || address(0x00)) {
        return -1;
    }
    for (unsigned i = 0; i < 5u; i++) {
        if (byte_in(&id[i])) {
            return -1;
        }
    }
    return 0;
}

int jim_nand_read_begin(uint32_t block, uint32_t page, uint32_t column)
{
    if (block >= JIM_NAND_BLOCKS || page >= JIM_NAND_PAGES || column >= JIM_NAND_PAGE + JIM_NAND_SPARE) {
        return -1;
    }
    const uint32_t row = block * JIM_NAND_PAGES + page;
    MMR16(NFC_IRQSTAT) = NBUSYIRQ | RD_RDY; /* p. 20-18: NBUSYIRQ cleared before a new access */
    if (command(0x00) || address((uint8_t)column) || address((uint8_t)(column >> 8)) || address((uint8_t)row) ||
        address((uint8_t)(row >> 8)) || address((uint8_t)(row >> 16)) || command(0x30) || ready()) {
        return -1;
    }
    return 0;
}

int jim_nand_read_more(uint8_t *out, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        if (byte_in(&out[i])) {
            return -1;
        }
    }
    return 0;
}

int jim_nand_read(uint32_t block, uint32_t page, uint32_t column, uint8_t *out, uint32_t n)
{
    if (column + n > JIM_NAND_PAGE + JIM_NAND_SPARE) {
        return -1;
    }
    return jim_nand_read_begin(block, page, column) || jim_nand_read_more(out, n) ? -1 : 0;
}

int jim_nand_status(void)
{
    uint8_t s;
    MMR16(NFC_IRQSTAT) = RD_RDY;
    return command(0x70) || byte_in(&s) ? -1 : s;
}

uint16_t jim_nand_ctl(void)
{
    return MMR16(NFC_CTL);
}

uint16_t jim_nand_stat(void)
{
    return MMR16(NFC_STAT);
}

uint16_t jim_nand_irqstat(void)
{
    return MMR16(NFC_IRQSTAT);
}
