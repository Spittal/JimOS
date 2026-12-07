/*
 * Gears' still picture (draw_still, module.h; E168: the yardstick for the path filler's speed) in the Blackfin simulator: every part showing (eight notes, the
 * sub, resonance's rings, detune's ghost, grind's sparks), drawn into the core's 320 x 136 picture. Cycles a picture,
 * the mean of a few frames as the gears turn.
 *
 * Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model (docs/architecture.md); on
 * the unit, drawing has run 4-5x these figures (E151).
 */
#include "jim/engines/gears.h"
#include "jim/gfx.h"
#include "jim/platform/sim.h"

#define W 320
#define ROWS 136
#define FRAMES 4u

static jim_rgb565 picture[W * ROWS] __attribute__((aligned(4)));
static uint64_t state[4096 / 8];
static q31 left[64], right[64];

int main(void)
{
    const jim_module *m = &jim_engine_gears;
    const jim_module_config config = { .max_frames = 64 };
    m->init(state, &config);
    static const q15 everything[JIM_PARAM_COUNT] = { 32767, 28000, 27000, 30000, 26000, 20000, 16000, 20000 };
    for (uint8_t p = 0; p < JIM_PARAM_COUNT; p++) {
        const jim_event e = { .type = JIM_EVENT_PARAM, .param = p, .value = everything[p] };
        m->handle_event(state, &e);
    }
    for (int f = 0; f < 40; f++) {
        m->idle(state); /* the last one turned stops dimming the rest */
    }
    for (int k = 0; k < 8; k++) {
        const jim_event e = { .type = JIM_EVENT_NOTE_ON, .note = (uint8_t)(55 + 2 * k), .velocity = 100 };
        m->handle_event(state, &e);
    }
    const jim_canvas c = { picture, W, ROWS, W, 0, 0, 0 };
    uint32_t total = 0;
    for (uint32_t f = 0; f < FRAMES; f++) {
        for (int i = 0; i < 40; i++) {
            m->process(state, 0, 0, left, right, 64);
        }
        m->idle(state);
        jim_fill(&c, 0, 0, W, ROWS, JIM_BLACK);
        const uint32_t t0 = jim_cycles();
        m->draw_still(state, &c);
        total += jim_cycles() - t0;
    }
    jim_sim_puts("gears screen | the still picture, every part showing | cycles ");
    jim_sim_put_u32(total / FRAMES);
    jim_sim_puts("\n");
    return 0;
}
