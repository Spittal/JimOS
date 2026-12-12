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
 *
 * M3.7 (E181): a read may also run split-phase (jim_op1_twi_read_start): the same register sequence, but its second
 * transfer is started, and its bytes taken, by the TWI's interrupt (HRM 23-13 to 23-15, 23-24 Figure 23-13: MCOMP
 * and MERR unmasked in TWI_INT_MASK, p23-42), so the main loop does not wait out the bus.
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
#define TWI_INT_MASK MMR16(0xFFC01424u) /* HRM p23-42, address p A-19 */
#define TWI_FIFO_CTL MMR16(0xFFC01428u)
#define TWI_FIFO_STAT MMR16(0xFFC0142Cu) /* read-only (HRM rev 1.2 p23-40): RCVSTAT [3:2], bytes received */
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

/* M3.7 (E181): the TWI is peripheral interrupt 20 (HRM Table 5-3, p5-19: SIC_IMASK0 bit 20, SIC_IAR2 bits 19-16),
 * IVG10 by default: above the audio (IVG11, audio_op1.c). Routed to IVG13, below it: audio is never late for a key. */
#define MMR32(address) (*(volatile uint32_t *)(address))
#define SIC_IMASK0 MMR32(0xFFC0010Cu)
#define SIC_IAR2 MMR32(0xFFC00118u)
#define EVT13 MMR32(0xFFE02034u)
#define TWI_IRQ 20u
#define TWI_IVG 13u

static uint16_t failed_stat;
static jim_twi_status failed_status;

typedef struct allowed_write {
    uint8_t device, reg, value;
} allowed_write;

static const allowed_write allowlist[] = {
#define JIM_TWI_ALLOW(device, reg, value, source) { device, reg, value },
#define JIM_TWI_COMMAND(device, length, source, ...)
#define JIM_TWI_COMMAND_RANGE(device, length, source, at, low, high, ...)
#include "twi_allowlist.def"
#undef JIM_TWI_COMMAND_RANGE
#undef JIM_TWI_COMMAND
#undef JIM_TWI_ALLOW
};

typedef struct allowed_read {
    uint8_t device, reg, bytes;
} allowed_read;

static const allowed_read reads[] = {
#define JIM_TWI_READ(device, reg, bytes, source) { device, reg, bytes },
#define JIM_TWI_STATUS_READ(device, bytes, source)
#include "twi_reads.def"
#undef JIM_TWI_STATUS_READ
#undef JIM_TWI_READ
};

