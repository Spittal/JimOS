/* The core's cycle counter (started by crt0.S), and busy waits on it. 400 cycles a microsecond. */
#ifndef JIM_PLATFORM_OP1_CYCLES_H
#define JIM_PLATFORM_OP1_CYCLES_H

#include <stdint.h>

#define JIM_OP1_CYCLES_PER_US 400u
#define JIM_OP1_CYCLES_PER_MS 400000u

static inline uint32_t jim_op1_cycles(void)
{
    uint32_t value;
    __asm__ volatile("%0 = CYCLES;" : "=d"(value));
    return value;
}

/* Waits at least `n` cycles (n < 2^31). */
static inline void jim_op1_wait_cycles(uint32_t n)
{
    const uint32_t start = jim_op1_cycles();
    while (jim_op1_cycles() - start < n) {
    }
}

#endif
