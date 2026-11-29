/*
 * PPI frames, configured as TE-BOOT configures them for each panel (display
 * traces, docs/hardware/display.md):
 *
 *   default 400x200: PPI_CONTROL 0x380F (enabled, output, transfer type 3,
 *     16-bit data), PPI_COUNT 199 (200 pixels a line), PPI_FRAME 400 lines.
 *   variant A 320x156: PPI_CONTROL 0x008F (enabled, output, transfer type 3,
 *     8-bit data, packing: each 16-bit word leaves as two bytes), PPI_COUNT
 *     311 (312 bytes, 156 pixels a line), PPI_FRAME 320 lines.
 *
 * DMA channel 0 (the PPI's by default) reads the frame as a 2D transfer of
 * 16-bit words, one frame per call, as TE-BOOT sends one frame at a time.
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

#define DMA_EN 0x0001u
#define DMA_WDSIZE_16 0x0004u
#define DMA_2D 0x0010u
#define DMA_DONE 0x0001u
#define DMA_ERR 0x0002u
#define DMA_RUN 0x0008u

/* PPI. */
#define PPI_CONTROL MMR16(0xFFC01000u)
#define PPI_COUNT MMR16(0xFFC01008u)
#define PPI_DELAY MMR16(0xFFC0100Cu)
#define PPI_FRAME MMR16(0xFFC01010u)

#define PPI_ENABLE 0x0001u
#define PPI_CONTROL_DEFAULT 0x380Fu /* TE-BOOT's values, enable bit included */
#define PPI_CONTROL_A 0x008Fu

jim_op1_screen jim_op1_display_screen(char script)
{
    jim_op1_screen screen = { 0, 0, script };
    if (script == 'D') {
        screen.width = 400;
        screen.height = 200;
    } else if (script == 'A') {
        screen.width = 320;
        screen.height = 156;
    }
    return screen;
}

int jim_op1_display_show(const jim_rgb565 *frame, jim_op1_screen screen)
{
    const int packed = screen.script == 'A';
    const uint16_t control = packed ? PPI_CONTROL_A : PPI_CONTROL_DEFAULT;
    if (screen.width <= 0 || screen.height <= 0) {
        return 1;
    }
    PPI_CONTROL = control & ~PPI_ENABLE;
    DMA0_CONFIG = 0;
    DMA0_IRQ_STATUS = DMA_DONE | DMA_ERR;
    __asm__ volatile("SSYNC;");

    jim_op1_panel_frame_start();

    DMA0_START_ADDR = (uint32_t)frame;
    DMA0_X_COUNT = (uint16_t)screen.height;  /* pixels a line */
    DMA0_X_MODIFY = sizeof(jim_rgb565);
    DMA0_Y_COUNT = (uint16_t)screen.width;   /* lines a frame */
    DMA0_Y_MODIFY = sizeof(jim_rgb565);
    DMA0_CONFIG = DMA_EN | DMA_WDSIZE_16 | DMA_2D;

    PPI_COUNT = (uint16_t)((packed ? 2 : 1) * screen.height - 1);
    PPI_DELAY = 0;
    PPI_FRAME = (uint16_t)screen.width;
    __asm__ volatile("SSYNC;");
    PPI_CONTROL = control;
    __asm__ volatile("SSYNC;");

    const uint32_t start = jim_op1_cycles();
    while (DMA0_IRQ_STATUS & DMA_RUN || !(DMA0_IRQ_STATUS & DMA_DONE)) {
        if (jim_op1_cycles() - start >= 1000u * JIM_OP1_CYCLES_PER_MS) {
            PPI_CONTROL = control & ~PPI_ENABLE;
            DMA0_CONFIG = 0;
            return 1;
        }
    }
    /* The PPI's FIFO still holds a few words after the DMA's last: 1 ms lets them out (the PPI clock is not measured). */
    jim_op1_wait_cycles(JIM_OP1_CYCLES_PER_MS);
    PPI_CONTROL = control & ~PPI_ENABLE;
    DMA0_CONFIG = 0;
    DMA0_IRQ_STATUS = DMA_DONE;
    __asm__ volatile("SSYNC;");
    return 0;
}
