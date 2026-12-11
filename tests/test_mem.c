/*
 * The unit's memcpy and memset (platform/op1/src/mem.c; E375: whole words where both ends allow): every length from
 * 0 to 80 at every alignment of each pointer, against a byte loop, and the bytes on either side untouched. The same
 * source the unit's images compile, under other names here (the host and the simulator have a C library's).
 */
#include <stdint.h>

#include "support/test.h"

#define memcpy unit_memcpy
#define memset unit_memset
#include "../platform/op1/src/mem.c"
#undef memcpy
#undef memset

static void *(*volatile set)(void *, int, size_t) = unit_memset; /* through pointers: the functions' own code */
static void *(*volatile copy)(void *restrict, const void *restrict, size_t) = unit_memcpy;

#define ROOM 112u

static void test_memset(void)
{
    static _Alignas(8) uint8_t buf[ROOM];
    for (unsigned at = 0; at < 8u; at++) {
        for (unsigned n = 0; n <= 80u; n++) {
            for (unsigned i = 0; i < ROOM; i++) {
                buf[i] = (uint8_t)(i * 7u + 1u);
            }
            const int value = (int)(0x100u + 0xA0u + at + n); /* more than a byte: only its low eight bits count */
            CHECK(set(buf + 8u + at, value, n) == buf + 8u + at);
            unsigned wrong = 0;
            for (unsigned i = 0; i < ROOM; i++) {
                const int inside = i >= 8u + at && i < 8u + at + n;
                wrong += buf[i] != (inside ? (uint8_t)value : (uint8_t)(i * 7u + 1u));
            }
            CHECK_EQ_I((int)wrong, 0);
        }
    }
}

static void test_memcpy(void)
{
    static _Alignas(8) uint8_t from[ROOM], to[ROOM];
    for (unsigned i = 0; i < ROOM; i++) {
        from[i] = (uint8_t)(i * 13u + 5u);
    }
    for (unsigned fa = 0; fa < 4u; fa++) {
        for (unsigned ta = 0; ta < 4u; ta++) {
            for (unsigned n = 0; n <= 80u; n++) {
                for (unsigned i = 0; i < ROOM; i++) {
                    to[i] = (uint8_t)(i * 3u + 2u);
                }
                CHECK(copy(to + 8u + ta, from + 4u + fa, n) == to + 8u + ta);
                unsigned wrong = 0;
                for (unsigned i = 0; i < ROOM; i++) {
                    const int inside = i >= 8u + ta && i < 8u + ta + n;
                    wrong += to[i] != (inside ? from[4u + fa + i - 8u - ta] : (uint8_t)(i * 3u + 2u));
                }
                CHECK_EQ_I((int)wrong, 0);
            }
        }
    }
}

int main(void)
{
    test_print("test_mem\n");
    RUN(test_memset);
    RUN(test_memcpy);
    return test_summary();
}
