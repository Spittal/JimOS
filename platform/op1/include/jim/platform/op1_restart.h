/*
 * Restarting the processor (E34): the watchdog, set to expire at once with
 * its reset event. A watchdog reset resets the core and the system; the boot
 * ROM then boots as at power-on (SYSCR's boot code 0, as INIT leaves it), so
 * TE-BOOT's INIT runs again and, with COM held, opens TE-BOOT's menu.
 */
#ifndef JIM_PLATFORM_OP1_RESTART_H
#define JIM_PLATFORM_OP1_RESTART_H

#include <stdint.h>

void jim_op1_restart(void) __attribute__((noreturn));
/* E69: the watchdog as the RAM run's loader arms it (8 s), for the installed image: a hang restarts the unit
 * through TE-BOOT. Fed by jim_op1_ramrun_feed. Its expiry is a reset, or once jim_op1_watchdog_nmi has run, an NMI
 * that turns the instruction cache off and then resets. */
void jim_op1_watchdog_start(void);
/* E95: from now on the watchdog's expiry is a non-maskable interrupt whose handler (in L1) turns the instruction cache
 * off, then restarts through the watchdog's reset, as jim_op1_restart does. A reset that finds the cache on doesn't
 * come back (the unit stays black until power is removed): call this before jim_op1_cache_on. A watchdog already
 * counting (a RAM run's loader's) is re-armed for 8 s with the NMI. */
void jim_op1_watchdog_nmi(void);
/* E95, for jimos-os-nmitest only: from now on the watchdog's first three NMIs are counted and the watchdog re-armed
 * for 2 s (NMI again); the fourth restarts the unit as a hang's would. jim_op1_watchdog_nmis says how many came. */
void jim_op1_watchdog_nmi_count_only(void);
uint32_t jim_op1_watchdog_nmis(void);

#endif
