/*
 * Gears' screen (E168, E170: the yardstick for drawing's speed) in the Blackfin simulator: every part showing (eight
 * notes, the sub, resonance's rings, detune's ghost, grind's sparks), drawn as the unit does: draw() written down as a
 * list, then played into 20-row strips of the 320 x 160 screen. Cycles a frame, the mean of a few as the gears turn.
 *
 * Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model (docs/architecture.md); on
 * the unit, drawing has run 4-5x these figures (E151).
 */
#include "jim/engines/gears.h"
#include "jim/gfx.h"
#include "jim/platform/sim.h"

#define W 320
#define H 160
#define STRIP 20
#define FRAMES 4u

static jim_rgb565 strip[W * STRIP] __attribute__((aligned(4)));
static uint16_t words[32768];
static uint64_t state[4096 / 8];
static q31 left[64], right[64];

int main(void)
{
    const jim_module *m = &jim_engine_gears;
    const jim_module_config config = { .max_frames = 64 };
    m->init(state, &config);
    static const q15 everything[JIM_PARAM_COUNT] = { 27000, 32767, 20000, 26000, 30000, 28000, 16000, 20000 };
    for (uint8_t p = 0; p < JIM_PARAM_COUNT; p++) {
        const jim_event e = { .type = JIM_EVENT_PARAM, .param = p, .value = everything[p] };
        m->handle_event(state, &e);
    }
    for (uint32_t n = 0; n < JIM_SAMPLE_RATE; n += 64) { /* a second: the last one turned stops showing its name */
        m->process(state, 0, 0, left, right, 64);
    }
    for (int f = 0; f < 40; f++) {
        m->idle(state);
    }
    for (int k = 0; k < 8; k++) {
        const jim_event e = { .type = JIM_EVENT_NOTE_ON, .note = (uint8_t)(55 + 2 * k), .velocity = 100 };
        m->handle_event(state, &e);
    }
    uint32_t total = 0, record = 0, used = 0;
    for (uint32_t f = 0; f < FRAMES; f++) {
        for (int i = 0; i < 40; i++) {
            m->process(state, 0, 0, left, right, 64);
        }
        m->idle(state);
        const uint32_t t0 = jim_cycles();
        jim_list list;
        const jim_canvas rec = jim_list_canvas(&list, words, sizeof words / sizeof words[0], W, H);
        jim_fill(&rec, 0, 0, W, H, JIM_BLACK);
        m->draw(state, &rec);
        const uint32_t t1 = jim_cycles();
        for (int y = 0; y < H; y += STRIP) {
            const jim_canvas c = { strip, W, STRIP, W, 0, y, 0 };
            jim_list_play(&list, &c);
        }
        total += jim_cycles() - t0;
        record += t1 - t0;
        used = list.overflow ? 0xFFFFFFFFu : list.used;
    }
    jim_sim_puts("gears screen | a frame, every part showing, list and 8 strips | cycles ");
    jim_sim_put_u32(total / FRAMES);
    jim_sim_puts(" | of it the list written ");
    jim_sim_put_u32(record / FRAMES);
    jim_sim_puts(" | list words ");
    jim_sim_put_u32(used);
    jim_sim_puts("\n");
    return 0;
}