/* SAFETY.md S4's status reads: the address and the bytes, no register byte (reg unused). */
static const allowed_read status_reads[] = {
#define JIM_TWI_READ(device, reg, bytes, source)
#define JIM_TWI_STATUS_READ(device, bytes, source) { device, 0, bytes },
#include "twi_reads.def"
#undef JIM_TWI_STATUS_READ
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

/* Waits for any of `bits` in TWI_INT_STAT; returns them, MERR, or 0 on timeout. E190: the status looked at once more
 * when the time is up: interrupts (the audio's render, USB's start of frame) can take this loop away for longer than
 * the limit between its two reads, the transfer finishing meanwhile; that was reported as a timeout, a key read lost
 * (5 to 10 in 10 s while the screen streamed, its DMA slowing the interrupts down). */
static uint16_t wait_for(uint16_t bits)
{
    const uint32_t start = jim_op1_cycles();
    for (;;) {
        const uint16_t status = TWI_INT_STAT;
        if (status & (bits | MERR)) {
            return status & (bits | MERR);
        }
        if (jim_op1_cycles() - start >= PHASE_TIMEOUT) {
            return TWI_INT_STAT & (bits | MERR);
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

static void settle(void);

jim_twi_status jim_op1_twi_write(uint8_t device, uint8_t reg, uint8_t value)
{
    if (!allowed(device, reg, value)) {
        refused++;
        return JIM_TWI_REFUSED;
    }
    settle();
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

/* A master transfer of up to two bytes set up as jim_op1_twi_write's, started; `interrupts` unmasks MCOMP and MERR
 * (a split-phase read's, HRM p23-14 step 3), else none. */
static void begin(uint8_t device, uint16_t control, int first_byte, uint16_t interrupts)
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
    TWI_INT_MASK = interrupts;
    __asm__ volatile("SSYNC;");
    TWI_MASTER_CTL = control;
    __asm__ volatile("SSYNC;");
}

/* One master transfer of up to two bytes; waits for completion. */
static jim_twi_status transfer(uint8_t device, uint16_t control, int first_byte)
{
    begin(device, control, first_byte, 0);
    const uint16_t got = wait_for(MCOMP);
    return got == 0 ? JIM_TWI_TIMEOUT : got & MERR ? JIM_TWI_NACK : JIM_TWI_OK;
}

static int listed_read(uint8_t device, uint8_t reg, unsigned bytes)
{
    int listed = 0;
    for (uint32_t i = 0; i < sizeof reads / sizeof reads[0]; i++) {
        listed |= reads[i].device == device && reads[i].reg == reg && reads[i].bytes == bytes;
    }
    return listed;
}

/* M3.7 (E181): the split-phase read. RUNNING_* while the bus is in use; DONE until the result is taken. Changed by
 * the interrupt while running, by the main loop otherwise (and, interrupts off, when it gives up on one). */
enum { SPLIT_IDLE, SPLIT_ADDRESS, SPLIT_DATA, SPLIT_DONE };
static volatile uint8_t split_phase;
static volatile jim_twi_status split_status;
static volatile uint8_t split_data[2];
static uint8_t split_device, split_bytes, split_ready;
static uint32_t split_started; /* cycles */
#define SPLIT_TIMEOUT (2u * PHASE_TIMEOUT) /* the blocking read's two phases' */

static void split_end(jim_twi_status status)
{
    TWI_INT_MASK = 0;
    if (status != JIM_TWI_OK) {
        failed_status = status;
        stop();
    } else {
        TWI_INT_STAT = 0xFFu;
    }
    split_status = status;
    split_phase = SPLIT_DONE;
    __asm__ volatile("SSYNC;"); /* the source cleared before the return from the interrupt (HRM p23-24) */
}

/* IVG13: the address phase done, the receive is started as jim_op1_twi_read starts its second transfer; the
 * receive done, its bytes are kept. MERR ends either (Figure 23-13). */
static void __attribute__((interrupt_handler)) twi_interrupt(void)
{
    const uint16_t got = TWI_INT_STAT;
    const uint8_t phase = split_phase;
    if (phase != SPLIT_ADDRESS && phase != SPLIT_DATA) {
        TWI_INT_MASK = 0; /* nothing of ours running: not again */
        __asm__ volatile("SSYNC;");
        return;
    }
    if (got & MERR) {
        split_end(JIM_TWI_NACK);
    } else if (got & MCOMP) {
        if (phase == SPLIT_ADDRESS) {
            split_phase = SPLIT_DATA;
            begin(split_device, (uint16_t)((split_bytes << 6) | MDIR | MEN), -1, MCOMP | MERR);
        } else {
            for (unsigned i = 0; i < split_bytes; i++) {
                split_data[i] = (uint8_t)(TWI_RCV_DATA8 & 0xFFu);
            }
            split_end(JIM_TWI_OK);
        }
    } else {
        TWI_INT_STAT = got; /* a FIFO service bit: not unmasked, but cleared all the same */
        __asm__ volatile("SSYNC;");
    }
}

static void split_interrupt_start(void)
{
    if (split_ready) {
        return;
    }
    split_ready = 1;
    TWI_INT_MASK = 0;
    EVT13 = (uint32_t)twi_interrupt;
    SIC_IAR2 = (SIC_IAR2 & ~(0xFu << ((TWI_IRQ - 16u) * 4u))) | (TWI_IVG - 7u) << ((TWI_IRQ - 16u) * 4u);
    SIC_IMASK0 = SIC_IMASK0 | 1u << TWI_IRQ;
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    mask |= 1u << TWI_IVG;
    __asm__ volatile("SSYNC; STI %0;" : : "d"(mask));
}

static int split_running(void)
{
    const uint8_t phase = split_phase;
    return phase == SPLIT_ADDRESS || phase == SPLIT_DATA;
}

/* A read running too long (a device holding the clock): ended as the blocking driver ends one, interrupts off so
 * the interrupt can't end it at the same time. */
static void split_give_up(void)
{
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    if (split_running()) {
        split_end(JIM_TWI_TIMEOUT);
    }
    __asm__ volatile("STI %0;" : : "d"(mask));
}

/* Before any blocking transfer: a split-phase read running is let finish (or given up on): one transfer at a time. */
static void settle(void)
{
    while (split_running()) {
        if (jim_op1_cycles() - split_started >= SPLIT_TIMEOUT) {
            split_give_up();
        }
    }
}

jim_twi_status jim_op1_twi_read_start(uint8_t device, uint8_t reg, unsigned bytes)
{
    if (!listed_read(device, reg, bytes) || device == 0x64u) { /* the gauge's repeated start: blocking only */
        refused++;
        return JIM_TWI_REFUSED;
    }
    if (split_phase != SPLIT_IDLE) {
        return JIM_TWI_BUSY;
    }
    split_interrupt_start();
    split_device = device;
    split_bytes = (uint8_t)bytes;
    split_started = jim_op1_cycles();
    split_phase = SPLIT_ADDRESS;
    begin(device, DCNT_1 | MEN, reg, MCOMP | MERR);
    return JIM_TWI_OK;
}

jim_twi_status jim_op1_twi_read_result(uint8_t *out)
{
    if (split_running()) {
        if (jim_op1_cycles() - split_started < SPLIT_TIMEOUT) {
            return JIM_TWI_BUSY;
        }
        split_give_up();
    }
    if (split_phase != SPLIT_DONE) {
        return JIM_TWI_IDLE;
    }
    const jim_twi_status status = split_status;
    if (status == JIM_TWI_OK) {
        for (unsigned i = 0; i < split_bytes; i++) {
            out[i] = split_data[i];
        }
    }
    split_phase = SPLIT_IDLE;
    return status;
}

/* SAFETY.md S4's status read (E208, E210): the device's address with the read bit, then `bytes` (1 to 16) read; no
 * register byte is sent, so nothing is written to the device. Only devices listed with JIM_TWI_STATUS_READ. The FIFO
 * holds two bytes (HRM rev 1.2 p23-40): each is taken as it arrives (RCVSTAT), then the transfer's end awaited. */
jim_twi_status jim_op1_twi_status_read(uint8_t device, uint8_t *out, unsigned bytes)
{
    int listed = 0;
    for (uint32_t i = 0; i < sizeof status_reads / sizeof status_reads[0]; i++) {
        listed |= status_reads[i].device == device && status_reads[i].bytes == bytes;
    }
    if (!listed || bytes < 1u || bytes > 16u) {
        refused++;
        return JIM_TWI_REFUSED;
    }
    settle();
    begin(device, (uint16_t)((bytes << 6) | MDIR | MEN), -1, 0);
    jim_twi_status result = JIM_TWI_OK;
    uint32_t start = jim_op1_cycles();
    for (unsigned got = 0; got < bytes && result == JIM_TWI_OK;) {
        if (TWI_INT_STAT & MERR) {
            result = JIM_TWI_NACK;
        } else if ((TWI_FIFO_STAT >> 2) & 3u) {
            out[got++] = (uint8_t)(TWI_RCV_DATA8 & 0xFFu);
            start = jim_op1_cycles();
        } else if (jim_op1_cycles() - start >= PHASE_TIMEOUT && !((TWI_FIFO_STAT >> 2) & 3u) &&
                   !(TWI_INT_STAT & MERR)) {
            result = JIM_TWI_TIMEOUT; /* E383: looked once more when the time is up, as wait_for does (E190) */
        }
    }
    if (result == JIM_TWI_OK) {
        const uint16_t got = wait_for(MCOMP);
        result = got == 0 ? JIM_TWI_TIMEOUT : got & MERR ? JIM_TWI_NACK : JIM_TWI_OK;
    }
    if (result != JIM_TWI_OK) {
        failed_status = result;
        stop();
    }
    return result;
}

/* SAFETY.md S4's commands (E210): `data` sent whole to `device`, only if it is one of its listed byte strings exactly
 * (JIM_TWI_COMMAND). The FIFO is fed as it empties (XMTSTAT: 00 empty, 01 one byte, 11 full; HRM p23-40). */
typedef struct allowed_command {
    uint8_t device, length;
    uint8_t at;              /* E213: a ranged 16-bit big-endian field's first byte, 0 for none */
    uint16_t low, high;
    uint8_t data[8];
} allowed_command;

static const allowed_command commands[] = {
#define JIM_TWI_ALLOW(device, reg, value, source)
#define JIM_TWI_COMMAND(device, length, source, ...) { device, length, 0, 0, 0, { __VA_ARGS__ } },
#define JIM_TWI_COMMAND_RANGE(device, length, source, at, low, high, ...) \
    { device, length, at, low, high, { __VA_ARGS__ } },
#include "twi_allowlist.def"
#undef JIM_TWI_COMMAND_RANGE
#undef JIM_TWI_COMMAND
#undef JIM_TWI_ALLOW
};

jim_twi_status jim_op1_twi_command(uint8_t device, const uint8_t *data, unsigned length)
{
    int listed = 0;
    for (uint32_t i = 0; i < sizeof commands / sizeof commands[0] && !listed; i++) {
        if (commands[i].device != device || commands[i].length != length) {
            continue;
        }
        const unsigned at = commands[i].at;
        int same = 1;
        for (unsigned k = 0; k < length; k++) {
            same &= (at && (k == at || k == at + 1u)) || commands[i].data[k] == data[k];
        }
        if (same && at) { /* SAFETY.md S4: the ranged field within its range */
            const unsigned field = (unsigned)data[at] << 8 | data[at + 1u];
            same = field >= commands[i].low && field <= commands[i].high;
        }
        listed = same;
    }
    if (!listed || length < 1u || length > 8u) {
        refused++;
        return JIM_TWI_REFUSED;
    }
    settle();
    begin(device, (uint16_t)((length << 6) | MEN), data[0], 0);
    jim_twi_status result = JIM_TWI_OK;
    uint32_t start = jim_op1_cycles();
    for (unsigned sent = 1; sent < length && result == JIM_TWI_OK;) {
        if (TWI_INT_STAT & MERR) {
            result = JIM_TWI_NACK;
        } else if ((TWI_FIFO_STAT & 3u) != 3u) {
            TWI_XMT_DATA8 = data[sent++];
            __asm__ volatile("SSYNC;");
            start = jim_op1_cycles();
        } else if (jim_op1_cycles() - start >= PHASE_TIMEOUT && (TWI_FIFO_STAT & 3u) == 3u &&
                   !(TWI_INT_STAT & MERR)) {
            result = JIM_TWI_TIMEOUT; /* E383: looked once more when the time is up */
        }
    }
    if (result == JIM_TWI_OK) {
        const uint16_t got = wait_for(MCOMP);
        result = got == 0 ? JIM_TWI_TIMEOUT : got & MERR ? JIM_TWI_NACK : JIM_TWI_OK;
    }
    if (result != JIM_TWI_OK) {
        failed_status = result;
        stop();
    }
    return result;
}

jim_twi_status jim_op1_twi_read(uint8_t device, uint8_t reg, uint8_t *out, unsigned bytes)
{
    if (!listed_read(device, reg, bytes)) {
        refused++;
        return JIM_TWI_REFUSED;
    }
    settle();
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
    if (result == JIM_TWI_OK) {
        /* E203: the bytes must be in the receive FIFO (RCVSTAT 01: one, 11: two). A transfer reported complete with
         * none (a stale MCOMP, or one seen at the timeout's last look, E190) read back 0xFF from the empty FIFO and
         * passed it on as data: the gauge read "control FF count FFFF". */
        const unsigned have = (TWI_FIFO_STAT >> 2) & 3u;
        if ((have == 1u ? 1u : have == 3u ? 2u : 0u) < bytes) {
            result = JIM_TWI_TIMEOUT;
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
    settle();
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
