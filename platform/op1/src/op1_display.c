/*
 * PPI frame streaming, configured as TE-BOOT configures it (trace in
 * docs/hardware/display.md): PPI_CONTROL 0x380F (enabled, output, transfer
 * type 3, 16-bit data), PPI_COUNT 199 (200 pixels a line), PPI_FRAME 400
 * lines. DMA channel 0 (the PPI's by default) reads the frame as a 2D
 * transfer of 400 rows of 200 16-bit words, in autobuffer mode so the frame
 * repeats without the CPU. Emulator only: see op1_display.h.
 */
#include "jim/platform/op1_display.h"

#define MMR16(address) (*(volatile uint16_t *)(address))
#define MMR32(address) (*(volatile uint32_t *)(address))

/* DMA channel 0 (ADSP-BF52x hardware reference, DMA chapter). */
#define DMA0_START_ADDR MMR32(0xFFC00C04u)
#define DMA0_CONFIG MMR16(0xFFC00C08u)
#define DMA0_X_COUNT MMR16(0xFFC00C10u)
#define DMA0_X_MODIFY MMR16(0xFFC00C14u)
#define DMA0_Y_COUNT MMR16(0xFFC00C18u)
#define DMA0_Y_MODIFY MMR16(0xFFC00C1Cu)

#define DMA_EN 0x0001u
#define DMA_WDSIZE_16 0x0004u
#define DMA_2D 0x0010u
#define DMA_FLOW_AUTOBUFFER 0x1000u

/* PPI. */
#define PPI_CONTROL MMR16(0xFFC01000u)
#define PPI_COUNT MMR16(0xFFC01008u)
#define PPI_DELAY MMR16(0xFFC0100Cu)
#define PPI_FRAME MMR16(0xFFC01010u)

#define PPI_TE_BOOT_CONTROL 0x380Fu /* TE-BOOT's value, enable bit included */
#define PPI_ENABLE 0x0001u

void jim_op1_display_start(const jim_rgb565 *frame)
{
    PPI_CONTROL = PPI_TE_BOOT_CONTROL & ~PPI_ENABLE;
    DMA0_CONFIG = 0;
    __asm__ volatile("SSYNC;");

    DMA0_START_ADDR = (uint32_t)frame;
    DMA0_X_COUNT = JIM_OP1_DISPLAY_HEIGHT;      /* pixels a line */
    DMA0_X_MODIFY = sizeof(jim_rgb565);
    DMA0_Y_COUNT = JIM_OP1_DISPLAY_WIDTH;       /* lines a frame */
    DMA0_Y_MODIFY = sizeof(jim_rgb565);
    DMA0_CONFIG = DMA_EN | DMA_WDSIZE_16 | DMA_2D | DMA_FLOW_AUTOBUFFER;

    PPI_COUNT = JIM_OP1_DISPLAY_HEIGHT - 1;
    PPI_DELAY = 0;
    PPI_FRAME = JIM_OP1_DISPLAY_WIDTH;
    __asm__ volatile("SSYNC;");
    PPI_CONTROL = PPI_TE_BOOT_CONTROL;
    __asm__ volatile("SSYNC;");
}
