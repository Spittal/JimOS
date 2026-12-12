/*
 * What every file format of core/os reads and writes with: little-endian integers at a pointer, the CRC-32 and a
 * version's number. Inside core/os. Off the audio path: JIM_COLD, so a copy not inlined is in SDRAM on the unit.
 */
#ifndef JIM_OS_BYTES_H
#define JIM_OS_BYTES_H

#include <stdint.h>

#include "jim/module.h" /* JIM_COLD */

JIM_COLD static inline uint32_t jim_get16(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

JIM_COLD static inline uint32_t jim_get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

JIM_COLD static inline void jim_put16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

JIM_COLD static inline void jim_put32(uint8_t *p, uint32_t v)
{
    jim_put16(p, v);
    jim_put16(p + 2, v >> 16);
}

/* CRC-32 (IEEE 802.3, zlib's) of `bytes` at `p`: a module file's, a sound file's, the setup's. In modfile.c (the
 * host's jimos-modcheck builds that file alone). */
uint32_t jim_crc32(const void *p, uint32_t bytes);

/* "1.2.3" at `*s` (spaces before it skipped) as major << 16 | minor << 8 | patch, a byte each; `*s` left after it. */
JIM_COLD static inline uint32_t jim_version_at(const char **s)
{
    uint32_t v = 0;
    for (; **s == ' '; (*s)++) {
    }
    for (int part = 0; part < 3; part++) {
        uint32_t n = 0;
        for (; **s >= '0' && **s <= '9'; (*s)++) {
            n = n * 10u + (uint32_t)(**s - '0');
        }
        v = v << 8 | (part ? n & 255u : n);
        if (part < 2 && **s == '.') {
            (*s)++;
        } else if (part < 2) {
            return v << (8 * (2 - part));
        }
    }
    return v;
}

#endif
