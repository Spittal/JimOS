/*
 * The unit's memcpy and memset (platform/op1/src/mem.c: its images link no C library), alone, in the Blackfin
 * simulator: cycles a call at the sizes the core's code reaches them with (E375: a drawn shape's records are cleared
 * through memset, 232 and 104 bytes each; the audio path's reducer copies 20 bytes a chunk). The simulator's own
 * programs link the toolchain's library, so only this benchmark sees the unit's two functions. An instruction-level
 * estimate (docs/architecture.md, "What simulator cycle counts mean").
 */
#include <stdint.h>

#include "jim/platform/sim.h"

#define memcpy unit_memcpy
#define memset unit_memset
#include "../platform/op1/src/mem.c"
#undef memcpy
#undef memset

#define CALLS 64u

static _Alignas(4) uint8_t a[1024 + 8], b[1024 + 8];
static void *(*volatile set)(void *, int, size_t) = unit_memset; /* through pointers: never inlined or folded */
static void *(*volatile copy)(void *restrict, const void *restrict, size_t) = unit_memcpy;

static void report(const char *what, uint32_t bytes, uint32_t cycles)
{
    jim_sim_puts("mem | ");
    jim_sim_puts(what);
    jim_sim_puts(" ");
    jim_sim_put_u32(bytes);
    jim_sim_puts(" bytes | cycles a call ");
    jim_sim_put_u32((cycles + CALLS / 2u) / CALLS);
    jim_sim_puts("\n");
}

int main(void)
{
    static const uint32_t sizes[] = { 20, 104, 232, 336, 1024 };
    for (unsigned s = 0; s < sizeof sizes / sizeof sizes[0]; s++) {
        uint32_t start = jim_cycles();
        for (uint32_t i = 0; i < CALLS; i++) {
            set(a, 0, sizes[s]);
        }
        report("memset", sizes[s], jim_cycles() - start);
        start = jim_cycles();
        for (uint32_t i = 0; i < CALLS; i++) {
            copy(b, a, sizes[s]);
        }
        report("memcpy", sizes[s], jim_cycles() - start);
    }
    uint32_t start = jim_cycles();
    for (uint32_t i = 0; i < CALLS; i++) {
        copy(b + 1, a + 2, 232); /* the two never line up: byte by byte */
    }
    report("memcpy, misaligned to each other,", 232, jim_cycles() - start);
    return 0;
}
