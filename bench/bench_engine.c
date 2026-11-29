/*
 * Cycle benchmark: an engine through a scenario, in the Blackfin simulator.
 *
 * Reports cycles per block and the share of the real-time budget. The
 * simulator has no cache or SDRAM latency model, so these are lower bounds,
 * accurate for L1-resident code and data (docs/plans/m1-synth-engine.md).
 */
#include "jim/engines/sine.h"
#include "jim/platform/sim.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"

#define BLOCK 32u
#define CORE_HZ 400000000u
/* Cycles available per block at 44.1 kHz: 400e6 * 32 / 44100. */
#define BUDGET_PER_BLOCK ((uint32_t)(((uint64_t)CORE_HZ * BLOCK) / JIM_SAMPLE_RATE))

static uint64_t state_memory[512];

static void report(const char *label, uint32_t value)
{
    jim_sim_puts(label);
    jim_sim_put_u32(value);
    jim_sim_puts("\n");
}

static int bench(const jim_engine *engine, const jim_scenario *scenario, uint32_t voices)
{
    jim_runner runner;
    if (jim_runner_init(&runner, engine, state_memory, sizeof state_memory, BLOCK,
                        scenario->events, scenario->event_count) != JIM_RUNNER_OK) {
        jim_sim_puts("runner init failed\n");
        return 1;
    }
    q31 left[BLOCK], right[BLOCK];
    /* Warm up past the attack so every voice is in steady state. */
    for (int i = 0; i < 64; i++) {
        jim_runner_render(&runner, left, right, BLOCK);
    }
    uint32_t blocks = 200, worst = 0;
    uint64_t total = 0;
    for (uint32_t i = 0; i < blocks; i++) {
        uint32_t start = jim_cycles();
        jim_runner_render(&runner, left, right, BLOCK);
        uint32_t spent = jim_cycles() - start;
        total += spent;
        worst = spent > worst ? spent : worst;
    }
    uint32_t mean = (uint32_t)(total / blocks);

    jim_sim_puts("engine ");
    jim_sim_puts(engine->name);
    jim_sim_puts(", scenario ");
    jim_sim_puts(scenario->name);
    jim_sim_puts("\n");
    report("  cycles/block (mean):        ", mean);
    report("  cycles/block (worst):       ", worst);
    report("  cycles/sample/voice:        ", mean / (BLOCK * voices));
    report("  budget/block:               ", BUDGET_PER_BLOCK);
    report("  share of CPU (per mille):   ", (uint32_t)((uint64_t)mean * 1000u / BUDGET_PER_BLOCK));
    return 0;
}

int main(void)
{
    return bench(&jim_engine_sine, &jim_scenario_stress16, 16);
}
