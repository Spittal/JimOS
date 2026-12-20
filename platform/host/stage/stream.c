/* The stage's stream: reading and writing its packets (stream.h). */
#include "stream.h"

#include <stdlib.h>
#include <string.h>

static uint32_t u32(const uint8_t *b)
{
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

static void put32(uint8_t *b, uint32_t v)
{
    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
    b[2] = (uint8_t)(v >> 16);
    b[3] = (uint8_t)(v >> 24);
}

int stage_stream_read(FILE *f, stage_packet *p)
{
    static uint8_t *buffer;
    static uint32_t capacity;
    uint8_t h[STAGE_PACKET_HEADER];
    const size_t got = fread(h, 1, sizeof h, f);
    if (got == 0) {
        return 0;
    }
    if (got != sizeof h) {
        return -1;
    }
    memcpy(p->tag, h, 4);
    p->tag[4] = 0;
    p->time_ms = u32(h + 4);
    p->size = u32(h + 8);
    if (p->size > (16u << 20)) {
        return -1;
    }
    if (p->size > capacity) {
        uint8_t *more = realloc(buffer, p->size);
        if (!more) {
            return -1;
        }
        buffer = more;
        capacity = p->size;
    }
    if (p->size && fread(buffer, 1, p->size, f) != p->size) {
        return -1;
    }
    p->payload = buffer;
    return 1;
}

int stage_stream_write(FILE *f, const char *tag, uint32_t time_ms, const void *payload, uint32_t size)
{
    uint8_t h[STAGE_PACKET_HEADER];
    memcpy(h, tag, 4);
    put32(h + 4, time_ms);
    put32(h + 8, size);
    if (fwrite(h, 1, sizeof h, f) != sizeof h || (size && fwrite(payload, 1, size, f) != size)) {
        return -1;
    }
    return 0;
}
