/*
 * The battery gauge (M3.10, E66): an LTC2941 coulomb counter at 0x64 (op1hacks' board notes; E52: the stock
 * firmware reads its registers 0-3 every 8 s). Reads only: the status (register 0), the control (1: 0xE0 as the
 * stock firmware leaves it, kept by the gauge, which runs from the battery) and the 16-bit charge count (2-3,
 * big-endian), rising while charging and falling while the unit runs from the battery. No percentage yet: the count
 * is relative to whatever it was last set to, and the stock firmware's full mark lives in its own memory, not in
 * the gauge (E66).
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
/* Call from the main loop: reads every 8 s and logs the count and its change. */
void jim_gauge_poll(uint32_t now_ms);

#endif
