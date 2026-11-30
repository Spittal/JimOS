/*
 * The guarded I2C driver (SAFETY.md, rule S4): the only code that touches the
 * TWI controller. It writes a (device, register, value) only if that exact
 * triple is in platform/op1/twi_allowlist.def, reads only what
 * platform/op1/twi_reads.def lists, and refuses (and counts) anything else. Polled, one write at a time; main thread only.
 */
#ifndef JIM_PLATFORM_OP1_TWI_H
#define JIM_PLATFORM_OP1_TWI_H

#include <stdint.h>

typedef enum jim_twi_status {
    JIM_TWI_OK = 0,
    JIM_TWI_REFUSED, /* not in the allowlist: nothing was sent */
    JIM_TWI_NACK,    /* the device did not acknowledge */
    JIM_TWI_TIMEOUT, /* the transfer did not finish in time */
} jim_twi_status;

/* One register write: device address (7-bit), register, value. */
jim_twi_status jim_op1_twi_write(uint8_t device, uint8_t reg, uint8_t value);

/* A read of `bytes` (1 or 2) bytes from `reg`, only if (device, reg, bytes) is in twi_reads.def; anything
 * else is refused (and counted) with nothing sent. On the expanders, two bytes read an A/B register pair. */
jim_twi_status jim_op1_twi_read(uint8_t device, uint8_t reg, uint8_t *out, unsigned bytes);

/* Writes and reads refused since start (each one a bug to fix, never to allow away). */
uint32_t jim_op1_twi_refused(void);

/*
 * The board check TE-BOOT and INIT make (E24, E25): the embedded codec's
 * register 0 (device 0x1A), read as they read it. A BF524C's answers its reset
 * value (0x0097 as two bytes). Nonzero means a Samsung-panel board.
 */
jim_twi_status jim_op1_twi_read_codec(uint16_t *value);

#endif
