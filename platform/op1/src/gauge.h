/*
 * The battery gauge (M3.10, E66): an LTC2941 coulomb counter at 0x64 (op1hacks' board notes; E52: the stock
 * firmware reads its registers 0-3 every 8 s). Read: the status (register 0), the control (1: 0xF0, the
 * prescaler 64, E482; kept by the gauge, which runs from the battery) and the 16-bit charge count (2-3,
 * big-endian), rising while charging and falling while the unit runs from the battery.
 *
 * The percentage is measured (E482): the count at full and the counts from empty to full, from one whole charge on
 * the test unit. The mAh are those counts taken as the rated 1,800 mAh (the sense resistor isn't known).
 * The count is relative to where the gauge last started: it runs from the battery, and one drained flat starts it again
 * at 0x7FFF. So when a charge ends, jim_gauge_poll sets the count to the full mark (E482, the owner's approval).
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

/* E483: the charge now, the capacity (both estimates, as the percent) and the current over about the last minute (into
 * the battery; negative out of it). 0, or -1 before the first read. */
int jim_gauge_charge(int32_t *charge_mah, int32_t *capacity_mah, int32_t *current_ma);

#endif
