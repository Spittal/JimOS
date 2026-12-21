/*
 * The OP-1's keys and encoders (M3.4, E38/E39): expander reads through the
 * guarded driver (S4 reads, no writes: the panel script set the expanders up
 * as TE-BOOT does), decoded into jim/input.h events.
 *
 * Polled from the main loop: 0x22 (encoders, their presses, and the key
 * expanders' interrupt lines) every 4 ms, every 2 ms while an encoder turns,
 * and between the strips of a screen being drawn (jim_keys_sample, E91). A
 * key expander is read when its interrupt line is low, and each of them (and
 * the power switch's expander) once every 100 ms, one read at a time (E92).
 * Each read is 0.6-0.75 ms of I2C at 75 kHz. 0x22's is split-phase (M3.7,
 * E181): started here, run by the TWI's interrupt, taken at the next call, so
 * neither the main loop nor drawing waits for it. The key expanders' reads
 * still block, on the main loop only (audio is in its interrupt).
 */
#ifndef JIM_KEYS_H
#define JIM_KEYS_H

#include <stdint.h>

#include "jim/input.h"

typedef void (*jim_keys_sink)(const jim_input *event, uint32_t now_ms);

/* Reads every expander once: the levels now are the rest state (no events). Logs what it found. */
void jim_keys_init(void);
/* Takes the encoders' read if it has finished, keeping what turned for the next jim_keys_poll, and starts the next if
 * one is due; never waits, sends nothing, so it may be called from inside drawing (hal_op1.c, between strips). */
void jim_keys_sample(void);
/* Call every millisecond or so; sends each key and encoder event to `sink`, in order. */
void jim_keys_poll(uint32_t now_ms, jim_keys_sink sink);

/* The power switch (E73: expander 0x20's A6): 1 on, 0 off, -1 not read yet. Debounced; read every 100 ms. */
int jim_keys_power_switch(void);
/* E198: the jacks holding a cable (JIM_JACK_IN | JIM_JACK_OUT, jim/hal.h), or -1 before the first read. */
int jim_keys_jacks(void);

/* E190: a turn from elsewhere (os_main.c: one sent over USB, E61) in the log's turn lines, as the encoders' own. */
void jim_keys_note_turn(unsigned encoder, int detents);
/* The turns not yet in the log, logged now: before a key's line, so the log keeps their order (issue #106). */
void jim_keys_log_turns(uint32_t now_ms);

#endif
