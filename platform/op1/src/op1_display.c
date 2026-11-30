/*
 * PPI frames, configured as TE-BOOT configures them for each panel (register
 * write traces, op1emu patch 0010, E19). The PPI sends with frame syncs from
 * timers 0 (each line) and 1 (the frame), counting the PPI's clock, which
 * timer 7 makes from the system clock:
 *
 *   default 400x200: PPI_CONTROL 0xB80E at set-up, 0x380F per frame (16-bit
 *     data); PPI_COUNT 199, PPI_FRAME 400; timer 7 period 14, width 3; timer 0
 *     period 200, width 199; timer 1 width 80,000 (200 x 400).
 *   variant A 320x156: PPI_CONTROL 0x808E at set-up, 0x008F per frame (8-bit
 *     data, packing: each 16-bit word leaves as two bytes); PPI_COUNT 311,
 *     PPI_FRAME 320; timer 7 period 7, width 3; timer 0 period 312, width
 *     311; timer 1 width 99,840 (312 x 320).
 *
 * Set-up once: timers 0, 1, 7 stopped, then configured, then the PPI. Each
 * frame: timers 0 and 1 stopped, the panel driver's frame start (variant A's
 * memory-write command), DMA channel 0 set for the frame (16-bit words, 2D),
 * the PPI enabled, timers 0, 1, 7 started. Between frames TE-BOOT leaves the
 * PPI and timers running; so does this. op1emu models none of the timers:
 * scripts/emu-panel-check.sh compares these writes with TE-BOOT's instead.
 * Emulator only: see op1_display.h.
 */
#include "jim/platform/op1_display.h"

#include "jim/platform/op1_cycles.h"
#include "jim/platform/op1_panel.h"

#define MMR16(address) (*(volatile uint16_t *)(address))
#define MMR32(address) (*(volatile uint32_t *)(address))

/* DMA channel 0 (ADSP-BF52x hardware reference, DMA chapter). */
#define DMA0_START_ADDR MMR32(0xFFC00C04u)
#define DMA0_CONFIG MMR16(0xFFC00C08u)
#define DMA0_X_COUNT MMR16(0xFFC00C10u)
#define DMA0_X_MODIFY MMR16(0xFFC00C14u)
#define DMA0_Y_COUNT MMR16(0xFFC00C18u)
#define DMA0_Y_MODIFY MMR16(0xFFC00C1Cu)
#define DMA0_IRQ_STATUS MMR16(0xFFC00C28u)
#define DMA0_PERIPHERAL_MAP MMR16(0xFFC00C2Cu)

#define DMA_EN 0x0001u
#define DMA_WDSIZE_16 0x0004u
#define DMA_2D 0x0010u
#define DMA_DI_SEL 0x0020u
#define DMA_DONE 0x0001u
#define DMA_RUN 0x0008u

/* PPI. */
#define PPI_CONTROL MMR16(0xFFC01000u)
#define PPI_STATUS MMR16(0xFFC01004u) /* read only here: never cleared, so no write differs from TE-BOOT's */
#define PPI_COUNT MMR16(0xFFC01008u)
#define PPI_DELAY MMR16(0xFFC0100Cu)
#define PPI_FRAME MMR16(0xFFC01010u)

/* Timers (ADSP-BF52x hardware reference, general-purpose timers). */
#define TIMER_CONFIG(n) MMR16(0xFFC00600u + 0x10u * (n))
#define TIMER_PERIOD(n) MMR32(0xFFC00608u + 0x10u * (n))
#define TIMER_WIDTH(n) MMR32(0xFFC0060Cu + 0x10u * (n))
#define TIMER_ENABLE MMR16(0xFFC00680u)
#define TIMER_DISABLE MMR16(0xFFC00684u)
#define TIMER_STATUS MMR32(0xFFC00688u)

/* TE-BOOT's values. */
#define TIMERS_ALL 0x0083u        /* timers 0, 1, 7 */
#define TIMERS_SYNC 0x0003u       /* timers 0, 1 */
#define TIMER_STATUS_CLEAR 0x3033u
#define TIMER0_CONFIG 0x02B9u     /* PWM, period count, counts the PPI clock: the line sync */
#define TIMER1_CONFIG 0x02B1u     /* PWM, width count, counts the PPI clock: the frame sync */
#define TIMER7_CONFIG 0x020Du     /* PWM, from the system clock: the PPI clock */
#define TIMER7_WIDTH 3u

