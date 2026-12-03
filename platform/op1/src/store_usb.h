/*
 * The store over USB (M6, docs/plans/m6-storage.md: a backup before a firmware update, which erases the store, and a
 * restore after it; SAFETY.md S5's developer commands, the owner's approval 2026-12-03). Main loop only (the USB
 * handlers run in jim_op1_usb_service).
 *
 * The backup is one stream (`jimos backup`, tools/jimos.py): "JBK1", the file count (u32), then for each file its
 * path's length (u8), its path ("sounds/synth/sub 01.jsnd"), its size (u32) and its bytes; numbers little-endian.
 *
 * Vendor requests:
 *   9 in    value | index << 16 an offset: up to 64 bytes of the stream from there. Offset 0xFFFFFFFF: the status,
 *           24 bytes (u32 each): the stream's length, the store's generation (it changes at every write: a backup
 *           read across a change is read again), the newest NAND snapshot's sequence, flags (1 saving, 2 the store
 *           too big for the NAND, 4 kept on the NAND at all), the store's bytes used and free.
 *   10 out  begin a file: data its size (u32) and its path's length (u8). Refused if it won't fit the free memory.
 *   11 out  value | index << 16 an offset: the next bytes of the file, then of its path, in order.
 *   12 out  commit: data the CRC-32 of the file then its path. Refused unless all of it came, the CRC matches and
 *           the store didn't change meanwhile; then the file is written through the core (jim/store.h: its names
 *           checked), replacing one of the same path. The NAND store saves it once the store has gone quiet.
 * Nothing here touches the NAND: the store's own snapshots (nand_store.c) are the only way there.
 */
#ifndef JIM_OP1_STORE_USB_H
#define JIM_OP1_STORE_USB_H

#include <stdint.h>

#define JIM_STORE_USB_READ 9u
#define JIM_STORE_USB_BEGIN 10u
#define JIM_STORE_USB_CHUNK 11u
#define JIM_STORE_USB_COMMIT 12u
#define JIM_STORE_USB_STATUS 0xFFFFFFFFu

/* Request 9: bytes into `out` (at most `max`), or -1. */
int jim_op1_store_usb_in(uint32_t at, uint8_t *out, unsigned max);
/* Requests 10-12 (`at`: value | index << 16): 0 accepted, -1 refused; -2 not one of them. */
int jim_op1_store_usb_out(uint8_t request, uint32_t at, const uint8_t *data, unsigned length);

#endif
