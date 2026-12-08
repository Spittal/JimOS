/*
 * The guarded I2C driver (SAFETY.md, rule S4): the only code that touches the
 * TWI controller. It writes a (device, register, value) only if that exact
 * triple is in platform/op1/twi_allowlist.def, reads only what
 * platform/op1/twi_reads.def lists, and refuses (and counts) anything else. One transfer at a time, from the main
 * thread only: polled, or a read split-phase, finished by the TWI's interrupt (M3.7, E181).
 */
#ifndef JIM_PLATFORM_OP1_TWI_H
#define JIM_PLATFORM_OP1_TWI_H

#include <stdint.h>

typedef enum jim_twi_status {
    JIM_TWI_OK = 0,
    JIM_TWI_REFUSED, /* not in the allowlist: nothing was sent */
    JIM_TWI_NACK,    /* the device did not acknowledge */
    JIM_TWI_TIMEOUT, /* the transfer did not finish in time */
    JIM_TWI_BUSY,    /* a split-phase read: still running (or, to start one, one not yet taken) */
    JIM_TWI_IDLE,    /* a split-phase read: none started */
} jim_twi_status;

/* One register write: device address (7-bit), register, value. */
jim_twi_status jim_op1_twi_write(uint8_t device, uint8_t reg, uint8_t value);

/* A read of `bytes` (1 or 2) bytes from `reg`, only if (device, reg, bytes) is in twi_reads.def; anything
 * else is refused (and counted) with nothing sent. On the expanders, two bytes read an A/B register pair. */
jim_twi_status jim_op1_twi_read(uint8_t device, uint8_t reg, uint8_t *out, unsigned bytes);
/* SAFETY.md S4's status read (E208, E210): the address and `bytes` (1-16) read, no register byte; listed devices only. */
jim_twi_status jim_op1_twi_status_read(uint8_t device, uint8_t *out, unsigned bytes);
/* SAFETY.md S4's commands (E210): `data` sent whole, only a listed byte string exactly. */
jim_twi_status jim_op1_twi_command(uint8_t device, const uint8_t *data, unsigned length);

/* M3.7 (E181): the same read, split-phase: started here, returning at once (JIM_TWI_BUSY if one is still running or
 * not taken), its second transfer and its end run by the TWI's interrupt (IVG13, below the audio). Not the gauge
 * (0x64), whose repeated start stays blocking. Any blocking call first lets a running one finish. */
jim_twi_status jim_op1_twi_read_start(uint8_t device, uint8_t reg, unsigned bytes);
/* Its result, once: JIM_TWI_BUSY while it runs (given up as a timeout after the blocking read's two phases' time),
 * JIM_TWI_IDLE if none was started; else its status, and with JIM_TWI_OK its bytes in `out`. */
jim_twi_status jim_op1_twi_read_result(uint8_t *out);

/* Writes and reads refused since start (each one a bug to fix, never to allow away). */
uint32_t jim_op1_twi_refused(void);

/* E153: TE-BOOT's bus clear, as it does at every start (op1emu's trace): the controller enabled, 33 clock pulses by
 * SCLOVR, then a stop made by hand (SDAOVR, released with the clock high). A device left in the middle of a byte by a
 * reset (it has its own supply: the processor's reset doesn't reach it) holds SDA low and every transfer times out;
 * the pulses let it finish and the stop ends its transfer. No device is addressed and nothing is written to one. */
void jim_op1_twi_bus_clear(void);
/* E153: TWI_MASTER_STAT as the last failed transfer left it (before it was cleared): BUSBUSY 0x0100, SCLSEN 0x0080,
 * SDASEN 0x0040, BUFWRERR 0x0020, BUFRDERR 0x0010, DNAK 0x0008, ANAK 0x0004, LOSTARB 0x0002, MPROG 0x0001 (HRM p23-35);
 * and that transfer's status. */
uint16_t jim_op1_twi_failed_stat(jim_twi_status *status);

/*
 * The board check TE-BOOT and INIT make (E24, E25): the embedded codec's
 * register 0 (device 0x1A), read as they read it. A BF524C's answers its reset
 * value (0x0097 as two bytes). Nonzero means a Samsung-panel board.
 */
jim_twi_status jim_op1_twi_read_codec(uint16_t *value);

#endif
