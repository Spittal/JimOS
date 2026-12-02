#include "log_ring.h"

#define MAGIC 0x4A4C4732u /* "JLG2": the 64 KB ring (E77); a ring of another size (an earlier image's) is not kept */

uint32_t jim_log_ring_boot(jim_log_ring *ring)
{
    if (ring->magic != MAGIC || ring->total > 0x7FFFFFFFu || ring->boots > 1000000u) {
        ring->magic = MAGIC;
        ring->total = 0;
        ring->boots = 0;
    }
    return ++ring->boots;
}

void jim_log_ring_put(jim_log_ring *ring, const char *text)
{
    for (; *text; text++) {
        ring->data[ring->total & (JIM_LOG_RING_SIZE - 1)] = *text;
        ring->total++;
    }
}

int jim_log_ring_reply(const jim_log_ring *ring, uint32_t pos, uint8_t *out, unsigned max)
{
    if (max < 5) {
        return -1;
    }
    const uint32_t total = ring->total;
    const uint32_t oldest = total > JIM_LOG_RING_SIZE ? total - JIM_LOG_RING_SIZE : 0;
    if (pos < oldest || pos > total) {
        pos = oldest;
    }
    uint32_t n = total - pos;
    if (n > max - 4) {
        n = max - 4;
    }
    out[0] = (uint8_t)pos;
    out[1] = (uint8_t)(pos >> 8);
    out[2] = (uint8_t)(pos >> 16);
    out[3] = (uint8_t)(pos >> 24);
    for (uint32_t i = 0; i < n; i++) {
        out[4 + i] = (uint8_t)ring->data[(pos + i) & (JIM_LOG_RING_SIZE - 1)];
    }
    return (int)(4 + n);
}
