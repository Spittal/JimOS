/*
 * The guarded panel driver (SAFETY.md S8; op1_panel.h). The only file that
 * may touch GPIO ports F, G and H and the pin function registers, and it only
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
 * One script per panel variant (panel_sequence.def). TE-BOOT probes the panel
 * and takes another path for each variant; the driver checks the same probe
 * answers with TE-BOOT's own tests (found by varying the emulated panel's
 * answers, E17) and, at the probe step that names another variant, continues
 * in that variant's script if there is one and both scripts are the same up
 * to that step (tools/check_safety.py checks this too). Otherwise it stops
 * there: the steps before are the same for every variant in TE-BOOT's traces.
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
#define PORTHIO_CLEAR MMR16(0xFFC01704u)
#define PORTHIO_DIR MMR16(0xFFC01730u)
#define PORTH_FER MMR16(0xFFC03208u)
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
#define I2C_GAP 100000u /* after an I2C write: at least any gap TE-BOOT left without a recorded pause (panel_script.py PAUSE_MIN) */

enum op {
    SCRIPT, PORTH_LOW, BUS_PINS, WAIT_MS, CMD, CMD_RUN, WRITE, WRITE_READ, ID, CMD_PARAMS, PARAM, PARAM_RUN, END, TWI,
    PPI_PINS, FRAME_CMD
};
enum { VARIANT_DEFAULT = 'D', VARIANT_A = 'A', VARIANT_B = 'B', VARIANT_C2 = 'C' };

typedef struct step {
    uint8_t op;
    uint8_t a, b;     /* TWI: device, register; SCRIPT: the variant */
    uint16_t word;    /* bus word, or the TWI value */
    uint32_t count;   /* WAIT_MS: milliseconds; CMD_RUN, PARAM_RUN: words; ID: reads */
} step;

static const step script[] = {
#define JIM_PANEL_SCRIPT(variant, src) { SCRIPT, VARIANT_##variant, 0, 0, 0 },
#define JIM_PANEL_PORTH_LOW(mask, src) { PORTH_LOW, 0, 0, mask, 0 },
#define JIM_PANEL_BUS_PINS(src) { BUS_PINS, 0, 0, 0, 0 },
#define JIM_PANEL_WAIT_MS(ms, src) { WAIT_MS, 0, 0, 0, ms },
#define JIM_PANEL_CMD(word, src) { CMD, 0, 0, word, 1 },
#define JIM_PANEL_CMD_RUN(word, n, src) { CMD_RUN, 0, 0, word, n },
#define JIM_PANEL_WRITE(word, src) { WRITE, 0, 0, word, 1 },
#define JIM_PANEL_WRITE_READ(word, src) { WRITE_READ, 0, 0, word, 1 },
#define JIM_PANEL_ID(word, reads, src) { ID, 0, 0, word, reads },
#define JIM_PANEL_CMD_PARAMS(word, src) { CMD_PARAMS, 0, 0, word, 1 },
#define JIM_PANEL_PARAM(word, src) { PARAM, 0, 0, word, 1 },
#define JIM_PANEL_PARAM_RUN(word, n, src) { PARAM_RUN, 0, 0, word, n },
#define JIM_PANEL_END(src) { END, 0, 0, 0, 0 },
#define JIM_PANEL_TWI(device, reg, value, src) { TWI, device, reg, value, 0 },
#define JIM_PANEL_PPI_PINS(src) { PPI_PINS, 0, 0, 0, 0 },
#define JIM_PANEL_FRAME_CMD(word, src) { FRAME_CMD, 0, 0, word, 1 },
#include "panel_sequence.def"
};

#define STEPS (sizeof script / sizeof script[0])
#define NONE 0xFFFFFFFFu

/* The played script's FRAME_CMD word, if it has one: sent before each frame. */
static uint16_t frame_cmd;
static int has_frame_cmd;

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

/*
 * One read inside a chip select: PORTF already an input. As TE-BOOT: RD low,
 * PORTF sampled while RD is still low (the panel stops driving the lines when
 * RD rises; sampling after that read nothing on the first hardware run, E19),
 * then RD high.
 */
