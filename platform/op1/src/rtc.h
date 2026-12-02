/*
 * The processor's real-time clock (M3.20, E82): reads only, for now. RTC_STAT counts days, hours, minutes and
 * seconds (bits 31-17, 16-12, 11-6, 5-0; the layout op1emu models, src/cpu/rtc.cpp); RTC_PREN bit 0 runs its 1 Hz
 * prescaler. Whether it keeps time across a power-off, and from what epoch the stock firmware counts days, is what
 * this finds out.
 */
#ifndef JIM_OP1_RTC_H
#define JIM_OP1_RTC_H

#include <stdint.h>

/* Logs the clock at start, then once a minute. */
void jim_rtc_poll(uint32_t now_ms);

#endif
