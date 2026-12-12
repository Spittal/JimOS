/*
 * Run an image from RAM, sent over USB (M3.3, E45; SAFETY.md S5, the developer commands the owner approved on
 * 2026-11-30). Nothing is written to NAND, OTP or I2C; the next power-on runs the installed image, and COM still
 * opens TE-BOOT.
 *
 * Over USB (vendor requests, host to device, on endpoint 0; tools/jimos.py run):
 *   request 4  a chunk: value | index << 16 is its offset in the image, the data (at most 64 bytes) its bytes
 *   request 5  run: value 0x7E57, data 8 bytes: the image's length and CRC-32 (little endian). Refused (stalled)
 *              if the length or the CRC do not match what was received.
 * Then, after the status stage, the loader (in SDRAM: it replaces L1) arms the watchdog (8 s), disconnects USB,
 * loads the image's LDR blocks as the boot ROM would (memory DMA into L1 instruction memory, core copies and
 * fills elsewhere), writes the hand-off record and jumps to the image's entry. If the new image hangs or faults
 * and stops feeding the watchdog, the processor restarts into the installed image.
 *
 * The panel stays up across the jump: its frame buffer and video descriptor live in `.persist`, at the same
 * address in every image, and the record tells the new image to skip the panel's power-up.
 */
#ifndef JIM_PLATFORM_OP1_RAMRUN_H
#define JIM_PLATFORM_OP1_RAMRUN_H

#include <stdint.h>

#define JIM_OP1_RAMRUN_CHUNK_REQUEST 4u
#define JIM_OP1_RAMRUN_RUN_REQUEST 5u
#define JIM_OP1_RAMRUN_RUN_VALUE 0x7E57u
#define JIM_OP1_RAMRUN_MAX (1024u * 1024u)

/* What a loaded image is told (in .persist). Valid only just after the jump: a stale record (a watchdog restart
 * since) has a cycle stamp from the future, as the restart zeroes the cycle counter. */
typedef struct jim_op1_ramrun_handoff {
    uint32_t magic;      /* JIM_OP1_RAMRUN_MAGIC */
    uint32_t stamp_lo, stamp_hi; /* CYCLES2:CYCLES at the jump */
    char script;         /* the panel script that is running ('S', 'A', 'D') */
    uint8_t watchdog;    /* 1: armed, feed it (jim_op1_ramrun_feed) */
    uint8_t pad[2];
    uint32_t loads;      /* images run from RAM since the installed image started */
} jim_op1_ramrun_handoff;

#define JIM_OP1_RAMRUN_MAGIC 0x4A52554Eu /* "JRUN" */

/* Handles the two requests: register with the USB driver's vendor-out hook (jim_op1_usb_on_vendor_out). */
int jim_op1_ramrun_vendor_out(uint8_t request, uint16_t value, uint16_t index, const uint8_t *data,
                              unsigned length);
/* The panel script running, passed on to a loaded image (it skips the panel's power-up). */
void jim_op1_ramrun_set_script(char script);
/* ADR 0018: what request 4's chunks put in the staging area (a module file for request 15, os_main.c): its bytes, and
 * how many were received (the highest offset + 1). Read in place; nothing else writes it. */
const volatile uint8_t *jim_op1_ramrun_staged(uint32_t *received);
/* The CRC-32 (IEEE, as zlib's) of the staging area's first `n` bytes. */
uint32_t jim_op1_ramrun_staged_crc(uint32_t n);
/* Call from the main loop: after a run request, a few more USB polls (the status stage), then the jump. */
void jim_op1_ramrun_service(void);
/* A run was asked for: the next jim_op1_ramrun_service() hands over. */
int jim_op1_ramrun_pending(void);

/* At start: 1 and the record, if this image was just loaded by the loader (the record is consumed), else 0. */
int jim_op1_ramrun_handoff_take(jim_op1_ramrun_handoff *out);
/* Feeds the watchdog the loader armed; harmless if it was not armed. Call every loop. */
void jim_op1_ramrun_feed(void);

#endif
