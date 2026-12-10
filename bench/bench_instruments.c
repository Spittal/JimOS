/*
 * Cycle benchmark: every instrument on the shared voice (jim/dsp/voice.h) with eight notes held, the same way, in
 * the Blackfin simulator (E326). Each is initialised as the core does (its bulk, the channel's play style), given a
 * chord of eight notes (C3 to C5, velocity 100) at once, and rendered in 32-frame blocks:
 *   note-ons  the block the eight notes start in (their note ons are in handle_event, timed with it)
 *   held      blocks 128-327, every voice held: the headline figure
 * A plain stream, no per-note expression: the case where playing expression must cost nothing (E314, E326). The
 * parameters are each instrument's initial ones; belt and the sampler have nothing recorded (their voices run, their
 * reads are of silence). Simulator cycles: an instruction-level estimate with no cache, SDRAM or stall model
 * (docs/architecture.md, "What simulator cycle counts mean").
 */
#include "jim/engines/belt.h"
#include "jim/engines/bricks.h"
#include "jim/engines/collage.h"
#include "jim/engines/fabric.h"
#include "jim/engines/gears.h"
#include "jim/engines/hottub.h"
#include "jim/engines/sampler.h"
#include "jim/engines/sine.h"
#include "jim/engines/sink.h"
#include "jim/engines/toad.h"
#include "jim/play_style_host.h"
#include "jim/platform/sim.h"

#define BLOCK 32u
#define BUDGET_PER_BLOCK 290249u /* 400 MHz x 32 / 44100 */

static uint64_t state[4096 / 8];
static uint64_t bulk[(1100u * 1024u) / 8u]; /* the largest bulk_size of them: belt's and the sampler's, about 1 MB */
static q31 left[BLOCK], right[BLOCK];

static void bench(const jim_module *m)
{
    if (m->state_size > sizeof state || m->bulk_size > sizeof bulk) {
        jim_sim_puts(m->name);
        jim_sim_puts(": no room\n");
        return;
    }
    for (uint32_t i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    static jim_play_style_host style;
    jim_play_style_host_init_for(&style, m->kind);
    jim_module_config config = { .max_frames = BLOCK, .bulk = m->bulk_size ? bulk : 0, .bulk_bytes = m->bulk_size,
                                 .play_style = &style.service };
    m->init(state, &config);
    static const uint8_t chord[8] = { 48, 52, 55, 60, 64, 67, 71, 72 };
    const uint32_t start = jim_cycles();
    for (unsigned k = 0; k < 8u; k++) {
        const jim_event e = { .type = JIM_EVENT_NOTE_ON, .note = chord[k], .velocity = 100 };
        m->handle_event(state, &e);
    }
    m->process(state, 0, 0, left, right, BLOCK);
    const uint32_t onset = jim_cycles() - start;
    for (unsigned b = 0; b < 127u; b++) {
        m->process(state, 0, 0, left, right, BLOCK);
    }
    uint32_t total = 0, worst = 0;
    for (unsigned b = 0; b < 200u; b++) {
        const uint32_t t0 = jim_cycles();
        m->process(state, 0, 0, left, right, BLOCK);
        const uint32_t spent = jim_cycles() - t0;
        total += spent;
        worst = spent > worst ? spent : worst;
    }
    const uint32_t mean = total / 200u;
    jim_sim_puts("instrument | ");
    jim_sim_puts(m->name);
    jim_sim_puts(" | held 8 | block mean ");
    jim_sim_put_u32(mean);
    jim_sim_puts(" worst ");
    jim_sim_put_u32(worst);
    jim_sim_puts(" | note-ons and their block ");
    jim_sim_put_u32(onset);
    jim_sim_puts(" | cpu/1000 ");
    jim_sim_put_u32(mean * 1000u / BUDGET_PER_BLOCK);
    jim_sim_puts("\n");
}

int main(void)
{
    static const jim_module *const instruments[] = { &jim_engine_sine,   &jim_engine_gears,  &jim_engine_sink,
                                                     &jim_engine_hottub, &jim_engine_bricks, &jim_engine_belt,
                                                     &jim_engine_toad,   &jim_engine_collage, &jim_engine_fabric,
                                                     &jim_engine_sampler };
    for (unsigned i = 0; i < sizeof instruments / sizeof instruments[0]; i++) {
        bench(instruments[i]);
    }
    return 0;
}
