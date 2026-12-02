/*
 * The device log's ring (hal_op1.c, E37): bytes into a 64 KB ring with a
 * running position, kept over a restart without power loss when intact.
 * Plain C, so the host tests it (tests/test_log_ring.c).
 */
#ifndef JIM_LOG_RING_H
#define JIM_LOG_RING_H

#include <stdint.h>

#define JIM_LOG_RING_SIZE 65536u /* a power of two; 16 KB until E77, when playing pushed a boot's first 100 s out */

typedef struct jim_log_ring {
    uint32_t magic;
    uint32_t total; /* bytes written since the log began */
    uint32_t boots;
    char data[JIM_LOG_RING_SIZE];
} jim_log_ring;

/* At each start: keeps the ring if intact (magic, sane position), else empties it. Returns the boot count. */
uint32_t jim_log_ring_boot(jim_log_ring *ring);
void jim_log_ring_put(jim_log_ring *ring, const char *text);
/* The reply to a read from `pos`: the position the data starts at (4 bytes, little endian), then up to max - 4
 * bytes. It starts later than `pos` when those bytes were overwritten, and at the oldest byte kept when `pos`
 * is past the end (a host still reading an earlier log). Returns the reply's length, or -1 if max < 5. */
int jim_log_ring_reply(const jim_log_ring *ring, uint32_t pos, uint8_t *out, unsigned max);

#endif
