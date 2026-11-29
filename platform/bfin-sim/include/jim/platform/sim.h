/* Services available to programs running in the Blackfin simulator. */
#ifndef JIM_PLATFORM_SIM_H
#define JIM_PLATFORM_SIM_H

#include <stdint.h>

/* Write text to the simulator's stdout. */
void jim_sim_puts(const char *text);
void jim_sim_put_u32(uint32_t value);
void jim_sim_put_hex32(uint32_t value);

/* Low 32 bits of the core cycle counter. */
static inline uint32_t jim_cycles(void)
{
    uint32_t value;
    __asm__ volatile("%0 = CYCLES;" : "=d"(value));
    return value;
}

#endif
