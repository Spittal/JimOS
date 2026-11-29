/*
 * The guarded panel driver (SAFETY.md S8; op1_panel.h). The only file that
 * may touch GPIO ports F and G and the pin function registers, and it only
 * plays panel_sequence.def: each step is defined in that file's header, and
 * implemented here with TE-BOOT's own pin order (op1emu pin trace, M2.1).
 *
 * Timing is never shorter than TE-BOOT's: each strobe edge is held at least
 * EDGE cycles (TE-BOOT: 2-7 for writes) or READ_EDGE (TE-BOOT: about 500 for
 * reads), each transaction is followed by GAP cycles (TE-BOOT: at most about
 * 6,600 between the transactions of a sequence), each I2C write by I2C_GAP,
 * and each pause in the
 * script is waited in full. A run of identical words (the memory clear) has
 * no gap: TE-BOOT wrote those back to back.
 *
 * The script is the 400x200 panel's. TE-BOOT probes the panel first and takes
 * another path for the other variants; their probe answers (from
 * Hundekraft/op1emu's study of R246, reproduced by TE-BOOT in op1emu, E16) are
 * checked at the same points, and the driver stops there if the panel is not
 * the one the script was recorded from. Everything before those points is the
 * same for every variant in TE-BOOT's traces.
 */
#include "jim/platform/op1_panel.h"

#include "jim/platform/op1_cycles.h"
#include "jim/platform/op1_twi.h"

#define MMR16(address) (*(volatile uint16_t *)(address))

#define PORTFIO MMR16(0xFFC00700u)
#define PORTFIO_DIR MMR16(0xFFC00730u)
#define PORTFIO_INEN MMR16(0xFFC00740u)
#define PORTGIO_CLEAR MMR16(0xFFC01504u)
#define PORTGIO_SET MMR16(0xFFC01508u)
#define PORTGIO_DIR MMR16(0xFFC01530u)
#define PORTGIO_POLAR MMR16(0xFFC01534u)
#define PORTGIO_EDGE MMR16(0xFFC01538u)
#define PORTGIO_BOTH MMR16(0xFFC0153Cu)
#define PORTGIO_INEN MMR16(0xFFC01540u)
#define PORTF_FER MMR16(0xFFC03200u)
#define PORTG_FER MMR16(0xFFC03204u)
#define PORTF_MUX MMR16(0xFFC03210u)
#define PORTG_MUX MMR16(0xFFC03214u)
#define PORTG_HYSTERESIS MMR16(0xFFC03244u)
#define PIN_0xFFC03288 MMR16(0xFFC03288u) /* not identified; TE-BOOT sets bit 0 when it starts the PPI */

#define RS 0x0004u  /* PG2, register select */
#define FS 0x0008u  /* PG3, the panel's frame sync, an input */
#define RD 0x0010u  /* PG4, read */
#define CS 0x0020u  /* PG5, chip select */
#define WR 0x0800u  /* PG11, write */
#define BUS (RS | RD | CS | WR)

#define EDGE 40u
#define READ_EDGE 600u
#define GAP 8000u
#define I2C_GAP 40000u /* after an I2C write: TE-BOOT left about 32,000 cycles between its back-to-back ones */

enum op { BUS_PINS, WAIT_MS, CMD, CMD_RUN, WRITE, WRITE_READ, ID, TWI, PPI_PINS };

typedef struct step {
    uint8_t op;
    uint8_t a, b;     /* TWI: device, register */
    uint16_t word;    /* bus word, or the TWI value */
    uint32_t count;   /* WAIT_MS: milliseconds; CMD_RUN: words; ID: reads */
} step;

static const step script[] = {
#define JIM_PANEL_BUS_PINS(src) { BUS_PINS, 0, 0, 0, 0 },
#define JIM_PANEL_WAIT_MS(ms, src) { WAIT_MS, 0, 0, 0, ms },
#define JIM_PANEL_CMD(word, src) { CMD, 0, 0, word, 1 },
#define JIM_PANEL_CMD_RUN(word, n, src) { CMD_RUN, 0, 0, word, n },
#define JIM_PANEL_WRITE(word, src) { WRITE, 0, 0, word, 1 },
#define JIM_PANEL_WRITE_READ(word, src) { WRITE_READ, 0, 0, word, 1 },
#define JIM_PANEL_ID(word, reads, src) { ID, 0, 0, word, reads },
#define JIM_PANEL_TWI(device, reg, value, src) { TWI, device, reg, value, 0 },
#define JIM_PANEL_PPI_PINS(src) { PPI_PINS, 0, 0, 0, 0 },
#include "panel_sequence.def"
};

static inline void sync_wait(uint32_t cycles)
{
    __asm__ volatile("SSYNC;");
    jim_op1_wait_cycles(cycles);
}

/* JIM_PANEL_BUS_PINS: the bus pins to GPIO, outputs, idle high; other pins kept. */
static void bus_pins(void)
{
    PORTF_FER = 0;
    PORTFIO_DIR = 0xFFFFu;
    PORTFIO = 0;
    PORTG_FER = PORTG_FER & ~BUS;
    PORTGIO_DIR = PORTGIO_DIR | BUS;
    PORTGIO_SET = BUS;
    sync_wait(GAP);
}

/* One read inside a chip select: PORTF already an input. As TE-BOOT, sampled after RD rises. */
static uint16_t read_word(void)
{
    PORTGIO_CLEAR = RD;
    sync_wait(READ_EDGE);
    PORTGIO_SET = RD;
    sync_wait(READ_EDGE);
    return PORTFIO;
}

