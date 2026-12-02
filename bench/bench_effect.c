/*
 * Cycle benchmark for effect modules (M4.3), in the Blackfin simulator: the effect alone, processing a 32-frame
 * block of a full-scale stereo input in place, as a slot would.
 *
 * The input is fixed before timing, so only the effect is measured. The mean is of settled blocks (the controls
 * done gliding); the worst counts the glide too (the EQ redesigns its moving bands then). Simulator cycles are an instruction-level
 * estimate with no cache, SDRAM or stall model (docs/architecture.md, "What simulator cycle counts mean").
 */
#include "jim/engines/drive.h"
#include "jim/engines/eq.h"
#include "jim/dsp/osc_sine.h"
#include "jim/platform/sim.h"

#define BLOCK 32u
#define CORE_HZ 400000000u
#define BUDGET_PER_BLOCK ((uint32_t)(((uint64_t)CORE_HZ * BLOCK) / JIM_SAMPLE_RATE))
#define GLIDE_BLOCKS 100u /* first, untimed for the mean: 3200 frames, longer than any glide (the worst still counts) */
#define BLOCKS 200u

static uint64_t state_memory[256];

static int bench(const jim_module *effect, const char *label, const jim_event *events, uint32_t event_count)
{
    if (effect->state_size > sizeof state_memory) {
        jim_sim_puts("state too large\n");
        return 1;
    }
    for (uint32_t i = 0; i < sizeof state_memory / sizeof state_memory[0]; i++) {
        state_memory[i] = 0;
    }
    jim_module_config config = { .max_frames = BLOCK };
    effect->init(state_memory, &config);
    for (uint32_t i = 0; i < event_count; i++) {
        effect->handle_event(state_memory, &events[i]);
    }
    q31 source_l[BLOCK], source_r[BLOCK], left[BLOCK], right[BLOCK];
    jim_phase phase = 0;
    for (uint32_t n = 0; n < BLOCK; n++) {
        source_l[n] = jim_sine_at(phase);
        source_r[n] = -source_l[n];
        phase += jim_note_to_increment(57);
    }
    uint64_t total = 0;
    uint32_t worst = 0;
    for (uint32_t b = 0; b < GLIDE_BLOCKS + BLOCKS; b++) {
        for (uint32_t n = 0; n < BLOCK; n++) {
            left[n] = source_l[n];
            right[n] = source_r[n];
        }
        uint32_t start = jim_cycles();
        effect->process(state_memory, left, right, left, right, BLOCK);
        uint32_t spent = jim_cycles() - start;
        total += b >= GLIDE_BLOCKS ? spent : 0u;
        worst = spent > worst ? spent : worst;
    }
    uint32_t mean = (uint32_t)(total / BLOCKS);
    uint32_t tenths = (mean * 10u + BLOCK - 1u) / BLOCK; /* per stereo frame, rounded up */
    jim_sim_puts(effect->name);
    jim_sim_puts(" | ");
    jim_sim_puts(label);
    jim_sim_puts(" | cycles/frame ");
    jim_sim_put_u32(tenths / 10u);
    jim_sim_puts(".");
    jim_sim_put_u32(tenths % 10u);
    jim_sim_puts(" | block mean settled ");
    jim_sim_put_u32(mean);
    jim_sim_puts(" worst incl. glide ");
    jim_sim_put_u32(worst);
    jim_sim_puts(" | cpu/1000 ");
    jim_sim_put_u32((uint32_t)((uint64_t)mean * 1000u / BUDGET_PER_BLOCK));
    jim_sim_puts("\n");
    return 0;
}

int main(void)
{
    /* The path doesn't branch on the controls, so every setting should cost the same: two, to show it. */
    static const jim_event turned[] = {
        { .type = JIM_EVENT_PARAM, .param = JIM_DRIVE_PARAM_DRIVE, .value = Q15_MAX },
        { .type = JIM_EVENT_PARAM, .param = JIM_DRIVE_PARAM_TONE, .value = 0 },
    };
    jim_sim_puts("effects: one 32-frame stereo block in place; budget/block ");
    jim_sim_put_u32(BUDGET_PER_BLOCK);
    jim_sim_puts(" (400 MHz)\n");
    int failed = 0;
    failed |= bench(&jim_engine_drive, "defaults", 0, 0);
    failed |= bench(&jim_engine_drive, "max drive, dark", turned, 2);
    static const jim_event shaped[] = {
        { .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_LOW, .value = Q15_MAX },
        { .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_2K, .value = 0 },
    };
    failed |= bench(&jim_engine_eq, "flat", 0, 0);
    failed |= bench(&jim_engine_eq, "two bands moved", shaped, 2);
    static const jim_event all[] = {
        { .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_LOW, .value = Q15_MAX },
        { .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_250, .value = 0 },
        { .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_700, .value = 24000 },
        { .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_2K, .value = 8000 },
        { .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_5K, .value = 30000 },
        { .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_HIGH, .value = 2000 },
        { .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_MIX, .value = 20000 },
    };
    failed |= bench(&jim_engine_eq, "all six moved, half wet", all, 7);
    return failed;
}
