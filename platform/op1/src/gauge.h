/*
 * The battery gauge (M3.10, E66): an LTC2941 coulomb counter at 0x64 (op1hacks' board notes; E52: the stock
 * firmware reads its registers 0-3 every 8 s). Reads only: the status (register 0), the control (1: 0xE0 as the
 * stock firmware leaves it, kept by the gauge, which runs from the battery) and the 16-bit charge count (2-3,
 * big-endian), rising while charging and falling while the unit runs from the battery.
 *
 * The percentage is an ESTIMATE (E67), from constants not yet checked against the data sheet or the unit (the
 * follow-up: docs/plans/m3-hardware-baseline.md, 3.10b):
 *   - the prescaler M = 2^(control bits 5-3): 16 for the stock firmware's 0xE0;
 *   - a count is 0.085 mAh x (50 mOhm / R_sense) x M / 128, R_sense taken as 50 mOhm (the data sheet's example);
 *   - full is the count's top, 0xFFFF (the stock firmware charges up to it, then rescales: Opus's notes);
 *   - the battery holds 1,800 mAh (op1hacks).
 * The count is relative to wherever it was last set, so this can be well off.
 */
#ifndef JIM_GAUGE_H
#define JIM_GAUGE_H

#include <stdint.h>

typedef struct jim_gauge_reading {
    int ok;            /* the reads answered */
    uint8_t status;    /* register A */
    uint8_t control;   /* register B */
    uint16_t count;    /* the accumulated charge */
} jim_gauge_reading;

void jim_gauge_read(jim_gauge_reading *out);
/* The estimate for a reading (see above): 0-100. */
int jim_gauge_percent(uint8_t control, uint16_t count);
/* The last poll's estimate, or -1 before the first good read. */
int jim_gauge_last_percent(void);
/* E70: 1 if the count rose between the last two reads (the battery is taking charge), 0 if it fell or held, -1
 * before two reads. A full battery on USB holds: 0. */
int jim_gauge_charging(void);
/* E83: 1 once the gauge's VBAT alert (below 3.0 V) was set in two reads in a row while not charging; it stays 1. */
int jim_gauge_low(void);
/* Call from the main loop: reads every 8 s and logs the count and its change. */
void jim_gauge_poll(uint32_t now_ms);
/* E207: the last count read (0 before the first). */
uint32_t jim_gauge_last_count(void);

#endif
