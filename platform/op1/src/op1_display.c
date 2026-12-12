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

/* Memory DMA stream 0 (channels 12 and 13: destination, source; DMA base 0xFFC00C00 + 0x40 per channel, as
 * op1emu's model). Lower priority than DMA0, the PPI's video, so a copy never starves the panel (E40). Not among
 * the frame-streaming registers S8's compare holds to TE-BOOT's values. */
#define MDMA_D0(reg) (0xFFC00F00u + (reg))
#define MDMA_S0(reg) (0xFFC00F40u + (reg))
#define START_ADDR 0x04u
#define CONFIG 0x08u
#define X_COUNT 0x10u
#define X_MODIFY 0x14u
#define Y_COUNT 0x18u
#define Y_MODIFY 0x1Cu
#define IRQ_STATUS 0x28u
#define DMA_WNR 0x0002u
#define DMA_DI_EN 0x0080u
#define DMA_ERR 0x0002u
#define MDMA_BAND 32 /* rows a transfer: the largest source step, (32 - 1) rows back, fits a 16-bit modify */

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

/* One 2D transfer: screen columns x0..x1-1 (stored lines first - x, contiguous and decreasing, plus `lines` if past
 * the wrap) of screen rows y0..y0+n-1, from `src`, the source pixel for (x0, y0), rows `stride` apart. Source
 * along a column, destination along a stored line. E387: started here and waited for by copy_wait(), so the caller
 * can work meanwhile (on nothing the transfer reads or writes). */
static uint32_t copy_started;
static int copy_running;
static void copy_start(jim_rgb565 *frame, jim_op1_screen screen, const jim_rgb565 *src, int stride, int x0, int x1,
                       int y0, int n)
{
    int line = screen.first - x0;
    if (line < 0) {
        line += screen.lines;
    }
    const uint32_t dst = (uint32_t)(frame + line * screen.stride + y0);
    MMR16(MDMA_D0(IRQ_STATUS)) = DMA_DONE | DMA_ERR;
    MMR32(MDMA_S0(START_ADDR)) = (uint32_t)src;
    MMR16(MDMA_S0(X_COUNT)) = (uint16_t)n;
    MMR16(MDMA_S0(X_MODIFY)) = (uint16_t)(stride * 2);
    MMR16(MDMA_S0(Y_COUNT)) = (uint16_t)(x1 - x0);
    MMR16(MDMA_S0(Y_MODIFY)) = (uint16_t)(int16_t)(2 - (n - 1) * stride * 2);
    MMR32(MDMA_D0(START_ADDR)) = dst;
    MMR16(MDMA_D0(X_COUNT)) = (uint16_t)n;
    MMR16(MDMA_D0(X_MODIFY)) = 2;
    MMR16(MDMA_D0(Y_COUNT)) = (uint16_t)(x1 - x0);
    MMR16(MDMA_D0(Y_MODIFY)) = (uint16_t)(int16_t)(-(screen.stride * 2) - (n - 1) * 2);
    MMR16(MDMA_S0(CONFIG)) = DMA_WDSIZE_16 | DMA_2D | DMA_EN;
    MMR16(MDMA_D0(CONFIG)) = DMA_WNR | DMA_WDSIZE_16 | DMA_2D | DMA_DI_EN | DMA_EN;
    __asm__ volatile("SSYNC;");
    copy_started = jim_op1_cycles();
    copy_running = 1;
}

/* The transfer copy_start() began: waited for (10 ms at most from its start). 0, or 1 on a timeout or a DMA error;
 * 0 at once if none runs. */
static int copy_wait(void)
{
    if (!copy_running) {
        return 0;
    }
    copy_running = 0;
    const uint32_t start = copy_started;
    for (;;) {
        const uint16_t status = MMR16(MDMA_D0(IRQ_STATUS));
        if (status & DMA_ERR) {
            break;
        }
        if (status & DMA_DONE) {
            MMR16(MDMA_D0(IRQ_STATUS)) = DMA_DONE;
            MMR16(MDMA_S0(CONFIG)) = 0;
            MMR16(MDMA_D0(CONFIG)) = 0;
            return 0;
        }
        if (jim_op1_cycles() - start >= 10u * JIM_OP1_CYCLES_PER_MS) {
            break;
        }
    }
    MMR16(MDMA_S0(CONFIG)) = 0;
    MMR16(MDMA_D0(CONFIG)) = 0;
    MMR16(MDMA_D0(IRQ_STATUS)) = DMA_DONE | DMA_ERR;
    return 1;
}

int jim_op1_display_copy_start(jim_rgb565 *frame, jim_op1_screen screen, const jim_rgb565 *src, int stride, int x0,
                               int y0, int width, int height)
{
    const int wrap = screen.first + 1; /* screen columns from here on are stored past the frame's wrap */
    for (int dy = 0; dy < height; dy += MDMA_BAND) {
        const int n = height - dy < MDMA_BAND ? height - dy : MDMA_BAND;
        const jim_rgb565 *row = src + dy * stride;
        const int x1 = x0 + width;
        const int split = wrap < x0 ? x0 : wrap > x1 ? x1 : wrap;
        if (split > x0) {
            if (copy_wait()) {
                return 1;
            }
            copy_start(frame, screen, row, stride, x0, split, y0 + dy, n);
        }
        if (x1 > split) {
            if (copy_wait()) {
                return 1;
            }
            copy_start(frame, screen, row + (split - x0), stride, split, x1, y0 + dy, n);
        }
    }
    return 0;
}

int jim_op1_display_copy_finish(void)
{
    return copy_wait();
}

int jim_op1_display_copy(jim_rgb565 *frame, jim_op1_screen screen, const jim_rgb565 *src, int stride, int x0, int y0,
                         int width, int height)
{
    const int failed = jim_op1_display_copy_start(frame, screen, src, stride, x0, y0, width, height);
    return copy_wait() || failed;
}

void jim_op1_display_stop(void)
{
    /* E76: before the panel's supply goes off (standby), as the stock application stops its display DMA first:
     * the frame timers, the PPI, then the DMA, waited for until it no longer runs (at most 50 ms). */
    TIMER_DISABLE = TIMERS_ALL;
    PPI_CONTROL = (uint16_t)(PPI_CONTROL & ~0x0001u);
    DMA0_CONFIG = (uint16_t)(DMA0_CONFIG & ~DMA_EN);
    __asm__ volatile("SSYNC;");
    const uint32_t start = jim_op1_cycles();
    while ((DMA0_IRQ_STATUS & DMA_RUN) && jim_op1_cycles() - start < 50u * JIM_OP1_CYCLES_PER_MS) {
    }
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
