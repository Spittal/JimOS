/*
 * The big memory modules may ask for (jim/module.h's bulk_size; tape.md T1): 31 MB of SDRAM at 0x00100000, below
 * every other area the images use (op1.ld), cleared by memory DMA. The core may not clear it itself: tens of MB of
 * its own uncached SDRAM writes would starve the panel's video (E40, E63); memory DMA yields to the video (E41).
 */
#include "bulk.h"

#include "jim/platform/op1_cycles.h"

#define MMR16(address) (*(volatile uint16_t *)(address))
#define MMR32(address) (*(volatile uint32_t *)(address))
#define MDMA_D0(reg) (0xFFC00F00u + (reg)) /* memory DMA stream 0, as op1_display.c: used one at a time */
#define MDMA_S0(reg) (0xFFC00F40u + (reg))
#define START_ADDR 0x04u
#define CONFIG 0x08u
#define X_COUNT 0x10u
#define X_MODIFY 0x14u
#define Y_COUNT 0x18u
#define Y_MODIFY 0x1Cu
#define IRQ_STATUS 0x28u
#define DMA_EN 0x0001u
#define DMA_WNR 0x0002u
#define DMA_WDSIZE_32 0x0008u
#define DMA_2D 0x0010u
#define DMA_DI_EN 0x0080u
#define DMA_DONE 0x0001u
#define DMA_ERR 0x0002u

#define ROW 0x4000u /* words a row: 64 KB */

uint8_t jim_op1_bulk[JIM_OP1_BULK_BYTES] __attribute__((section(".bulk"), aligned(32)));

int jim_op1_bulk_zero(void)
{
    static const uint32_t zero = 0; /* the source: one word, read again and again */
    MMR16(MDMA_S0(CONFIG)) = 0;
    MMR16(MDMA_D0(CONFIG)) = 0;
    MMR16(MDMA_D0(IRQ_STATUS)) = DMA_DONE | DMA_ERR;
    MMR32(MDMA_S0(START_ADDR)) = (uint32_t)&zero;
    MMR16(MDMA_S0(X_COUNT)) = (uint16_t)ROW;
    MMR16(MDMA_S0(X_MODIFY)) = 0;
    MMR16(MDMA_S0(Y_COUNT)) = (uint16_t)(JIM_OP1_BULK_BYTES / (ROW * 4u));
    MMR16(MDMA_S0(Y_MODIFY)) = 0;
    MMR32(MDMA_D0(START_ADDR)) = (uint32_t)jim_op1_bulk;
    MMR16(MDMA_D0(X_COUNT)) = (uint16_t)ROW;
    MMR16(MDMA_D0(X_MODIFY)) = 4;
    MMR16(MDMA_D0(Y_COUNT)) = (uint16_t)(JIM_OP1_BULK_BYTES / (ROW * 4u));
    MMR16(MDMA_D0(Y_MODIFY)) = 4;
    MMR16(MDMA_S0(CONFIG)) = DMA_WDSIZE_32 | DMA_2D | DMA_EN;
    MMR16(MDMA_D0(CONFIG)) = DMA_WNR | DMA_WDSIZE_32 | DMA_2D | DMA_DI_EN | DMA_EN;
    __asm__ volatile("SSYNC;");
    const uint32_t start = jim_op1_cycles();
    int status = 1;
    for (;;) {
        const uint16_t s = MMR16(MDMA_D0(IRQ_STATUS));
        if (s & DMA_DONE) {
            status = 0;
            break;
        }
        if ((s & DMA_ERR) || jim_op1_cycles() - start >= 3000u * JIM_OP1_CYCLES_PER_MS) {
            break;
        }
    }
    MMR16(MDMA_D0(IRQ_STATUS)) = DMA_DONE | DMA_ERR;
    MMR16(MDMA_S0(CONFIG)) = 0;
    MMR16(MDMA_D0(CONFIG)) = 0;
    return status;
}
