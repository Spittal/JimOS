/*
 * The NAND, written (M6 stage 2, docs/plans/m6-storage.md; SAFETY.md S3). Only inside JimOS's region, blocks 80-131
 * of the application area, which TE-BOOT's own installer erases at every install: every erase and program checks its
 * block against the region before any command reaches the chip, and refuses a block that carries a bad-block mark
 * (Micron's: spare byte 0 of page 0; the boot ROM's: spare byte 63 of pages 0 and 1). JimOS never writes those spare
 * bytes, so a mark there is never its own. Never SET FEATURES, never OTP, never random data input: the commands are
 * reset, read ID, read, status, program (80h/10h) and erase (60h/D0h).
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

int jim_nand_erase(uint32_t block)
{
    if (!in_region(block) || marked(block)) {
        return -1; /* outside JimOS's region, or a bad block: refused before any command */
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
    if (!in_region(block) || page >= JIM_NAND_PAGES || spare[0] != 0xFFu || spare[63] != 0xFFu) {
        return -1; /* outside the region, or a write into the mark bytes: refused */
    }
    if (page < 2u && marked(block)) {
        return -1;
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
