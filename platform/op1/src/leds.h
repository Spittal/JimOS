/*
 * The LED strip (M3.18, E85): five LEDs on expander 0x27's GP0 (bottom) to GP4, lit by making the pin an output
 * (IODIR 0); the values are the stock firmware's, seen on the bus (E52, E84). For now a VU meter of the digital mix
 * in dBFS (the owner's call, 2026-12-01: not the stock firmware's linear scale, nor the speaker's level). In standby and under the
 * screensaver, plugged in: the battery (jim_os_charge_leds, E483).
 */
#ifndef JIM_OP1_LEDS_H
#define JIM_OP1_LEDS_H

#include <stdint.h>

/* Every 30 ms: the mix's loudest sample since the last tick (Q15 magnitude, before the volume: dBFS) as LEDs, one
 * each at -40, -30, -20, -12 and -6 dBFS. */
void jim_leds_vu(uint32_t now_ms, uint32_t peak_q15);
/* `lit` of them (0-5), from the bottom: the battery's (E483). Written only on a change, as the meter. */
void jim_leds_show(int lit);
/* All off (standby); stays off until jim_leds_vu is called again. */
void jim_leds_off(void);

#endif
