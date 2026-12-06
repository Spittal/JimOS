/*
 * The guarded I2C driver (SAFETY.md S4; op1_twi.h). The only file that may
 * touch the TWI controller (0xFFC01400-0xFFC014FF). It writes only allowlisted
 * triples (twi_allowlist.def), and reads only the (device, register, bytes)
 * listed in twi_reads.def: the codec's board check (E25) and the expander
 * registers TE-BOOT reads (E3, E33; the owner's approval, 2026-11-30).
 *
 * Each write follows TE-BOOT v2.30's own sequence (op1emu pin trace, M2.1):
 * clear the master and interrupt status, flush the FIFO, address, first byte
 * into the FIFO, start a two-byte master transmit, second byte when the
 * FIFO asks, then wait for completion. Two differences, both conservative:
 * one clock for every device, CLKDIV 0x4243 (about 75 kHz, TE-BOOT's slowest),
 * never the fast mode TE-BOOT uses for some; and every wait has a timeout.
 */
#include "jim/platform/op1_twi.h"

#include "jim/platform/op1_cycles.h"

#define MMR16(address) (*(volatile uint16_t *)(address))

/* TWI controller (ADSP-BF52x hardware reference, TWI chapter). */
#define TWI_CLKDIV MMR16(0xFFC01400u)
#define TWI_CONTROL MMR16(0xFFC01404u)
#define TWI_MASTER_CTL MMR16(0xFFC01414u)
#define TWI_MASTER_STAT MMR16(0xFFC01418u)
#define TWI_MASTER_ADDR MMR16(0xFFC0141Cu)
#define TWI_INT_STAT MMR16(0xFFC01420u)
#define TWI_FIFO_CTL MMR16(0xFFC01428u)
#define TWI_XMT_DATA8 MMR16(0xFFC01480u)
#define TWI_RCV_DATA8 MMR16(0xFFC01488u)

#define TWI_ENA_PRESCALE_8 0x0088u   /* enabled, 10 MHz reference from 80 MHz SCLK: TE-BOOT's value */
#define TWI_CLKDIV_75KHZ 0x4243u      /* TE-BOOT's slowest clock */
#define MASTER_STAT_CLEAR 0x003Eu     /* TE-BOOT's value: every sticky error bit */
#define FIFO_FLUSH 0x0003u
#define MEN 0x0001u
#define DCNT_1 (1u << 6)
#define DCNT_2 (2u << 6)
#define MDIR 0x0004u
#define RSTART 0x0020u /* TWI_MASTER_CTL: a repeated start, not a stop, when the count runs out (E66) */
#define MCOMP 0x0010u
#define MERR 0x0020u
#define XMTSERV 0x0040u

#define PHASE_TIMEOUT (2u * JIM_OP1_CYCLES_PER_MS)
#define TWI_ENA 0x0080u        /* TWI_CONTROL: enabled, prescale 0: TE-BOOT's value for its bus clear (E153) */
#define SCLOVR 0x8000u         /* TWI_MASTER_CTL: SCL driven low (HRM p23-31) */
#define SDAOVR 0x4000u         /* TWI_MASTER_CTL: SDA driven low */
#define CLEAR_PULSES 33u       /* TE-BOOT's count */
#define CLEAR_HALF_US 5u       /* a half period: 100 kHz, standard mode, slower than TE-BOOT's */

static uint16_t failed_stat;
static jim_twi_status failed_status;

typedef struct allowed_write {
    uint8_t device, reg, value;
} allowed_write;

static const allowed_write allowlist[] = {
#define JIM_TWI_ALLOW(device, reg, value, source) { device, reg, value },
#include "twi_allowlist.def"
#undef JIM_TWI_ALLOW
};

typedef struct allowed_read {
    uint8_t device, reg, bytes;
} allowed_read;

static const allowed_read reads[] = {
#define JIM_TWI_READ(device, reg, bytes, source) { device, reg, bytes },
#include "twi_reads.def"
#undef JIM_TWI_READ
};

static uint32_t refused;

static int allowed(uint8_t device, uint8_t reg, uint8_t value)
{
    for (uint32_t i = 0; i < sizeof allowlist / sizeof allowlist[0]; i++) {
        if (allowlist[i].device == device && allowlist[i].reg == reg && allowlist[i].value == value) {
            return 1;
        }
    }
    return 0;
}

