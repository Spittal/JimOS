/*
 * Cycle benchmark for the mixer (docs/plans/m5-mix.md), in the Blackfin simulator: eight tracks and the live sound
 * into stereo, a 64-frame block (the host's chunk). Three cases: the defaults (every gain unity: the tracks' sum),
 * steady gains (levels and pans set, settled), and gains moving (each block a turn, so the ramp always runs).
 *
 * Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model (docs/architecture.md,
 * "What simulator cycle counts mean"); compiled code in L1 matched the unit within 1% (E11).
 */
#include "jim/engines/mixer.h"
#include "jim/platform/sim.h"

#define BLOCK 64u
#define TRACKS 8u
#define CORE_HZ 400000000u
#define BUDGET_PER_BLOCK ((uint32_t)(((uint64_t)CORE_HZ * BLOCK) / JIM_SAMPLE_RATE))
#define BLOCKS 200u

static uint64_t state_memory[128];
static q31 data[TRACKS][BLOCK];
static q31 *tracks[TRACKS];
static q31 live_l[BLOCK], live_r[BLOCK], left[BLOCK], right[BLOCK];

static void turn(uint8_t param, int detents)
{
    const jim_event e = { 0, JIM_EVENT_TURN, 0, 0, param, (q15)detents };
    jim_engine_mixer.handle_event(state_memory, &e);
}

static int bench(const char *label, int set, int moving)
{
    if (jim_engine_mixer.state_size > sizeof state_memory) {
        jim_sim_puts("state too large\n");
        return 1;
    }
    for (uint32_t i = 0; i < sizeof state_memory / sizeof state_memory[0]; i++) {
        state_memory[i] = 0;
    }
    static jim_tracks_status lent; /* the tracks service's state (E285), as the core has it while it mixes */
    static const jim_tracks_service service = { .state = &lent };
    lent.count = lent.lent = TRACKS;
    for (uint32_t t = 0; t < TRACKS; t++) {
        lent.track[t] = tracks[t];
    }
    jim_module_config config = { .max_frames = BLOCK };
    config.tracks = &service;
    jim_engine_mixer.init(state_memory, &config);
    if (set) {
        for (uint8_t p = 0; p < 4u; p++) {
            turn(p, -10 - p);
            turn((uint8_t)(p + 4u), 20 - 10 * p);
        }
    }
    uint64_t total = 0;
    uint32_t worst = 0;
    for (uint32_t b = 0; b < 100u + BLOCKS; b++) {
        if (moving) {
            turn(0, (b & 1u) ? 1 : -1);
        }
        uint32_t start = jim_cycles();
        jim_engine_mixer.process(state_memory, live_l, live_r, left, right, BLOCK);
        uint32_t spent = jim_cycles() - start;
        total += b >= 100u ? spent : 0u;
        worst = spent > worst ? spent : worst;
    }
    const uint32_t mean = (uint32_t)(total / BLOCKS);
    const uint32_t tenths = (mean * 10u + BLOCK - 1u) / BLOCK;
    jim_sim_puts("mixer 8 tracks | ");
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
    return 0;
}

int main(void)
{
    uint32_t seed = 1u;
    for (uint32_t t = 0; t < TRACKS; t++) {
        tracks[t] = data[t];
        for (uint32_t i = 0; i < BLOCK; i++) {
            seed = seed * 1664525u + 1013904223u;
            data[t][i] = (q31)(seed & 0x3FFF0000u) - 0x20000000;
        }
    }
    for (uint32_t i = 0; i < BLOCK; i++) {
        live_l[i] = (q31)(i << 20);
        live_r[i] = -(q31)(i << 20);
    }
    return bench("defaults", 0, 0) | bench("levels and pans set", 1, 0) | bench("gains moving", 1, 1);
}
