/*
 * Cycle benchmark: an engine through a scenario, in the Blackfin simulator.
 *
 * Reports cycles per block and the share of the real-time budget. The
 * simulator charges about one cycle per instruction and models no stalls,
 * cache or SDRAM latency: an instruction-level estimate, not a bound
 * (docs/architecture.md, "What simulator cycle counts mean").
 */
#include "jim/engines/sine.h"
#include "jim/engines/gears.h"
#include "jim/platform/sim.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"

#define BLOCK 32u
#define CORE_HZ 400000000u
/* Cycles available per block at 44.1 kHz: 400e6 * 32 / 44100. */
#define BUDGET_PER_BLOCK ((uint32_t)(((uint64_t)CORE_HZ * BLOCK) / JIM_SAMPLE_RATE))

static uint64_t state_memory[2048]; /* 16 KB: the L1 engine-state budget (M1.2) */

typedef struct stats {
    uint32_t mean, worst;
} stats;

/* Render `blocks` blocks and time each one. */
static stats measure(jim_runner *runner, uint32_t blocks)
{
    q31 left[BLOCK], right[BLOCK];
    uint32_t worst = 0;
    uint64_t total = 0;
    for (uint32_t i = 0; i < blocks; i++) {
        uint32_t start = jim_cycles();
        jim_runner_render(runner, left, right, BLOCK);
        uint32_t spent = jim_cycles() - start;
        total += spent;
        worst = spent > worst ? spent : worst;
    }
    return (stats){ (uint32_t)(total / blocks), worst };
}

/* Cycles per sample per voice in tenths, rounded up, so a figure is never
 * rounded into meeting its target. */
static void put_tenths(uint32_t cycles_per_block, uint32_t voices)
{
    uint32_t tenths = (cycles_per_block * 10u + BLOCK * voices - 1u) / (BLOCK * voices);
    jim_sim_put_u32(tenths / 10u);
    jim_sim_puts(".");
    jim_sim_put_u32(tenths % 10u);
}

/* Gears with everything on (E154): the narrow pulse (two saws an oscillator), the second oscillator, the sub, grind
 * at its top: its worst case. Eight notes, as held8; and eight high ones, as high8. */
#define WORST_PARAMS                                                                                                  \
    { .frame = 0, .type = JIM_EVENT_PARAM, .param = 0, .value = 32767 },                                            \
        { .frame = 0, .type = JIM_EVENT_PARAM, .param = 2, .value = 20000 },                                        \
        { .frame = 0, .type = JIM_EVENT_PARAM, .param = 3, .value = 32767 },                                        \
        { .frame = 0, .type = JIM_EVENT_PARAM, .param = 4, .value = 32767 }
#define NOTE(n) { .frame = 0, .type = JIM_EVENT_NOTE_ON, .note = (n), .velocity = 100 }
static const jim_event gears_worst_events[] = { WORST_PARAMS, NOTE(40), NOTE(43), NOTE(47), NOTE(50),
                                                NOTE(52), NOTE(55), NOTE(59), NOTE(62) };
static const jim_event gears_worst_high_events[] = { WORST_PARAMS, NOTE(92), NOTE(93), NOTE(94), NOTE(95),
                                                     NOTE(96), NOTE(97), NOTE(98), NOTE(99) };
/* Gears with its shape between whole waves (a blend: two waveforms an oscillator), the case the unit's setup played
 * (E154): eight notes, c4 to c5, the shape between saw and square. */
static const jim_event gears_blend_events[] = { { .frame = 0, .type = JIM_EVENT_PARAM, .param = 0, .value = 14000 },
                                                NOTE(60), NOTE(62), NOTE(64), NOTE(66), NOTE(67), NOTE(69), NOTE(71),
                                                NOTE(72) };
static const jim_scenario gears_blend8 = { "blend8", gears_blend_events, 9, 44100 };
static const jim_scenario gears_worst8 = { "worst8", gears_worst_events, 12, 44100 };
static const jim_scenario gears_worst_high8 = { "worst-high8", gears_worst_high_events, 12, 44100 };

typedef struct bench_case {
    const jim_module *engine;
    const jim_scenario *scenario;
    uint32_t voices;
} bench_case;

/*
 * Two phases, measured separately because they take different code paths:
 *   attack   blocks 0-63: the first 46 ms, the voice bank's 4.8 ms attack
 *            then its decay: every voice's envelope is moving
 *   sustain  blocks 128-327: every voice is held (the headline figure)
 * One line per case:
 *   engine scenario voices | attack c/s/v | sustain c/s/v | mean worst per-mille
 */
static int bench(const bench_case *c)
{
    jim_runner runner;
    if (jim_runner_init(&runner, c->engine, state_memory, sizeof state_memory, BLOCK,
                        c->scenario->events, c->scenario->event_count) != JIM_RUNNER_OK) {
        jim_sim_puts("runner init failed\n");
        return 1;
    }
    stats attack = measure(&runner, 64);
    measure(&runner, 64); /* finish the attack; not reported */
    stats sustain = measure(&runner, 200);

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
    jim_sim_puts(" | worst incl. note-ons ");
    jim_sim_put_u32(attack.worst > sustain.worst ? attack.worst : sustain.worst);
    jim_sim_puts(" | cpu/1000 ");
    jim_sim_put_u32((uint32_t)((uint64_t)sustain.mean * 1000u / BUDGET_PER_BLOCK));
    jim_sim_puts("\n");
    return 0;
}

int main(void)
{
    /* Eight voices (the owner, ADR 0009): the 16-note scenarios of E9 would steal half of them. */
    static const bench_case cases[] = {
        { &jim_engine_sine, &jim_scenario_held8, 8 },
        { &jim_engine_sine, &jim_scenario_sustain8, 8 },
        { &jim_engine_sine, &jim_scenario_glide8, 8 },
        { &jim_engine_gears, &jim_scenario_held1, 1 },
        { &jim_engine_gears, &jim_scenario_held4, 4 },
        { &jim_engine_gears, &jim_scenario_unison4, 4 },
        { &jim_engine_gears, &jim_scenario_held8, 8 },
        { &jim_engine_gears, &jim_scenario_sustain8, 8 },
        { &jim_engine_gears, &jim_scenario_glide8, 8 },
        { &jim_engine_gears, &jim_scenario_high8, 8 },
        { &jim_engine_gears, &gears_blend8, 8 },
        { &jim_engine_gears, &gears_worst8, 8 },
        { &jim_engine_gears, &gears_worst_high8, 8 },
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