/*
 * One write, then `reads` reads in the same chip select (RS raised before them
 * when `rs_high_for_reads`). Returns the last word read.
 */
static uint16_t transaction(int rs_high, uint16_t word, uint32_t reads, int rs_high_for_reads, uint16_t *out)
{
    if (rs_high) {
        PORTGIO_SET = RS;
    } else {
        PORTGIO_CLEAR = RS;
    }
    sync_wait(EDGE);
    PORTGIO_CLEAR = CS;
    PORTGIO_CLEAR = WR;
    PORTFIO = word;
    sync_wait(EDGE);
    PORTGIO_SET = WR;
    sync_wait(EDGE);
    uint16_t last = 0;
    if (reads) {
        PORTFIO_DIR = 0;
        PORTFIO_INEN = 0xFFFFu;
        if (rs_high_for_reads) {
            PORTGIO_SET = RS;
        }
        sync_wait(READ_EDGE);
        for (uint32_t i = 0; i < reads; i++) {
            last = read_word();
            if (out) {
                out[i] = last;
            }
        }
    }
    PORTGIO_SET = CS;
    if (reads) {
        PORTFIO_DIR = 0xFFFFu;
        PORTFIO_INEN = 0;
    }
    __asm__ volatile("SSYNC;");
    return last;
}

/* JIM_PANEL_PPI_PINS: hand the bus to the PPI, PG3 (frame sync) an input; as TE-BOOT, by read-modify-write. */
static void ppi_pins(void)
{
    PORTG_MUX = PORTG_MUX | 0x0400u;
    PORTG_FER = PORTG_FER | CS;
    PORTF_MUX = PORTF_MUX | 0x1000u;
    PIN_0xFFC03288 = PIN_0xFFC03288 | 0x0001u;
    PORTGIO_INEN = PORTGIO_INEN | FS;
    PORTG_HYSTERESIS = PORTG_HYSTERESIS | FS;
    PORTGIO_POLAR = PORTGIO_POLAR | FS;
    PORTGIO_EDGE = PORTGIO_EDGE | FS;
    PORTGIO_BOTH = PORTGIO_BOTH & ~FS;
    __asm__ volatile("SSYNC;");
}

/* Another variant's answer to a probe, or 0: 'B' (SSD1963, 376x188), 'A' (8-bit, 320x156), 'C' (C2, 376x188). */
static char other_variant(uint16_t probe, const uint16_t *answer, uint32_t count)
{
    static const uint8_t ssd1963[5] = { 0x01, 0x57, 0x61, 0x01, 0xFF };
    if (probe == 0x00A1 && count == 5) {
        uint32_t same = 0;
        for (uint32_t i = 0; i < 5; i++) {
            same += (answer[i] & 0xFFu) == ssd1963[i];
        }
        return same == 5 ? 'B' : 0;
    }
    if (probe == 0x0004 && count >= 3) {
        return (answer[1] & 0xFFu) == 0xFE && (answer[2] & 0xFFu) == 0x94 ? 'A' : 0;
    }
    if (probe == 0x0F15 && count == 1) {
        return (answer[0] & 0xFFu) == 0xEF ? 'C' : 0;
    }
    return 0;
}

uint32_t jim_op1_panel_init(jim_op1_panel_result *result)
{
    uint32_t ids = 0;
    uint16_t answer[16];
    result->steps = 0;
    result->twi_failed = 0;
    result->variant = 0;
    for (uint32_t i = 0; i < sizeof script / sizeof script[0]; i++) {
        const step *s = &script[i];
        switch (s->op) {
        case BUS_PINS:
            bus_pins();
            break;
        case WAIT_MS:
            for (uint32_t ms = 0; ms < s->count; ms++) {
                jim_op1_wait_cycles(JIM_OP1_CYCLES_PER_MS);
            }
            break;
        case CMD:
        case WRITE:
            transaction(s->op == WRITE, s->word, 0, 0, 0);
            sync_wait(GAP);
            break;
        case CMD_RUN:
            for (uint32_t n = 0; n < s->count; n++) {
                transaction(0, s->word, 0, 0, 0);
            }
            sync_wait(GAP);
            break;
        case WRITE_READ:
            answer[0] = transaction(1, s->word, 1, 0, 0);
            sync_wait(GAP);
            result->variant = other_variant(s->word, answer, 1);
            if (result->variant) {
                return i + 1;
            }
            break;
        case ID:
            transaction(0, s->word, s->count, 1, answer);
            for (uint32_t n = 0; n < s->count && ids < 10; n++) {
                result->id[ids++] = answer[n];
            }
            sync_wait(GAP);
            result->variant = other_variant(s->word, answer, s->count);
            if (result->variant) {
                return i + 1;
            }
            break;
        case TWI:
            if (jim_op1_twi_write(s->a, s->b, (uint8_t)s->word) != JIM_TWI_OK) {
                result->twi_failed++;
                return i + 1;
            }
            sync_wait(I2C_GAP);
            break;
        case PPI_PINS:
            ppi_pins();
            break;
        default:
            return i + 1;
        }
        result->steps++;
    }
    return 0;
}

void jim_op1_panel_frame_pins(void)
{
    PORTGIO_CLEAR = RS;
    PORTF_FER = 0xFFFFu;
    PORTG_FER = PORTG_FER | WR;
    __asm__ volatile("SSYNC;");
}
