/* The watchdog restart (op1_restart.h). ADSP-BF52x: WDOG_CNT loads the count while the watchdog is
 * disabled; WDOG_CTL's WDEN field other than 0xAD enables it, WDEV 00 makes its expiry a reset. */
#include "jim/platform/op1_restart.h"
#include "jim/platform/op1_cache.h"

#include <stdint.h>

#define WDOG_CTL (*(volatile uint16_t *)0xFFC00200u)
#define WDOG_CNT (*(volatile uint32_t *)0xFFC00204u)

#define WDOG_DISABLE 0x0AD0u /* WDEN 0xAD: disabled */
#define WDRO 0x8000u         /* expired: sticky, cleared by writing 1 only once disabled (HRM 12-8) */
#define WDOG_RESET_ENABLE 0x0000u /* WDEV 00 (reset), WDEN 0x00 (enabled) */
#define WDOG_NMI_ENABLE 0x0002u   /* WDEV 01 (NMI), WDEN 0x00 (enabled) */
#define WDEN_MASK 0x0FF0u
#define EVT2 (*(volatile uint32_t *)0xFFE02008u) /* the NMI's vector */

static int nmi_mode; /* the watchdog's expiry is the NMI (jim_op1_watchdog_nmi) */

/* Disable, clear WDRO (a separate write: the HRM clears it only once disabled), load the count, enable with the event.
 * With WDRO still set, an enabled watchdog counts from 0xFFFFFFFF instead (54 s at 80 MHz), and its NMI request
 * stays raised (E95's first NMI tests: the NMI re-entered at once, the core hung). */
static void arm(uint32_t count, uint16_t event)
{
    WDOG_CTL = WDOG_DISABLE;
    __asm__ volatile("SSYNC;");
    WDOG_CTL = WDOG_DISABLE | WDRO;
    __asm__ volatile("SSYNC;");
    WDOG_CNT = count;
    __asm__ volatile("SSYNC;");
    WDOG_CTL = event;
    __asm__ volatile("SSYNC;");
}
static volatile int count_only;  /* E95's test: count the NMIs, no reset */
static volatile uint32_t nmis;

/* The watchdog's reset, a few microseconds from now; the cache off first. */
static void __attribute__((noreturn)) reset_now(void)
{
    jim_op1_cache_off(); /* E95: TE-BOOT's INIT loads its code to 0xFFA10000, which must be SRAM again */
    arm(0x100u, WDOG_RESET_ENABLE); /* system clock cycles: a few microseconds */
    for (;;) {
        __asm__ volatile("IDLE;");
    }
}

/* E95: the watchdog expired (a hang): not marked clean, so the next start reports the hang (crash.c). */
static void __attribute__((nmi_handler)) watchdog_nmi(void)
{
    if (count_only && nmis < 3u) { /* E95's test: three counted, then the fourth resets as a hang's would */
        nmis = nmis + 1u;
        arm(2u * 80000000u, WDOG_NMI_ENABLE);
        return;
    }
    reset_now();
}

void jim_op1_watchdog_nmi_count_only(void)
{
    count_only = 1;
}

uint32_t jim_op1_watchdog_nmis(void)
{
    return nmis;
}

void jim_op1_watchdog_nmi(void)
{
    EVT2 = (uint32_t)watchdog_nmi;
    __asm__ volatile("SSYNC;");
    nmi_mode = 1;
    if ((WDOG_CTL & WDEN_MASK) != (WDOG_DISABLE & WDEN_MASK)) {
        jim_op1_watchdog_start(); /* counting (a RAM run's loader armed it): from now on, the NMI */
    }
}

/* E69: the crash report's "this restart is clean" mark, in images that have one (crash.c). */
void jim_crash_clean(void) __attribute__((weak));

void jim_op1_watchdog_start(void)
{
    /* As the RAM run's loader arms it (ramrun.c, E45): 8 s at the 80 MHz system clock. */
    arm(8u * 80000000u, nmi_mode ? WDOG_NMI_ENABLE : WDOG_RESET_ENABLE);
}

void jim_op1_restart(void)
{
    __asm__ volatile("CLI R0;" ::: "R0");
    if (jim_crash_clean) {
        jim_crash_clean();
    }
    reset_now();
}

