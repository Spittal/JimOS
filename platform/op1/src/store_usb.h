/*
 * The storage's files over USB (ADR 0011; SAFETY.md S5's developer commands): list a directory, read a file, write a
 * file (streamed, atomic: the old file stays unless the whole new one arrived with its CRC), remove one. `jimos ls`,
 * `pull`, `push`, `backup` and `restore` (tools/jimos.py) are built on them. Main loop only (the USB handlers run in
 * jim_op1_usb_service). Over jim/hal.h's storage alone: nothing here names a block or a page.
 *
 * Vendor requests, numbers little-endian:
 *   10 out  the path: value its piece's offset (0 starts a new path), data the piece. At most 255 bytes.
 *   11 out  a command, in value, on the path:
 *             1 list       the directory's entries become the view: per entry, is_dir (u8), size (u32), the name's
 *                          length (u8), the name
 *             2 read       the file becomes the view
 *             3 write      begin: data its size (u32) and the CRC-32 of all of it (u32)
 *             4 end        the write's end: the file replaces the old one once it is on the NAND (status flag 2 until
 *                          then); refused unless every byte came and the CRC matches (then the old file stays)
 *             5 remove     a file or an empty directory
 *             6 abort      the write given up: the old file stays
 *           Refused (a stall) when the storage says no: no such file, a protected file, no room, busy.
 *   12 out  the write's next bytes: value | index << 16 their offset, which must be the bytes taken so far. A stall when
 *           the storage takes fewer (its queue full): the status says how many it took; send again from there.
 *    9 in   value | index << 16 an offset: up to 64 bytes of the view from there. Offset 0xFFFFFFFF: the status, 32
 *           bytes: the last command's result (i32: 0 done, -1 refused, -2 not ready, -3 busy), the view's length, the
 *           write's bytes taken, flags (1 the storage ready, 2 a write ending, 4 a write open), the storage's total,
 *           free and bad bytes, its reserve.
 */
#ifndef JIM_OP1_STORE_USB_H
#define JIM_OP1_STORE_USB_H

#include <stdint.h>

#define JIM_STORE_USB_IN 9u
#define JIM_STORE_USB_PATH 10u
#define JIM_STORE_USB_COMMAND 11u
#define JIM_STORE_USB_DATA 12u
#define JIM_STORE_USB_STATUS 0xFFFFFFFFu

enum { JIM_STORE_USB_LIST = 1, JIM_STORE_USB_READ, JIM_STORE_USB_WRITE, JIM_STORE_USB_END, JIM_STORE_USB_REMOVE,
       JIM_STORE_USB_ABORT };

/* Request 9: bytes into `out` (at most `max`), or -1. */
int jim_op1_store_usb_in(uint32_t at, uint8_t *out, unsigned max);
/* Requests 10-12 (`at`: value | index << 16): 0 accepted, -1 refused; -2 not one of them. */
int jim_op1_store_usb_out(uint8_t request, uint32_t at, const uint8_t *data, unsigned length);
/* Every main-loop pass: a write's end carried on. */
void jim_op1_store_usb_tick(void);
/* The storage's open stream given up, the old file kept (store_nand.c; jim/hal.h has no such call). */
void jim_op1_store_stream_abort(void);

#endif
