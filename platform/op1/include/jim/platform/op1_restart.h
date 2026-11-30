/*
 * Restarting the processor (E34): the watchdog, set to expire at once with
 * its reset event. A watchdog reset resets the core and the system; the boot
 * ROM then boots as at power-on (SYSCR's boot code 0, as INIT leaves it), so
 * TE-BOOT's INIT runs again and, with COM held, opens TE-BOOT's menu.
 */
#ifndef JIM_PLATFORM_OP1_RESTART_H
#define JIM_PLATFORM_OP1_RESTART_H

void jim_op1_restart(void) __attribute__((noreturn));

#endif