static uint16_t read_word(void)
{
    PORTGIO_CLEAR = RD;
    sync_wait(READ_EDGE);
    const uint16_t word = PORTFIO;
    PORTGIO_SET = RD;
    sync_wait(READ_EDGE);
    return word;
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

/*
 * JIM_PANEL_CMD_PARAMS, PARAM, END, in TE-BOOT's order for them (variant A's
 * trace): the word on PORTF before WR falls, latched as WR rises; RS raised
 * once after the command; CS kept low until END.
 */
static void open_command(uint16_t word)
{
    PORTGIO_CLEAR = RS;
    sync_wait(EDGE);
    PORTGIO_CLEAR = CS;
    PORTFIO = word;
    sync_wait(EDGE);
    PORTGIO_CLEAR = WR;
    sync_wait(EDGE);
    PORTGIO_SET = WR;
    sync_wait(EDGE);
    PORTGIO_SET = RS;
    sync_wait(EDGE);
}

static void param(uint16_t word)
{
    PORTFIO = word;
    sync_wait(EDGE);
    PORTGIO_CLEAR = WR;
    sync_wait(EDGE);
    PORTGIO_SET = WR;
    sync_wait(EDGE);
}

static void end_command(void)
{
    PORTGIO_SET = CS;
    __asm__ volatile("SSYNC;");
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

/*
 * The variant a probe's answer names, or 0: TE-BOOT's own tests (E17), on the
 * low byte of each read. 'B' (SSD1963, 376x188): reads 2 and 3 after 0x00A1
 * are 0x57, 0x61. 'A' (8-bit, 320x156): those after 0x0004 are 0xFE, 0x94.
 * 'C' (C2, 376x188): the read after 0x0F15 is 0xEF. tools/check_safety.py's
 * PANEL_PROBES names the same steps.
 */
static char probe_variant(uint16_t probe, const uint16_t *answer, uint32_t count)
{
    if (probe == 0x00A1 && count >= 3) {
        return (answer[1] & 0xFFu) == 0x57 && (answer[2] & 0xFFu) == 0x61 ? VARIANT_B : 0;
    }
    if (probe == 0x0004 && count >= 3) {
        return (answer[1] & 0xFFu) == 0xFE && (answer[2] & 0xFFu) == 0x94 ? VARIANT_A : 0;
    }
    if (probe == 0x0F15 && count == 1) {
        return (answer[0] & 0xFFu) == 0xEF ? VARIANT_C2 : 0;
    }
    return 0;
}

/* The index of the first step of `variant`'s script, or NONE. */
static uint32_t script_start(char variant)
{
    for (uint32_t i = 0; i < STEPS; i++) {
        if (script[i].op == SCRIPT && script[i].a == (uint8_t)variant) {
            return i + 1;
        }
    }
    return NONE;
}

static int same_step(const step *x, const step *y)
{
    return x->op == y->op && x->a == y->a && x->b == y->b && x->word == y->word && x->count == y->count;
}

/*
 * Where the played script, at index `at` (started at `from`), may continue in
 * the script starting at `to`: the same position, if the two are the same up
 * to and including it. NONE otherwise.
 */
static uint32_t switch_to(uint32_t from, uint32_t at, uint32_t to)
{
    if (to == NONE) {
        return NONE;
    }
    for (uint32_t k = 0; k <= at - from; k++) {
        if (to + k >= STEPS || script[to + k].op == SCRIPT || !same_step(&script[from + k], &script[to + k])) {
            return NONE;
        }
    }
    return to + (at - from);
}

uint32_t jim_op1_panel_init(jim_op1_panel_result *result, char confirmed)
{
    uint32_t ids = 0;
    uint16_t answer[16];
    result->steps = 0;
    result->twi_failed = 0;
    result->variant = 0;
    result->script = VARIANT_DEFAULT;
    result->by_owner = 0;
    has_frame_cmd = 0;
    uint32_t from = script_start(VARIANT_DEFAULT);
    if (from == NONE) {
        return 1;
    }
    for (uint32_t i = from; i < STEPS && script[i].op != SCRIPT; i++) {
        const step *s = &script[i];
        char named = 0;
        switch (s->op) {
        case PORTH_LOW:
            /* As TE-BOOT: the pins to GPIO (INIT already has them so), driven low, then outputs. */
            PORTH_FER = PORTH_FER & ~s->word;
            PORTHIO_CLEAR = s->word;
            PORTHIO_DIR = PORTHIO_DIR | s->word;
            __asm__ volatile("SSYNC;");
            break;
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
            named = probe_variant(s->word, answer, 1);
            break;
        case ID:
            transaction(0, s->word, s->count, 1, answer);
            for (uint32_t n = 0; n < s->count && ids < 10; n++) {
                result->id[ids++] = answer[n];
            }
            sync_wait(GAP);
            named = probe_variant(s->word, answer, s->count);
            break;
        case CMD_PARAMS:
            open_command(s->word);
            break;
        case PARAM:
        case PARAM_RUN:
            for (uint32_t n = 0; n < s->count; n++) {
                param(s->word);
            }
            break;
        case END:
            end_command();
            sync_wait(GAP);
            break;
        case TWI:
            if (jim_op1_twi_write(s->a, s->b, (uint8_t)s->word) != JIM_TWI_OK) {
                result->twi_failed++;
                return result->steps + 1;
            }
            sync_wait(I2C_GAP);
            break;
        case PPI_PINS:
            ppi_pins();
            break;
        case FRAME_CMD:
            frame_cmd = s->word;
            has_frame_cmd = 1;
            break;
        default:
            return result->steps + 1;
        }
        result->steps++;
        if (!named && result->script == VARIANT_DEFAULT && s->op == ID && s->word == 0x0004) {
            /*
             * Fail closed (E19): past this probe TE-BOOT's paths part, and only a
             * variant identified by its answer may go on. The default panel has no
             * positive test (its real answers are unknown), and an unreadable answer
             * would look the same, so the DEFAULT script stops here, unless the
             * image was built for a variant the owner confirmed (SAFETY.md S8):
             * then it continues in that variant's script, recorded in by_owner.
             */
            if (!confirmed) {
                result->variant = '?';
                return result->steps;
            }
            named = confirmed;
            result->by_owner = 1;
        }
        if (named && named != result->script) {
            /* Another variant: its script, if it has one and agrees so far; else stop here. */
            const uint32_t to = result->script == VARIANT_DEFAULT ? switch_to(from, i, script_start(named)) : NONE;
            if (to == NONE) {
                result->variant = named;
                return result->steps;
            }
            from = script_start(named);
            i = to;
            result->script = named;
        }
    }
    return 0;
}

void jim_op1_panel_frame_start(void)
{
    if (!has_frame_cmd) {
        PORTGIO_CLEAR = RS;
        PORTF_FER = 0xFFFFu;
        PORTG_FER = PORTG_FER | WR;
        __asm__ volatile("SSYNC;");
        return;
    }
    /* As TE-BOOT before each of variant A's frames: the bus back to GPIO, the command, then to the PPI. */
    PORTF_FER = 0;
    PORTFIO_DIR = 0xFFFFu;
    PORTFIO = 0;
    PORTG_FER = PORTG_FER & ~BUS;
    PORTGIO_DIR = PORTGIO_DIR | BUS;
    PORTGIO_SET = BUS;
    sync_wait(EDGE);
    PORTGIO_CLEAR = RS;
    sync_wait(EDGE);
    PORTGIO_CLEAR = CS;
    PORTFIO = frame_cmd;
    sync_wait(EDGE);
    PORTGIO_CLEAR = WR;
    sync_wait(EDGE);
    PORTGIO_SET = WR;
    sync_wait(EDGE);
    PORTGIO_SET = RS | CS;
    sync_wait(EDGE);
    PORTG_FER = PORTG_FER | CS;
    PORTF_FER = 0xFFFFu;
    PORTG_FER = PORTG_FER | WR;
    PORTGIO_CLEAR = FS;
    __asm__ volatile("SSYNC;");
}

int jim_op1_panel_frame_gpio(const uint16_t *pixels, uint32_t count)
{
    if (!has_frame_cmd) {
        return 1;
    }
    /*
     * The bus back to GPIO as before each PPI frame, then the frame command and
     * the pixels as its parameters with RS high, as the script's memory clear
     * writes them (CMD_PARAMS, PARAM_RUN): each pixel's high byte, then its low
     * byte (the display command set's order for 16-bit colour on an 8-bit bus).
     */
    PORTF_FER = 0;
    PORTFIO_DIR = 0xFFFFu;
    PORTFIO = 0;
    PORTG_FER = PORTG_FER & ~BUS;
    PORTGIO_DIR = PORTGIO_DIR | BUS;
    PORTGIO_SET = BUS;
    sync_wait(EDGE);
    open_command(frame_cmd);
    for (uint32_t i = 0; i < count; i++) {
        param((uint16_t)(pixels[i] >> 8));
        param((uint16_t)(pixels[i] & 0xFFu));
    }
    end_command();
    sync_wait(GAP);
    return 0;
}
