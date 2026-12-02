/*
 * The OP-1's keys and encoders (M3.4, E38/E39): expander reads through the
 * guarded driver (S4 reads, no writes: the panel script set the expanders up
 * as TE-BOOT does), decoded into jim/input.h events.
 *
 * Polled from the main loop: 0x22 (encoders, their presses, and the key
 * expanders' interrupt lines) every 4 ms, every 2 ms while an encoder turns,
 * also between the strips of a screen being drawn (jim_keys_sample); a key expander when its interrupt
 * line is low, and all of them every 100 ms. Each read is about 0.6 ms of
 * blocking I2C at 75 kHz: about 12% of the CPU, acceptable before audio;
 * M3.7 moves it to interrupts (PG0).
 */
#ifndef JIM_KEYS_H
#define JIM_KEYS_H

#include <stdint.h>

#include "jim/input.h"

typedef void (*jim_keys_sink)(const jim_input *event, uint32_t now_ms);

/* Reads every expander once: the levels now are the rest state (no events). Logs what it found. */
void jim_keys_init(void);
/* Reads the encoders if a read is due, keeping what turned for the next jim_keys_poll; sends nothing, so it may be
 * called from inside drawing (hal_op1.c, between strips). */
void jim_keys_sample(void);
/* Call every millisecond or so; sends each key and encoder event to `sink`, in order. */
void jim_keys_poll(uint32_t now_ms, jim_keys_sink sink);

/* The power switch (E73: expander 0x20's A6): 1 on, 0 off, -1 not read yet. Debounced; read every 100 ms. */
int jim_keys_power_switch(void);

#endif
