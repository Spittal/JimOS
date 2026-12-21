/* The FM receiver, an Si4704 at 0x11 (E208-E210, E213): a service the main loop steps, through SAFETY.md S4's listed
 * commands only. Main loop only. */
#ifndef JIM_OP1_RADIO_H
#define JIM_OP1_RADIO_H

#include <stdint.h>

/* On (powered up, configured, tuned to the last frequency) or off (POWER_DOWN). */
void jim_op1_radio_power(int on);
/* A tune (6400..10800, 10 kHz units) or a seek (up or down), sent at the next step it can be. 0, or -1 out of range. */
int jim_op1_radio_tune(uint16_t freq);
int jim_op1_radio_seek(int up);
/* Issue #66: the FM de-emphasis, 50 or 75 us (75 until asked): sent at the next step it can be if powered, and at
 * every power-up. 0, or -1 for anything else. */
int jim_op1_radio_deemphasis(unsigned us);
/* The frequency (10 kHz), RSSI (dBuV), SNR (dB) and busy (powering, tuning or seeking). 0, or -1 if it failed. */
int jim_op1_radio_status(uint16_t *freq, uint8_t *rssi, uint8_t *snr, uint8_t *busy);
/* A step. */
void jim_op1_radio_poll(uint32_t now_ms);

#endif
