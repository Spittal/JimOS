/*
 * Raw key scanning for mapping the OP-1's keys (M3.4, E38): the expanders'
 * GPIO pins as they change, logged ("keys: 0x22 A3 0"), so that pressing
 * each key once tells which pin it is. Not yet a key driver: no events.
 */
#ifndef JIM_KEYS_SCAN_H
#define JIM_KEYS_SCAN_H

#include <stdint.h>

/* A first read of every expander, logged. Writes nothing: the panel script set the expanders up as TE-BOOT. */
void jim_keys_scan_init(void);
/* Reads every expander's GPIO pair once and logs each pin that changed. A few ms of I2C; call every 10 ms. */
void jim_keys_scan(void);

#endif
