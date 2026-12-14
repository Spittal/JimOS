/*
 * Cycle benchmark for the core's clock (core/os/src/clock.c, docs/further-reading/plans/m5-time.md), in the Blackfin simulator: its
 * publish and advance per 64-frame chunk (audio.c's CHUNK), over 2,000 chunks (2.9 s), mean and worst. The Time lane's
 * modules (endless, the arpeggiator, twin, the chord, the key, the metronome) are measured as every module is, by
 * `jimos module bench` (bench/module_bench.c, E404). Simulator cycles are an instruction-level estimate with no cache,
 * SDRAM or stall model (docs/architecture.md, "What simulator cycle counts mean"); this is compiled C.
 */
#include "../core/os/src/clock.h"
#include "jim/platform/sim.h"

#define CHUNK 64u
#define CHUNKS 2000u
#define BUDGET_PER_CHUNK 580498u /* 400 MHz x 64 / 44100 */

static jim_clock_counter counter;

int main(void)
{
    jim_clock_init(&counter, 30000, 4);
    uint32_t total = 0, worst = 0;
    for (unsigned c = 0; c < CHUNKS; c++) {
        const uint32_t start = jim_cycles();
        jim_clock_publish(&counter);
        jim_clock_advance(&counter, CHUNK);
        const uint32_t spent = jim_cycles() - start;
        total += spent;
        worst = spent > worst ? spent : worst;
    }
    const uint32_t mean = total / CHUNKS;
    jim_sim_puts("time | clock publish + advance | chunk mean ");
    jim_sim_put_u32(mean);
    jim_sim_puts(" worst ");
    jim_sim_put_u32(worst);
    jim_sim_puts(" | cpu/100000 ");
    jim_sim_put_u32(mean * 100000u / BUDGET_PER_CHUNK);
    jim_sim_puts("\n");
    return 0;
}
