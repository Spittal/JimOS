/* TE-BOOT's clock set-up (op1_clocks.h; ADSP-BF52x hardware reference, PLL chapter). */
/* In L1, never in .text_sdram (op1.ld): silicon anomaly 05000475, "Possible Lockup Condition when Modifying PLL
 * from External Memory" (ADSP-BF522/524/526 anomaly list): only change PLL_CTL and PLL_DIV from on-chip memory. */
#include "jim/platform/op1_clocks.h"

#define MMR16(address) (*(volatile uint16_t *)(address))
#define MMR32(address) (*(volatile uint32_t *)(address))

#define PLL_CTL MMR16(0xFFC00000u)
#define PLL_DIV MMR16(0xFFC00004u)
#define PLL_STAT MMR16(0xFFC0000Cu)
#define SIC_IWR0 MMR32(0xFFC00124u)
#define SIC_IWR1 MMR32(0xFFC00164u)

#define TE_PLL_DIV 0x0005u /* CSEL 1, SSEL 5 */
#define TE_PLL_CTL 0x2000u /* MSEL 16 */
#define IWR0_PLL 0x00000001u

void jim_op1_clocks_as_te_boot(jim_op1_clocks *out)
{
    out->pll_ctl_found = PLL_CTL;
    out->pll_div_found = PLL_DIV;
    if (out->pll_ctl_found != TE_PLL_CTL || out->pll_div_found != TE_PLL_DIV) {
        uint32_t mask;
        __asm__ volatile("CLI %0;" : "=d"(mask));
        const uint32_t iwr0 = SIC_IWR0, iwr1 = SIC_IWR1;
        SIC_IWR1 = 0;
        SIC_IWR0 = IWR0_PLL; /* only the PLL's wake-up ends the IDLE */
        PLL_DIV = TE_PLL_DIV;
        PLL_CTL = TE_PLL_CTL;
        __asm__ volatile("SSYNC; IDLE;");
        SIC_IWR0 = iwr0;
        SIC_IWR1 = iwr1;
        __asm__ volatile("SSYNC; STI %0;" : : "d"(mask));
    }
    out->pll_stat = PLL_STAT;
}
