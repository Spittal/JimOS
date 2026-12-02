/*
 * The accelerometer (M3.16, E79): I2C 0x53, ADXL345 class (inferred from its registers). Set up as the stock
 * firmware does (E52), then read every 100 ms while something asks for the readings (jim_accel_last), every 10 s
 * otherwise (E92: nothing uses them yet, and the reads block the main loop). Reads and the stock set-up's writes
 * only (twi_allowlist.def).
 */
#ifndef JIM_OP1_ACCEL_H
#define JIM_OP1_ACCEL_H

#include <stdint.h>

/* The stock set-up; 0 if every write was acknowledged. */
int jim_accel_start(void);
/* Reads every 100 ms while wanted, every 10 s otherwise; logs every 10 s. */
void jim_accel_poll(uint32_t now_ms);
/* The last reading in milli-g (x, y, z); 0 if there is none yet. Asking keeps the readings coming every 100 ms for
 * the next second. */
int jim_accel_last(int32_t out[3], uint32_t now_ms);

#endif
