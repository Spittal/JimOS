/* The stage's stream (issue #107): what a source (the simulator, or the unit through tools/device_watch.py) gives
 * `jimos watch` to show, play and record. A list of packets, each:
 *
 *   tag      4 bytes, below
 *   time     uint32 little-endian, the source's milliseconds (the simulator's clock; the unit's since boot)
 *   size     uint32 little-endian, the bytes that follow
 *   payload  `size` bytes
 *
 *   JSTR  first, once: uint32 STAGE_STREAM_VERSION
 *   JSCR  the screen: uint16 width, uint16 height, then RGB565 little-endian column by column, as the unit's own
 *         screen stream sends it (E188)
 *   JKEY  a control: uint8 action (STAGE_DOWN, STAGE_UP, STAGE_TURN), int8 detents (a turn's), then its name as
 *         jim/input.h has it ("c4", "enc1"; the rest of the payload, no terminator)
 *   JAUD  sound: 16-bit little-endian stereo frames at 44.1 kHz, interleaved, following the last JAUD on; one that
 *         starts more than 100 ms past where the sound has come to (a device's dropout, or its late start) begins
 *         at its time, the gap silent
 *
 * A reader skips a tag it doesn't know. Every number is little-endian. */
#ifndef JIM_STAGE_STREAM_H
#define JIM_STAGE_STREAM_H

#include <stdint.h>
#include <stdio.h>

#define STAGE_STREAM_VERSION 1u
#define STAGE_PACKET_HEADER 12u

enum { STAGE_DOWN = 0, STAGE_UP = 1, STAGE_TURN = 2 };

typedef struct {
    char tag[5]; /* terminated */
    uint32_t time_ms;
    uint32_t size;
    uint8_t *payload; /* the reader's, valid until the next read */
} stage_packet;

/* The next packet from `f`, into `p` (its payload in a buffer the reader keeps and grows). 1 a packet, 0 the
 * stream's end, -1 a broken stream (a short packet, or one past 16 MB). */
int stage_stream_read(FILE *f, stage_packet *p);

/* One packet to `f`. 0 written, -1 not. */
int stage_stream_write(FILE *f, const char *tag, uint32_t time_ms, const void *payload, uint32_t size);

#endif
