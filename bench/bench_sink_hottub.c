/*
 * Cycle benchmark for Sink (hard sync) and Hot Tub (ladder, lo-fi), as bench_engine.c measures Gears: an engine through
 * a scenario in the Blackfin simulator, cycles per sample per voice and the share of the real-time budget. Gears' held4
 * and held8 run here too, for comparison. The simulator charges about one cycle per instruction with no stalls, cache
 * or SDRAM: an instruction-level estimate (docs/architecture.md, "What simulator cycle counts mean"); on the unit a
 * module's code runs from SDRAM through the instruction cache (E109).
 */
#include "jim/engines/gears.h"
#include "jim/engines/hottub.h"
#include "jim/engines/sink.h"
#include "jim/platform/sim.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"

#define BLOCK 32u
#define CORE_HZ 400000000u
#define BUDGET_PER_BLOCK ((uint32_t)(((uint64_t)CORE_HZ * BLOCK) / JIM_SAMPLE_RATE))

static uint64_t state_memory[2048];

typedef struct stats {
    uint32_t mean, worst;
} stats;

static stats measure(jim_runner *runner, uint32_t blocks)
{
    q31 left[BLOCK], right[BLOCK];
    uint32_t worst = 0;
    uint64_t total = 0;
    for (uint32_t i = 0; i < blocks; i++) {
        const uint32_t start = jim_cycles();
        jim_runner_render(runner, left, right, BLOCK);
        const uint32_t spent = jim_cycles() - start;
        total += spent;
        worst = spent > worst ? spent : worst;
    }
    return (stats){ (uint32_t)(total / blocks), worst };
}

static void put_tenths(uint32_t cycles_per_block, uint32_t voices)
{
    const uint32_t tenths = (cycles_per_block * 10u + BLOCK * voices - 1u) / (BLOCK * voices);
    jim_sim_put_u32(tenths / 10u);
    jim_sim_puts(".");
    jim_sim_put_u32(tenths % 10u);
}

#define NOTE(n) { .frame = 0, .type = JIM_EVENT_NOTE_ON, .note = (n), .velocity = 100 }
#define PARAM(p, v) { .frame = 0, .type = JIM_EVENT_PARAM, .param = (p), .value = (v) }
/* Sink's worst: the master mixed in, the sync high (a restart and a wrap or more every master cycle), the sweep on
 * (the slave retuned every tick while it falls: renorms). */
static const jim_event sink_worst_events[] = { PARAM(5, 20000), PARAM(0, 32767), PARAM(3, 32767), PARAM(4, 32767),
                                               NOTE(60), NOTE(64), NOTE(67), NOTE(72), NOTE(76), NOTE(79), NOTE(84),
                                               NOTE(88) };
/* Hot Tub's worst: the detuned pair and the sub sounding, the lo-fi at the top (the crush on the output). */
static const jim_event hottub_worst_events[] = { PARAM(2, 20000), PARAM(6, 20000), PARAM(3, 32767), NOTE(48),
                                                 NOTE(52), NOTE(55), NOTE(59), NOTE(60), NOTE(64), NOTE(67), NOTE(71) };
static const jim_scenario sink_worst8 = { "worst8", sink_worst_events, 12, 44100 };
static const jim_scenario hottub_worst8 = { "worst8", hottub_worst_events, 11, 44100 };

typedef struct bench_case {
    const jim_module *engine;
    const jim_scenario *scenario;
    uint32_t voices;
} bench_case;

/* As bench_engine.c: the attack's first 64 blocks, then 64 not reported, then the sustain's 200 (the headline). */
static int bench(const bench_case *c)
{
    jim_runner runner;
    if (jim_runner_init(&runner, c->engine, state_memory, sizeof state_memory, BLOCK, c->scenario->events,
                        c->scenario->event_count) != JIM_RUNNER_OK) {
        jim_sim_puts("runner init failed\n");
        return 1;
    }
    const stats attack = measure(&runner, 64);
    measure(&runner, 64);
    const stats sustain = measure(&runner, 200);
    jim_sim_puts(c->engine->name);
    jim_sim_puts(" | ");
    jim_sim_puts(c->scenario->name);
    jim_sim_puts(" | ");
    jim_sim_put_u32(c->voices);
    jim_sim_puts(" | attack ");
    put_tenths(attack.mean, c->voices);
    jim_sim_puts(" | sustain ");
    put_tenths(sustain.mean, c->voices);
    jim_sim_puts(" | sustain block mean ");
    jim_sim_put_u32(sustain.mean);
    jim_sim_puts(" worst ");
    jim_sim_put_u32(sustain.worst);
    jim_sim_puts(" | cpu/1000 ");
    jim_sim_put_u32((uint32_t)((uint64_t)sustain.mean * 1000u / BUDGET_PER_BLOCK));
    jim_sim_puts("\n");
    return 0;
}

int main(void)
{
    static const bench_case cases[] = {
        { &jim_engine_gears, &jim_scenario_held4, 4 },  { &jim_engine_gears, &jim_scenario_held8, 8 },
        { &jim_engine_sink, &jim_scenario_held4, 4 },   { &jim_engine_sink, &jim_scenario_held8, 8 },
        { &jim_engine_sink, &jim_scenario_high8, 8 },   { &jim_engine_sink, &sink_worst8, 8 },
        { &jim_engine_hottub, &jim_scenario_held4, 4 }, { &jim_engine_hottub, &jim_scenario_held8, 8 },
        { &jim_engine_hottub, &jim_scenario_high8, 8 }, { &jim_engine_hottub, &hottub_worst8, 8 },
    };
    jim_sim_puts("cycles/sample/voice; budget/block ");
    jim_sim_put_u32(BUDGET_PER_BLOCK);
    jim_sim_puts(" (32 frames, 400 MHz)\n");
    int failed = 0;
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        failed |= bench(&cases[i]);
    }
    return failed;
}
