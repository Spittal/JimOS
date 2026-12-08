/*
 * The big memory modules may ask for (jim/module.h's bulk_size; tape.md T1): 31 MB of SDRAM at 0x00100000, below
 * every other area the images use (op1.ld), cleared by memory DMA. The core may not clear it itself: tens of MB of
 * its own uncached SDRAM writes would starve the panel's video (E40, E63); memory DMA yields to the video (E41).
 */
#include "jim/platform/op1_cache.h"
#include "bulk.h"

#include "jim/platform/op1_cycles.h"

#define MMR16(address) (*(volatile uint16_t *)(address))
#define MMR32(address) (*(volatile uint32_t *)(address))
#define MDMA_D0(reg) (0xFFC00F00u + (reg)) /* memory DMA stream 0, as op1_display.c: used one at a time */
#define MDMA_S0(reg) (0xFFC00F40u + (reg))
#define MDMA_D1(reg) (0xFFC00F80u + (reg)) /* memory DMA stream 1 (HRM rev 1.2, the MMR list: MDMA_D1_, MDMA_S1_) */
#define MDMA_S1(reg) (0xFFC00FC0u + (reg))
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

#define EBIU_AMGCTL MMR16(0xFFC00A00u) /* HRM rev 1.2 p7-20 (fig. 7-6): reset 0x00F2 */
#define CDPRIO 0x0100u               /* bit 8: DMA before the core, for the AMC and the SDC (p7-18, p7-43, p2-12) */

#define ROW 0x4000u /* words a row: 64 KB */

uint8_t jim_op1_bulk[JIM_OP1_BULK_BYTES] __attribute__((section(".bulk"), aligned(32)));

/* Zeroes `bytes` (a multiple of 4) at `p` (aligned to 4) by memory DMA, rows of up to 64 KB (2D when longer); 0 when
 * done, nonzero on an error or after 3 s. The source is one zero word, read again and again. */
int jim_op1_mdma_zero(void *p, uint32_t bytes)
{
    /* E152: in L1 (.bss, bank A: zeroed at start), not .rodata, which op1.ld puts in SDRAM for this file: there every
     * word written was a word read from SDRAM too, the bus turning round between them (a 31 MB clear 1.12 s). */
    static uint32_t zero;
    uint32_t words = bytes / 4u, row = words, rows = 1u;
    if (words > 0xFFFFu) { /* 2D: rows of ROW words; what's left over is done as a second, 1D pass */
        row = ROW;
        rows = words / ROW;
    }
    if (!words) {
        return 0;
    }
    jim_op1_dcache_before_dma(p, bytes); /* E171: no write-back line lands over the zeros */
    MMR16(MDMA_S0(CONFIG)) = 0;
    MMR16(MDMA_D0(CONFIG)) = 0;
    MMR16(MDMA_D0(IRQ_STATUS)) = DMA_DONE | DMA_ERR;
    MMR32(MDMA_S0(START_ADDR)) = (uint32_t)&zero;
    MMR16(MDMA_S0(X_COUNT)) = (uint16_t)row;
    MMR16(MDMA_S0(X_MODIFY)) = 0;
    MMR16(MDMA_S0(Y_COUNT)) = (uint16_t)rows;
    MMR16(MDMA_S0(Y_MODIFY)) = 0;
    MMR32(MDMA_D0(START_ADDR)) = (uint32_t)p;
    MMR16(MDMA_D0(X_COUNT)) = (uint16_t)row;
    MMR16(MDMA_D0(X_MODIFY)) = 4;
    MMR16(MDMA_D0(Y_COUNT)) = (uint16_t)rows;
    MMR16(MDMA_D0(Y_MODIFY)) = 4;
    const uint16_t twod = rows > 1u ? DMA_2D : 0u;
    MMR16(MDMA_S0(CONFIG)) = DMA_WDSIZE_32 | twod | DMA_EN;
    MMR16(MDMA_D0(CONFIG)) = DMA_WNR | DMA_WDSIZE_32 | twod | DMA_DI_EN | DMA_EN;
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
    jim_op1_dcache_invalidate(p, row * rows * 4u); /* E156: the core reads the zeros the DMA wrote, not its copies */
    const uint32_t done = row * rows * 4u;
    return status ? status : done < bytes ? jim_op1_mdma_zero((uint8_t *)p + done, bytes - done) : 0;
}

