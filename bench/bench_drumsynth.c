/*
 * Cycle benchmark for the drumsynth (E98), in the Blackfin simulator: 32-frame blocks with 1, 4 and 8 voices sounding.
 * The voices are long keys hit together and measured while they ring. Simulator cycles are an instruction-level
 * estimate with no cache, SDRAM or stall model (docs/architecture.md, "What simulator cycle counts mean").
 */
#include "jim/play_style_host.h"
#include "jim/engines/drumsynth.h"
#include "jim/platform/sim.h"

#define BLOCK 32u
#define BUDGET_PER_BLOCK 290249u /* 400 MHz x 32 / 44100 */

static uint64_t state[512];
static int shaped; /* E163: T2's dynamic envelope shaped (not flat) */

static void bench(const char *label, const uint8_t *keys, unsigned count)
{
    for (uint32_t i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    static jim_play_style_host style; /* E283: the drum channel's play style, as the core keeps it */
    jim_play_style_host_init(&style, 1);
    jim_module_config config = { .max_frames = BLOCK, .play_style = &style.service };
    jim_engine_drumsynth.init(state, &config);
    for (uint8_t p = 0; shaped && p < 4u; p++) { /* attack 20 %, middle 75 %, release 10 %, region 30 */
        static const q15 shape[4] = { 6553, 24575, 3276, 9830 };
        jim_play_style_host_set(&style, p, shape[p]);
    }
    for (unsigned k = 0; k < count; k++) {
        jim_event e = { .type = JIM_EVENT_NOTE_ON, .note = (uint8_t)(JIM_DRUMSYNTH_NOTE_BASE + keys[k]), .velocity = 100 };
        jim_engine_drumsynth.handle_event(state, &e);
    }
    q31 left[BLOCK], right[BLOCK];
    uint32_t worst = 0, total = 0;
    for (unsigned b = 0; b < 100; b++) { /* 72 ms: every voice still sounding */
        uint32_t start = jim_cycles();
        jim_engine_drumsynth.process(state, 0, 0, left, right, BLOCK);
        uint32_t spent = jim_cycles() - start;
        total += spent;
        worst = spent > worst ? spent : worst;
    }
    uint32_t mean = total / 100u;
    jim_sim_puts("drumsynth | ");
    jim_sim_puts(label);
    jim_sim_puts(" | voices ");
    jim_sim_put_u32(jim_drumsynth_voices_sounding(state));
    jim_sim_puts(" | block mean ");
    jim_sim_put_u32(mean);
    jim_sim_puts(" worst ");
    jim_sim_put_u32(worst);
    jim_sim_puts(" | cycles/sample/voice ");
    jim_sim_put_u32(mean / BLOCK / (count ? count : 1u));
    jim_sim_puts(" | cpu/1000 ");
    jim_sim_put_u32(mean * 1000u / BUDGET_PER_BLOCK);
    jim_sim_puts("\n");
}

int main(void)
{
    static const uint8_t kick[] = { 0 };                 /* sine, sweep, shape, a little noise, drive */
    static const uint8_t hat[] = { 7 };                  /* noise */
    static const uint8_t four[] = { 0, 2, 7, 14 };
    static const uint8_t eight[] = { 0, 2, 7, 14, 15, 18, 21, 11 }; /* everything on: the worst case */
    jim_sim_puts("drumsynth (simulator estimate)\n");
    bench("kick", kick, 1);
    bench("open hat", hat, 1);
    bench("four", four, 4);
    bench("eight", eight, 8);
    shaped = 1;
    bench("eight, T2 shaped", eight, 8);
    return 0;
}
