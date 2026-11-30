/* The watchdog restart (op1_restart.h). ADSP-BF52x: WDOG_CNT loads the count while the watchdog is
 * disabled; WDOG_CTL's WDEN field other than 0xAD enables it, WDEV 00 makes its expiry a reset. */
#include "jim/platform/op1_restart.h"

#include <stdint.h>

#define WDOG_CTL (*(volatile uint16_t *)0xFFC00200u)
#define WDOG_CNT (*(volatile uint32_t *)0xFFC00204u)

#define WDOG_DISABLE 0x0AD0u /* WDEN 0xAD: disabled */
#define WDOG_RESET_ENABLE 0x0000u /* WDEV 00 (reset), WDEN 0x00 (enabled) */

void jim_op1_restart(void)
{
    __asm__ volatile("CLI R0;" ::: "R0");
    WDOG_CTL = WDOG_DISABLE;
    __asm__ volatile("SSYNC;");
    WDOG_CNT = 0x100u; /* system clock cycles: a few microseconds */
    __asm__ volatile("SSYNC;");
    WDOG_CTL = WDOG_RESET_ENABLE;
    __asm__ volatile("SSYNC;");
    for (;;) {
        __asm__ volatile("IDLE;");
    }
}
