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
#define PORTHIO_SET MMR16(0xFFC01708u)
#define PORTGIO MMR16(0xFFC01500u)
#define PORTHIO MMR16(0xFFC01700u)
#define PORTHIO_INEN MMR16(0xFFC01740u)
#define PORTH_MUX MMR16(0xFFC03218u)
#define MMR32(address) (*(volatile uint32_t *)(address))
/* The Samsung path (E25): the SPI controller, the timers, the PPI and DMA channel 0. */
#define SPI_CTL MMR16(0xFFC00500u)
#define SPI_STAT MMR16(0xFFC00508u)
#define SPI_TDBR MMR16(0xFFC0050Cu)
#define SPI_RDBR MMR16(0xFFC00510u)
#define SPI_BAUD MMR16(0xFFC00514u)
#define SPI_RXS 0x0020u
#define TIMER_CONFIG(n) MMR16(0xFFC00600u + 0x10u * (n))
#define TIMER_PERIOD(n) MMR32(0xFFC00608u + 0x10u * (n))
#define TIMER_WIDTH(n) MMR32(0xFFC0060Cu + 0x10u * (n))
#define TIMER_ENABLE MMR16(0xFFC00680u)
#define TIMER_DISABLE MMR16(0xFFC00684u)
#define TIMER_STATUS MMR32(0xFFC00688u)
#define PPI_CONTROL MMR16(0xFFC01000u)
#define PPI_COUNT MMR16(0xFFC01008u)
#define PPI_DELAY MMR16(0xFFC0100Cu)
#define PPI_FRAME MMR16(0xFFC01010u)
#define DMA0_NEXT_DESC MMR32(0xFFC00C00u)
#define DMA0_START_ADDR MMR32(0xFFC00C04u)
#define DMA0_CONFIG MMR16(0xFFC00C08u)
#define DMA0_X_COUNT MMR16(0xFFC00C10u)
#define DMA0_X_MODIFY MMR16(0xFFC00C14u)
#define DMA0_Y_COUNT MMR16(0xFFC00C18u)
#define DMA0_Y_MODIFY MMR16(0xFFC00C1Cu)
#define DMA0_IRQ_STATUS MMR16(0xFFC00C28u)
#define DMA0_PERIPHERAL_MAP MMR16(0xFFC00C2Cu)
/* Read only (ADSP-BF52x HRM rev 1.2, Table 6-4): the address the video reads now (p. 6-79), its lines left in the
 * frame (p. 6-84). */
#define DMA0_CURR_ADDR MMR32(0xFFC00C24u)
#define DMA0_CURR_Y_COUNT MMR16(0xFFC00C38u)
#define PORTF_FER MMR16(0xFFC03200u)
#define PORTG_FER MMR16(0xFFC03204u)
#define PORTF_MUX MMR16(0xFFC03210u)
#define PORTG_MUX MMR16(0xFFC03214u)
#define PORTG_HYSTERESIS MMR16(0xFFC03244u)
#define PIN_0xFFC03288 MMR16(0xFFC03288u) /* not identified; TE-BOOT sets bit 0 when it starts the PPI */
#define PORTF_MUX_PPI 0x1000u

#define RS 0x0004u  /* PG2, register select */
#define FS 0x0008u  /* PG3, the panel's frame sync, an input */
#define RD 0x0010u  /* PG4, read */
#define CS 0x0020u  /* PG5, chip select */
#define WR 0x0800u  /* PG11, write */
#define BUS (RS | RD | CS | WR)

#define EDGE 40u
#define READ_EDGE 600u
#define GAP 8000u
#define I2C_GAP 100000u /* after an I2C write: at least any gap TE-BOOT left without a recorded pause (panel_script.py's PAUSE_MIN, ADR 0021) */

