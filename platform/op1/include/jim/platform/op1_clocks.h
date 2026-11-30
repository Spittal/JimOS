/*
 * The OP-1's clocks as TE-BOOT sets them (register write trace, E21): PLL_DIV
 * 0x0005, then PLL_CTL 0x2000, then IDLE until the PLL has relocked, with only
 * the PLL's wake-up enabled: a 400 MHz core and an 80 MHz system clock.
 * INIT leaves the PLL as the boot ROM set it, so an application must do this
 * itself; every driver's timing (cycle counts, the TWI and PPI clocks) assumes
 * it. Main thread, first thing, interrupts off.
 */
#ifndef JIM_PLATFORM_OP1_CLOCKS_H
#define JIM_PLATFORM_OP1_CLOCKS_H

#include <stdint.h>

typedef struct jim_op1_clocks {
    uint16_t pll_ctl_found, pll_div_found;  /* as the boot ROM and INIT left them */
    uint16_t pll_stat;                      /* after: bit 5 (0x20) is PLL_LOCKED */
} jim_op1_clocks;

void jim_op1_clocks_as_te_boot(jim_op1_clocks *out);

#endif