/* Waits for any of `bits` in TWI_INT_STAT; returns them, MERR, or 0 on timeout. */
static uint16_t wait_for(uint16_t bits)
{
    const uint32_t start = jim_op1_cycles();
    for (;;) {
        const uint16_t status = TWI_INT_STAT;
        if (status & (bits | MERR)) {
            return status & (bits | MERR);
        }
        if (jim_op1_cycles() - start >= PHASE_TIMEOUT) {
            return 0;
        }
    }
}

static void stop(void)
{
    failed_stat = TWI_MASTER_STAT; /* E153: what the bus looked like, before it is cleared (a read) */
    TWI_MASTER_CTL = 0;
    TWI_FIFO_CTL = FIFO_FLUSH;
    TWI_MASTER_STAT = MASTER_STAT_CLEAR;
    TWI_INT_STAT = 0xFFu;
    TWI_FIFO_CTL = 0;
    __asm__ volatile("SSYNC;");
}

jim_twi_status jim_op1_twi_write(uint8_t device, uint8_t reg, uint8_t value)
{
    if (!allowed(device, reg, value)) {
        refused++;
        return JIM_TWI_REFUSED;
    }
    TWI_CONTROL = TWI_ENA_PRESCALE_8;
    TWI_FIFO_CTL = FIFO_FLUSH;
    TWI_MASTER_STAT = MASTER_STAT_CLEAR;
    TWI_INT_STAT = 0xFFu;
    TWI_FIFO_CTL = 0;
    TWI_MASTER_ADDR = device;
    TWI_XMT_DATA8 = reg;
    TWI_CLKDIV = TWI_CLKDIV_75KHZ;
    __asm__ volatile("SSYNC;");
    TWI_MASTER_CTL = DCNT_2 | MEN;
    __asm__ volatile("SSYNC;");

    uint16_t got = wait_for(XMTSERV);
    if (got & XMTSERV && !(got & MERR)) {
        TWI_XMT_DATA8 = value;
        TWI_INT_STAT = XMTSERV;
        __asm__ volatile("SSYNC;");
        got = wait_for(MCOMP);
    }
    jim_twi_status result = got == 0 ? JIM_TWI_TIMEOUT : got & MERR ? JIM_TWI_NACK : JIM_TWI_OK;
    if (result != JIM_TWI_OK) {
        failed_status = result;
        stop();
    } else {
        TWI_INT_STAT = MCOMP | XMTSERV;
        __asm__ volatile("SSYNC;");
    }
    return result;
}

/* One master transfer of up to two bytes, set up as jim_op1_twi_write's; waits for completion. */
static jim_twi_status transfer(uint8_t device, uint16_t control, int first_byte)
{
    TWI_CONTROL = TWI_ENA_PRESCALE_8;
    TWI_FIFO_CTL = FIFO_FLUSH;
    TWI_MASTER_STAT = MASTER_STAT_CLEAR;
    TWI_INT_STAT = 0xFFu;
    TWI_FIFO_CTL = 0;
    TWI_MASTER_ADDR = device;
    if (first_byte >= 0) {
        TWI_XMT_DATA8 = (uint16_t)first_byte;
    }
    TWI_CLKDIV = TWI_CLKDIV_75KHZ;
    __asm__ volatile("SSYNC;");
    TWI_MASTER_CTL = control;
    __asm__ volatile("SSYNC;");
    const uint16_t got = wait_for(MCOMP);
    return got == 0 ? JIM_TWI_TIMEOUT : got & MERR ? JIM_TWI_NACK : JIM_TWI_OK;
}

