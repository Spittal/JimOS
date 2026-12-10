/*
 * The processor's real-time clock (M3.20, E82), read, and set when the owner asks (E278, SAFETY.md S11). RTC_STAT counts days, hours, minutes and
 * seconds (bits 31-17, 16-12, 11-6, 5-0; the layout op1emu models, src/cpu/rtc.cpp); RTC_PREN bit 0 runs its 1 Hz
 * prescaler. Whether it keeps time across a power-off, and from what epoch the stock firmware counts days, is what
 * this finds out.
 */
#ifndef JIM_OP1_RTC_H
#define JIM_OP1_RTC_H

#include <stdint.h>

#include "jim/hal.h"

/* The clock as a date and a time of day (E84's epoch: RTC_STAT's days count from 2010-01-01), read only: 0. One
 * 32-bit read, which is always coherent (HRM rev 1.2 ch. 14, "Setting Time of Day", p14-13).
 * `set`: whether the clock looks as if it was set at some time. The platform can't know: RTC_STAT and RTC_PREN are
 * undefined when the clock's supply first comes up (HRM rev 1.2 Figure 14-4, p14-20, and p14-7), and nothing records a
 * setting. So: its prescaler runs (RTC_PREN bit 0) and its date is from 2011 to 2099. A set clock may still be wrong
 * (E82: this project's unit read a date years off). */
int jim_rtc_read(jim_hal_datetime *out);
/* E278: jim_hal_clock_set's (jim/hal.h): the clock set to `to`, over later passes of jim_rtc_poll; null: how the last
 * set went. The only writes to the clock (rtc.c; SAFETY.md S11). */
int jim_rtc_set(const jim_hal_datetime *to);
/* Every main-loop pass: a set in flight carried on; the clock logged at start, after a set, then once a minute. */
void jim_rtc_poll(uint32_t now_ms);

#endif