typedef struct mode {
    uint16_t setup_control, frame_control;
    uint32_t samples;      /* PPI samples a line */
    uint32_t clock_period; /* timer 7 */
} mode;

static const mode default_mode = { 0xB80Eu, 0x380Fu, 200u, 14u };
static const mode a_mode = { 0x808Eu, 0x008Fu, 312u, 7u };

static char configured;

jim_op1_screen jim_op1_display_screen(char script)
{
    jim_op1_screen screen = { 0, 0, script, 0, 0, 0 };
    if (script == 'D') {
        screen = (jim_op1_screen){ 400, 200, script, 400, 200, 399 };
    } else if (script == 'A') {
        screen = (jim_op1_screen){ 320, 156, script, 320, 156, 319 };
    } else if (script == 'S') {
        screen = (jim_op1_screen){ 320, 160, script, 334, 256, 311 }; /* the panel's window: E32, E33, E35 */
    }
    return screen;
}

static void set_up(const mode *m, jim_op1_screen screen)
{
    TIMER_DISABLE = TIMERS_ALL;
    TIMER_CONFIG(7) = TIMER7_CONFIG;
    TIMER_WIDTH(7) = TIMER7_WIDTH;
    TIMER_PERIOD(7) = m->clock_period;
    TIMER_STATUS = TIMER_STATUS_CLEAR;
    TIMER_PERIOD(1) = 0;
    TIMER_WIDTH(1) = m->samples * (uint32_t)screen.width;
    TIMER_CONFIG(1) = TIMER1_CONFIG;
    TIMER_PERIOD(0) = m->samples;
    TIMER_WIDTH(0) = m->samples - 1u;
    TIMER_CONFIG(0) = TIMER0_CONFIG;
    PPI_DELAY = 0;
    PPI_COUNT = (uint16_t)(m->samples - 1u);
    PPI_FRAME = (uint16_t)screen.width;
    PPI_CONTROL = m->setup_control;
    __asm__ volatile("SSYNC;");
    configured = screen.script;
}

uint32_t jim_op1_display_status(void)
{
    return (uint32_t)PPI_STATUS | (uint32_t)DMA0_IRQ_STATUS << 16;
}

int jim_op1_display_show(const jim_rgb565 *frame, jim_op1_screen screen)
{
    if (screen.script == 'S') {
        return 0; /* streamed continuously since the panel script's RGB_START: the frame shows as drawn */
    }
    const mode *m = screen.script == 'A' ? &a_mode : screen.script == 'D' ? &default_mode : 0;
    if (!m || screen.width <= 0 || screen.height <= 0) {
        return 1;
    }
    if (configured != screen.script) {
        set_up(m, screen);
    }
    TIMER_DISABLE = TIMERS_SYNC;
    __asm__ volatile("SSYNC;");

    jim_op1_panel_frame_start();

    DMA0_IRQ_STATUS = DMA_DONE;
    DMA0_START_ADDR = (uint32_t)frame;
    DMA0_X_COUNT = (uint16_t)screen.height;  /* pixels a line */
    DMA0_X_MODIFY = sizeof(jim_rgb565);
    DMA0_Y_COUNT = (uint16_t)screen.width;   /* lines a frame */
    DMA0_Y_MODIFY = sizeof(jim_rgb565);
    DMA0_PERIPHERAL_MAP = 0;                 /* the PPI */
    DMA0_CONFIG = DMA_WDSIZE_16 | DMA_2D | DMA_DI_SEL;
    DMA0_CONFIG = DMA_WDSIZE_16 | DMA_2D | DMA_DI_SEL | DMA_EN;
    PPI_CONTROL = m->frame_control;
    TIMER_ENABLE = TIMERS_ALL;
    __asm__ volatile("SSYNC;");

    /* The DMA has read the frame when it stops running (no interrupt is enabled, so DMA_DONE may stay clear). */
    const uint32_t start = jim_op1_cycles();
    while (DMA0_IRQ_STATUS & DMA_RUN) {
        if (jim_op1_cycles() - start >= 1000u * JIM_OP1_CYCLES_PER_MS) {
            return 1;
        }
    }
    return 0;
}
