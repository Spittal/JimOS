/*
 * memcpy and memset for the unit's images (M4.2): the images link no C library, and GCC calls these for struct
 * copies and zeroing it doesn't inline. E375: in whole words wherever the pointers allow. They were byte loops ("only
 * cold code reaches them"), 12 cycles a byte, and that stopped being true: every shape drawn clears its records
 * through memset (core/gfx/src/path.c: 232 and 104 bytes a stroke), and the audio path's reducer copies through
 * memcpy every chunk. A misaligned 32-bit access is an exception on this processor (PRM rev 2.2 Table 4-13, p4-76 on: 0x24), so the
 * words start at a multiple of four, and a copy whose two ends never line up goes byte by byte.
 *
 * Compiled with -fno-tree-loop-distribute-patterns (platform/op1/CMakeLists.txt): without it GCC recognises these
 * loops and calls memset and memcpy, themselves.
 */
#include <stddef.h>
#include <stdint.h>

typedef uint32_t __attribute__((may_alias)) word;

void *memcpy(void *restrict to, const void *restrict from, size_t n);
void *memset(void *to, int value, size_t n);

void *memcpy(void *restrict to, const void *restrict from, size_t n)
{
    unsigned char *t = to;
    const unsigned char *f = from;
    if (n >= 8u && (((uintptr_t)t ^ (uintptr_t)f) & 3u) == 0u) {
        while ((uintptr_t)t & 3u) {
            *t++ = *f++;
            n--;
        }
        word *tw = (word *)(void *)t;
        const word *fw = (const word *)(const void *)f;
        for (size_t words = n >> 2; words; words--) {
            *tw++ = *fw++;
        }
        t = (unsigned char *)tw;
        f = (const unsigned char *)fw;
        n &= 3u;
    }
    while (n--) {
        *t++ = *f++;
    }
    return to;
}

void *memset(void *to, int value, size_t n)
{
    unsigned char *t = to;
    const unsigned char byte = (unsigned char)value;
    if (n >= 8u) {
        while ((uintptr_t)t & 3u) {
            *t++ = byte;
            n--;
        }
        const word all = (word)byte * 0x01010101u;
        word *tw = (word *)(void *)t;
        for (size_t words = n >> 2; words; words--) {
            *tw++ = all;
        }
        t = (unsigned char *)tw;
        n &= 3u;
    }
    while (n--) {
        *t++ = byte;
    }
    return to;
}