enum op {
    SCRIPT, PORTH_LOW, PORTH_PINS, SPI_PINS, SPI_PACKET, RGB_TIMERS, RGB_START, BUS_PINS, WAIT_MS, CMD, CMD_RUN, WRITE, WRITE_READ, ID, CMD_PARAMS, PARAM, PARAM_RUN, END, TWI,
    PPI_PINS, FRAME_CMD
};
enum { VARIANT_DEFAULT = 'D', VARIANT_A = 'A', VARIANT_B = 'B', VARIANT_C2 = 'C', VARIANT_SAMSUNG = 'S' };

typedef struct step {
    uint8_t op;
    uint8_t a, b;     /* TWI: device, register; SCRIPT: the variant */
    uint16_t word;    /* bus word, or the TWI value */
    uint32_t count;   /* WAIT_MS: milliseconds; CMD_RUN, PARAM_RUN: words; ID: reads */
} step;

/* In SDRAM (op1.ld, .sdram_rodata; E59): read once, at power-on, before the video starts. Its 10 KB in L1 data bank A
 * went to the audio ring. */
static const step script[] __attribute__((section(".sdram_rodata.panel_script"))) = {
#define JIM_PANEL_SCRIPT(variant, src) { SCRIPT, VARIANT_##variant, 0, 0, 0 },
#define JIM_PANEL_PORTH_LOW(mask, src) { PORTH_LOW, 0, 0, mask, 0 },
#define JIM_PANEL_PORTH_PINS(mux, fer, src) { PORTH_PINS, 0, 0, mux, fer },
#define JIM_PANEL_SPI_PINS(src) { SPI_PINS, 0, 0, 0, 0 },
#define JIM_PANEL_SPI(b0, b1, b2, src) { SPI_PACKET, b0, b1, b2, 0 },
#define JIM_PANEL_RGB_TIMERS(src) { RGB_TIMERS, 0, 0, 0, 0 },
#define JIM_PANEL_RGB_START(src) { RGB_START, 0, 0, 0, 0 },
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

/* jim_op1_panel_slow_motion: added to every pause (only ever longer than TE-BOOT's). */
static uint32_t extra_pause_ms;

void jim_op1_panel_slow_motion(uint32_t ms)
{
    extra_pause_ms = ms;
}

/* jim_op1_panel_codec_signal: a pause after the codec read whose length tells how the read went. */
static int codec_signal;

void jim_op1_panel_codec_signal(int on)
{
    codec_signal = on;
}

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

static void wait_ms(uint32_t ms)
{
    for (uint32_t i = 0; i < ms; i++) {
        jim_op1_wait_cycles(JIM_OP1_CYCLES_PER_MS);
    }
}

/* JIM_PANEL_RGB_TIMERS: as TE-BOOT, with its 10 ms pauses (E25). */
static void rgb_timers(void)
{
    TIMER_DISABLE = 0x0080u;
    sync_wait(0);
    wait_ms(10);
    TIMER_CONFIG(7) = 0x020Du;
    sync_wait(0);
    wait_ms(10);
    PORTG_MUX = (PORTG_MUX & ~0x0C00u) | 0x0400u;
    sync_wait(0);
    wait_ms(10);
    PORTG_FER = PORTG_FER | 0x0800u; /* PG11: timer 7's output, the PPI's clock */
    sync_wait(0);
    wait_ms(10);
    TIMER_WIDTH(7) = 3u;
    TIMER_PERIOD(7) = 21u;
    sync_wait(0);
    wait_ms(10);
    PORTG_FER = PORTG_FER | 0x0060u; /* PG5, PG6: timers 0 and 1, the line and frame syncs */
    PORTG_MUX = PORTG_MUX & ~0x000Cu;
    TIMER_DISABLE = 0x0001u;
    TIMER_STATUS = 0x1011u;
    TIMER_PERIOD(0) = 270u;
    TIMER_WIDTH(0) = 30u;
    TIMER_CONFIG(0) = 0x02B9u;
    TIMER_DISABLE = 0x0002u;
    TIMER_STATUS = 0x2022u;
    TIMER_PERIOD(1) = 90180u;
    TIMER_WIDTH(1) = 2160u;
    TIMER_CONFIG(1) = 0x02B9u;
    sync_wait(0);
    wait_ms(20);
    PORTF_FER = 0xFFFFu;
    PORTF_MUX = PORTF_MUX | PORTF_MUX_PPI;
    PIN_0xFFC03288 = (PIN_0xFFC03288 & ~0x0003u) | 0x0001u;
    PPI_DELAY = 0u; /* TE-BOOT: 29. The data from the line sync on, so the panel's 160 rows show samples 0-159
                       (SAFETY.md S8, E32/E33) */
    PPI_COUNT = 239u;
    PPI_FRAME = 0;
    PPI_CONTROL = 0xB81Eu;
    sync_wait(0);
}

/* JIM_PANEL_SPI_PINS: as TE-BOOT's SPI set-up (E25). PH8 (another device's chip select) stays high. */
static void spi_pins(void)
{
    SPI_CTL = 0x0400u;
    PORTG_FER = PORTG_FER | 0x001Cu;
    PORTG_MUX = (PORTG_MUX & ~0x0003u) | 0x0002u;
    SPI_BAUD = 0x0028u;
    SPI_CTL = 0x1C08u;
    PORTH_FER = PORTH_FER & ~0x0100u;
    PORTHIO_DIR = PORTHIO_DIR | 0x0100u;
    sync_wait(0);
    SPI_CTL = 0x1008u;
    sync_wait(0);
}

/* JIM_PANEL_SPI: one 3-byte packet, each byte started by a read of SPI_RDBR (TIMOD 0) and waited for. */
/* What the SPI controller received during the packets (the panel's data-out line, if wired; E30). */
static jim_op1_panel_spi spi_seen = { 0, 0, 0xFFu, 0, { 0, 0, 0 } };

void jim_op1_panel_spi_seen(jim_op1_panel_spi *out)
{
    *out = spi_seen;
}

int jim_op1_panel_audio_pins(char played)
{
    /* SAFETY.md S8 (the owner's approval, 2026-11-30): the stock firmware's port G pin functions, read on the test
     * unit while it drove this Samsung panel and its audio (E23), so that SPORT0 reaches the codec. Exactly these
     * two values, only after the Samsung script; the multiplexer before the function enables, so no pin is handed
     * to a peripheral with the old multiplexing. The emulator gate accepted exactly these final values (E43; ADR 0021). */
    if (played != 'S') {
        return 1;
    }
    PORTG_MUX = 0x0550u;
    __asm__ volatile("SSYNC;");
    PORTG_FER = 0x8FFCu;
    __asm__ volatile("SSYNC;");
    return 0;
}

int jim_op1_panel_audio_power(char played)
{
    /* SAFETY.md S8 (the owner's approval, 2026-12-01, E52): PG1 high, as the stock firmware's power code does at every
     * start on this same Samsung unit (one function, 0x0193EE7C): low first, then an output, then high. Its function
     * enable bit is already clear (the audio pins, 0x8FFC). Only after the Samsung script; never driven low again. */
    if (played != 'S' || (PORTG_FER & 0x0002u)) {
        return 1;
    }
    PORTGIO_CLEAR = 0x0002u;
    PORTGIO_DIR = PORTGIO_DIR | 0x0002u;
    __asm__ volatile("SSYNC;");
    PORTGIO_SET = 0x0002u;
    __asm__ volatile("SSYNC;");
    return 0;
}

void jim_op1_panel_pins(jim_op1_panel_pins_seen *out)
{
    /* PG0's input buffer on, as TE-BOOT and the stock firmware leave it (their only input, E33); nothing else. */
    if (!(PORTGIO_INEN & 0x0001u)) {
        PORTGIO_INEN = PORTGIO_INEN | 0x0001u;
        __asm__ volatile("SSYNC;");
    }
    out->f = PORTFIO;
    out->g = PORTGIO;
    out->h = PORTHIO;
    out->f_inen = PORTFIO_INEN;
    out->g_inen = PORTGIO_INEN;
    out->h_inen = PORTHIO_INEN;
    out->g_dir = PORTGIO_DIR;
    out->h_dir = PORTHIO_DIR;
}

static void spi_received(int i, uint16_t value)
{
    spi_seen.rx_last[i] = (uint8_t)value;
    spi_seen.rx_or |= (uint8_t)value;
    spi_seen.rx_and &= (uint8_t)value;
}

static int spi_packet(uint8_t b0, uint8_t b1, uint8_t b2)
{
    const uint8_t bytes[3] = { b0, b1, b2 };
    SPI_CTL = 0x5008u;
    sync_wait(0);
    for (int i = 0; i < 3; i++) {
        SPI_TDBR = bytes[i];
        __asm__ volatile("SSYNC;");
        const uint16_t rx = SPI_RDBR; /* starts this byte's transfer; holds the byte before's */
        if (i > 0) {
            spi_received(i - 1, rx);
        }
        const uint32_t start = jim_op1_cycles();
        while (!(SPI_STAT & SPI_RXS)) {
            if (jim_op1_cycles() - start >= JIM_OP1_CYCLES_PER_MS) {
                spi_seen.stat_last = SPI_STAT;
                SPI_CTL = 0x1008u;
                return 1;
            }
        }
    }
    spi_seen.stat_last = SPI_STAT;
    SPI_CTL = 0x1008u; /* SPE off first, as TE-BOOT's handler: with SPE on, a read of SPI_RDBR starts a transfer */
    sync_wait(0);
    spi_received(2, SPI_RDBR);
    spi_seen.packets++;
    return 0;
}

/* The video's DMA descriptor (large list, 4 elements: the next descriptor's address, the start address). */
/* In .persist (op1.ld, E45): an image run from RAM replaces L1, and the video keeps streaming through this. */
static struct { uint32_t next, start; } rgb_descriptor __attribute__((section(".persist.2desc"), aligned(4)));

/* JIM_PANEL_RGB_START: the video on, as TE-BOOT (E25), streaming `frame`. */
static void rgb_start(const uint16_t *frame)
{
    rgb_descriptor.next = (uint32_t)&rgb_descriptor;
    rgb_descriptor.start = (uint32_t)frame;
    DMA0_NEXT_DESC = (uint32_t)&rgb_descriptor;
    DMA0_START_ADDR = (uint32_t)frame;
    DMA0_X_COUNT = 240u;
    DMA0_X_MODIFY = 2u;
    DMA0_Y_COUNT = 334u;
    DMA0_Y_MODIFY = 34u;
    DMA0_PERIPHERAL_MAP = 0;
    DMA0_CONFIG = 0x74B4u;
    TIMER_ENABLE = 0x0080u;
    DMA0_CONFIG = 0x74B5u;
    TIMER_ENABLE = 0x0003u;
    PPI_CONTROL = 0x381Fu;
    sync_wait(0);
}

/* Which frame the video streams from its next frame on (E169): the descriptor's start address, RAM the DMA reads at
 * the end of each frame (large descriptor list, NDSIZE 4: the next descriptor's address, then the start address;
 * HRM rev 1.2 pp. 6-15 to 6-17, Table 6-1). Written only while the video is mid-frame, interrupts off, so a fetch
 * never reads half of it: no register is written. The stock application keeps two frames too (E23). */
int jim_op1_panel_stream(const uint16_t *frame)
{
    if (rgb_descriptor.next != (uint32_t)&rgb_descriptor) {
        return -1; /* not streaming (not the Samsung path) */
    }
    if (rgb_descriptor.start == (uint32_t)frame) {
        return 0;
    }
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    const int mid = DMA0_CURR_Y_COUNT > 8u; /* 8 lines from the frame's end: about 0.4 ms */
    if (mid) {
        rgb_descriptor.start = (uint32_t)frame;
        __asm__ volatile("SSYNC;");
    }
    __asm__ volatile("STI %0;" : : "d"(mask));
    return mid ? 0 : 1;
}

uint32_t jim_op1_panel_reading(void)
{
    return DMA0_CURR_ADDR;
}

uint32_t jim_op1_panel_lines_left(void)
{
    return DMA0_CURR_Y_COUNT;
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

uint32_t jim_op1_panel_init(jim_op1_panel_result *result, char confirmed, const uint16_t *frame)
{
    uint32_t ids = 0;
    uint16_t answer[16];
    result->steps = 0;
    result->twi_failed = 0;
    result->variant = 0;
    result->script = VARIANT_DEFAULT;
    result->by_owner = 0;
    has_frame_cmd = 0;
    /*
     * The board check TE-BOOT makes first (E24): the codec's register 0. Nonzero:
     * the Samsung panel, its own script. Zero: the parallel-bus family, chosen by
     * the panel probes. A failed read is that family too, as for TE-BOOT, unless
     * the owner confirmed the Samsung panel.
     */
    uint16_t codec = 0;
    const jim_twi_status read = jim_op1_twi_read_codec(&codec);
    result->codec = codec;
    result->codec_read = (uint8_t)read;
    uint32_t from = script_start(VARIANT_DEFAULT);
    if ((read == JIM_TWI_OK && codec != 0) || (read != JIM_TWI_OK && confirmed == VARIANT_SAMSUNG)) {
        from = script_start(VARIANT_SAMSUNG);
        result->script = VARIANT_SAMSUNG;
        result->by_owner = read != JIM_TWI_OK;
        if (!frame) {
            return 1;
        }
        /* Codec signal (diagnostics): the panel lights 10 s later if the codec answered, 30 s if not. */
        for (uint32_t ms = 0; ms < (codec_signal ? (read == JIM_TWI_OK ? 10000u : 30000u) : 0u); ms++) {
            jim_op1_wait_cycles(JIM_OP1_CYCLES_PER_MS);
        }
    } else if (confirmed == VARIANT_SAMSUNG) {
        result->variant = '?'; /* the codec says this is not a Samsung-panel board: the owner's word is wrong */
        return 1;
    }
    if (from == NONE) {
        return 1;
    }
    for (uint32_t i = from; i < STEPS && script[i].op != SCRIPT; i++) {
        const step *s = &script[i];
        char named = 0;
        switch (s->op) {
        case SPI_PINS:
            spi_pins();
            break;
        case SPI_PACKET:
            if (spi_packet(s->a, s->b, (uint8_t)s->word)) {
                return result->steps + 1;
            }
            break;
        case RGB_TIMERS:
            rgb_timers();
            break;
        case RGB_START:
            rgb_start(frame);
            break;
        case PORTH_LOW:
            /* As TE-BOOT: the pins to GPIO (INIT already has them so), driven low, then outputs. */
            PORTH_FER = PORTH_FER & ~s->word;
            PORTHIO_CLEAR = s->word;
            PORTHIO_DIR = PORTHIO_DIR | s->word;
            __asm__ volatile("SSYNC;");
            break;
        case PORTH_PINS:
            /* As TE-BOOT: port H's multiplexer, then its pin functions (E28). */
            PORTH_MUX = s->word;
            PORTH_FER = (uint16_t)s->count;
            __asm__ volatile("SSYNC;");
            break;
        case BUS_PINS:
            bus_pins();
            break;
        case WAIT_MS:
            for (uint32_t ms = 0; ms < s->count + extra_pause_ms; ms++) {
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

void jim_op1_panel_video_service(void)
{
    if (DMA0_IRQ_STATUS & 0x0001u) { /* DMA_DONE: a frame sent */
        DMA0_IRQ_STATUS = 0x0001u;   /* write 1 to clear, as TE-BOOT's handler does each frame (E28) */
    }
}