int jim_op1_mdma_gather(void *dst, const void *src, uint16_t row_words, uint16_t rows, int16_t row_modify)
{
    const uint32_t bytes = (uint32_t)row_words * rows * 4u;
    if (!bytes) {
        return 0;
    }
    jim_op1_dcache_before_dma(dst, bytes); /* E171: no write-back line lands over what the DMA writes */
    MMR16(MDMA_S0(CONFIG)) = 0;
    MMR16(MDMA_D0(CONFIG)) = 0;
    MMR16(MDMA_D0(IRQ_STATUS)) = DMA_DONE | DMA_ERR;
    MMR32(MDMA_S0(START_ADDR)) = (uint32_t)src;
    MMR16(MDMA_S0(X_COUNT)) = row_words;
    MMR16(MDMA_S0(X_MODIFY)) = 4;
    MMR16(MDMA_S0(Y_COUNT)) = rows;
    MMR16(MDMA_S0(Y_MODIFY)) = (uint16_t)row_modify; /* signed: rows may go down through memory (HRM p6-80) */
    MMR32(MDMA_D0(START_ADDR)) = (uint32_t)dst;
    MMR16(MDMA_D0(X_COUNT)) = row_words;
    MMR16(MDMA_D0(X_MODIFY)) = 4;
    MMR16(MDMA_D0(Y_COUNT)) = rows;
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
        if ((s & DMA_ERR) || jim_op1_cycles() - start >= 100u * JIM_OP1_CYCLES_PER_MS) {
            break;
        }
    }
    MMR16(MDMA_D0(IRQ_STATUS)) = DMA_DONE | DMA_ERR;
    MMR16(MDMA_S0(CONFIG)) = 0;
    MMR16(MDMA_D0(CONFIG)) = 0;
    jim_op1_dcache_invalidate(dst, bytes); /* the core reads what the DMA wrote, not its copies */
    return status;
}

static volatile int mdma1_running;

void jim_op1_mdma1_gather_start(void *dst, const void *src, uint16_t row_words, uint16_t rows, int16_t row_modify)
{
    MMR16(MDMA_S1(CONFIG)) = 0;
    MMR16(MDMA_D1(CONFIG)) = 0;
    MMR16(MDMA_D1(IRQ_STATUS)) = DMA_DONE | DMA_ERR;
    MMR32(MDMA_S1(START_ADDR)) = (uint32_t)src;
    MMR16(MDMA_S1(X_COUNT)) = row_words;
    MMR16(MDMA_S1(X_MODIFY)) = 4;
    MMR16(MDMA_S1(Y_COUNT)) = rows;
    MMR16(MDMA_S1(Y_MODIFY)) = (uint16_t)row_modify;
    MMR32(MDMA_D1(START_ADDR)) = (uint32_t)dst;
    MMR16(MDMA_D1(X_COUNT)) = row_words;
    MMR16(MDMA_D1(X_MODIFY)) = 4;
    MMR16(MDMA_D1(Y_COUNT)) = rows;
    MMR16(MDMA_D1(Y_MODIFY)) = 4;
    MMR16(MDMA_S1(CONFIG)) = DMA_WDSIZE_32 | DMA_2D | DMA_EN;
    MMR16(MDMA_D1(CONFIG)) = DMA_WNR | DMA_WDSIZE_32 | DMA_2D | DMA_DI_EN | DMA_EN;
    __asm__ volatile("SSYNC;");
    mdma1_running = 1;
}

int jim_op1_mdma1_poll(void)
{
    if (!mdma1_running) {
        return 0;
    }
    const uint16_t s = MMR16(MDMA_D1(IRQ_STATUS));
    if (s & DMA_ERR) {
        jim_op1_mdma1_stop();
        return -1;
    }
    if (!(s & DMA_DONE)) {
        return 1;
    }
    MMR16(MDMA_D1(IRQ_STATUS)) = DMA_DONE | DMA_ERR;
    MMR16(MDMA_S1(CONFIG)) = 0;
    MMR16(MDMA_D1(CONFIG)) = 0;
    mdma1_running = 0;
    return 0;
}

void jim_op1_mdma1_stop(void)
{
    MMR16(MDMA_S1(CONFIG)) = 0; /* DMAEN cleared: the channel stops, what its FIFO held lost (HRM p6-27) */
    MMR16(MDMA_D1(CONFIG)) = 0;
    MMR16(MDMA_D1(IRQ_STATUS)) = DMA_DONE | DMA_ERR;
    __asm__ volatile("SSYNC;");
    mdma1_running = 0;
}

int jim_op1_bulk_zero(void)
{
    return jim_op1_mdma_zero(jim_op1_bulk, JIM_OP1_BULK_BYTES);
}

void jim_op1_sdram_dma_first(void)
{
    /* HRM rev 1.2 p2-8: by default the core's external accesses come before DMA's unless a DMA is "urgent", and the
     * PPI's DMA only becomes urgent once its FIFO is already empty: too late for a panel that must be fed every
     * pixel clock (E40's underruns). With CDPRIO (p7-43) every DMA request, the memory DMAs included, is served
     * before the core's; the core waits only while a DMA is moving data. Only this bit changes (read-modify-write);
     * the asynchronous banks' enables and CLKOUT keep TE-BOOT's values. A reset puts it back to 0x00F2. */
    EBIU_AMGCTL = (uint16_t)(EBIU_AMGCTL | CDPRIO);
    __asm__ volatile("SSYNC;");
}

void jim_op1_sdram_core_first(void)
{
    EBIU_AMGCTL = (uint16_t)(EBIU_AMGCTL & ~CDPRIO);
    __asm__ volatile("SSYNC;");
}

uint16_t jim_op1_sdram_amgctl(void)
{
    return EBIU_AMGCTL;
}
