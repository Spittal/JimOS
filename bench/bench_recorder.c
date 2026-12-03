/*
 * Cycle benchmark for the recorder (m5-mix.md), in the Blackfin simulator: a 64-frame block of the master while it
 * records, and while it plays back over it. The memory is a static buffer (L1 or SDRAM as the simulator places it):
 * on the unit it is SDRAM through no cache, so the unit's meters give the real figure (ADR 0008).
 *
 * Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model (docs/architecture.md).
 */
#include "jim/engines/recorder.h"
#include "jim/platform/sim.h"

#define BLOCK 64u
#define CORE_HZ 400000000u
#define BUDGET_PER_BLOCK ((uint32_t)(((uint64_t)CORE_HZ * BLOCK) / JIM_SAMPLE_RATE))
#define BLOCKS 200u

static uint64_t state_memory[64];
static int16_t memory[2u * BLOCK * (BLOCKS + 10u)];
static q31 left[BLOCK], right[BLOCK];

static void key(jim_module_key k)
{
    const jim_event e = { 0, JIM_EVENT_KEY, 0, 1, (uint8_t)k, 0 };
    jim_engine_recorder.handle_event(state_memory, &e);
}

static void report(const char *label, uint64_t total, uint32_t worst)
{
    const uint32_t mean = (uint32_t)(total / BLOCKS);
    const uint32_t tenths = (mean * 10u + BLOCK - 1u) / BLOCK;
    jim_sim_puts("recorder | ");
    jim_sim_puts(label);
    jim_sim_puts(" | cycles/frame ");
    jim_sim_put_u32(tenths / 10u);
    jim_sim_puts(".");
    jim_sim_put_u32(tenths % 10u);
    jim_sim_puts(" | block mean ");
    jim_sim_put_u32(mean);
    jim_sim_puts(" worst ");
    jim_sim_put_u32(worst);
    jim_sim_puts(" | cpu/1000 ");
    jim_sim_put_u32((uint32_t)((uint64_t)mean * 1000u / BUDGET_PER_BLOCK));
    jim_sim_puts("\n");
}

static void run(const char *label)
{
    uint64_t total = 0;
    uint32_t worst = 0;
    for (uint32_t b = 0; b < BLOCKS; b++) {
        for (uint32_t i = 0; i < BLOCK; i++) {
            left[i] = (q31)((b * BLOCK + i) << 18);
            right[i] = -left[i];
        }
        const uint32_t start = jim_cycles();
        jim_engine_recorder.process(state_memory, left, right, left, right, BLOCK);
        const uint32_t spent = jim_cycles() - start;
        total += spent;
        worst = spent > worst ? spent : worst;
    }
    report(label, total, worst);
}

int main(void)
{
    if (jim_engine_recorder.state_size > sizeof state_memory) {
        jim_sim_puts("state too large\n");
        return 1;
    }
    jim_module_config config = { .max_frames = BLOCK, .bulk = memory, .bulk_bytes = sizeof memory };
    jim_engine_recorder.init(state_memory, &config);
    key(JIM_MKEY_T1);
    run("recording");
    key(JIM_MKEY_T2);
    run("playing");
    return 0;
}