jim_twi_status jim_op1_twi_read(uint8_t device, uint8_t reg, uint8_t *out, unsigned bytes)
{
    int listed = 0;
    for (uint32_t i = 0; i < sizeof reads / sizeof reads[0]; i++) {
        listed |= reads[i].device == device && reads[i].reg == reg && reads[i].bytes == bytes;
    }
    if (!listed) {
        refused++;
        return JIM_TWI_REFUSED;
    }
    jim_twi_status result;
    if (device == 0x64u) {
        /* E66: the battery gauge (LTC2941) starts again from register 0 after a stop, so its register address and
         * the read are joined by a repeated start, as SMBus devices expect. Still only a read. */
        result = transfer(device, DCNT_1 | RSTART | MEN, reg);
        if (result == JIM_TWI_OK) {
            TWI_INT_STAT = MCOMP;
            __asm__ volatile("SSYNC;");
            TWI_MASTER_CTL = (uint16_t)((bytes << 6) | MDIR | MEN); /* RSTART clear: a stop after these bytes */
            __asm__ volatile("SSYNC;");
            const uint16_t got = wait_for(MCOMP);
            result = got == 0 ? JIM_TWI_TIMEOUT : got & MERR ? JIM_TWI_NACK : JIM_TWI_OK;
        }
    } else {
        /* As TE-BOOT and INIT (E25): the register address written alone, then the bytes read; changes nothing. */
        result = transfer(device, DCNT_1 | MEN, reg);
        if (result == JIM_TWI_OK) {
            result = transfer(device, (uint16_t)((bytes << 6) | MDIR | MEN), -1);
        }
    }
    if (result != JIM_TWI_OK) {
        failed_status = result;
        stop();
        return result;
    }
    for (unsigned i = 0; i < bytes; i++) {
        out[i] = (uint8_t)(TWI_RCV_DATA8 & 0xFFu);
    }
    TWI_INT_STAT = 0xFFu;
    __asm__ volatile("SSYNC;");
    return JIM_TWI_OK;
}

jim_twi_status jim_op1_twi_read_codec(uint16_t *value)
{
    uint8_t bytes[2];
    const jim_twi_status result = jim_op1_twi_read(0x1Au, 0x00, bytes, 2);
    if (result == JIM_TWI_OK) {
        *value = (uint16_t)(bytes[0] << 8 | bytes[1]);
    }
    return result;
}

uint32_t jim_op1_twi_refused(void)
{
    return refused;
}

uint16_t jim_op1_twi_failed_stat(jim_twi_status *status)
{
    if (status) {
        *status = failed_status;
    }
    return failed_stat;
}

static void half_period(void)
{
    const uint32_t start = jim_op1_cycles();
    while (jim_op1_cycles() - start < CLEAR_HALF_US * JIM_OP1_CYCLES_PER_US) {
    }
}

/* E153: TE-BOOT v2.30's own sequence (op1emu, local/emu-runs/gate-RUN/boot-default/mmr.trace, the writes to
 * 0xFFC01404-0xFFC01428 at the start): CONTROL 0, MASTER_STAT 0x3E, INT_STAT 0xFF, FIFO_CTL 3, CONTROL 0x80; then
 * MASTER_CTL 0x8000 and 0 in turn, 33 times 0x8000; then 0x4000, 0, 0; then its usual set-up (here: each transfer's). */
void jim_op1_twi_bus_clear(void)
{
    TWI_CONTROL = 0;
    TWI_MASTER_STAT = MASTER_STAT_CLEAR;
    TWI_INT_STAT = 0xFFu;
    TWI_FIFO_CTL = FIFO_FLUSH;
    TWI_CONTROL = TWI_ENA;
    __asm__ volatile("SSYNC;");
    for (unsigned i = 0; i < CLEAR_PULSES; i++) {
        if (i) {
            TWI_MASTER_CTL = 0; /* SCL released: high */
            __asm__ volatile("SSYNC;");
            half_period();
        }
        TWI_MASTER_CTL = SCLOVR; /* SCL low */
        __asm__ volatile("SSYNC;");
        half_period();
    }
    TWI_MASTER_CTL = SDAOVR; /* SCL released, SDA held low */
    __asm__ volatile("SSYNC;");
    half_period();
    TWI_MASTER_CTL = 0; /* SDA released with SCL high: a stop */
    __asm__ volatile("SSYNC;");
    half_period();
    TWI_MASTER_CTL = 0;
    TWI_FIFO_CTL = 0;
    TWI_MASTER_STAT = MASTER_STAT_CLEAR;
    TWI_INT_STAT = 0xFFu;
    __asm__ volatile("SSYNC;");
}
