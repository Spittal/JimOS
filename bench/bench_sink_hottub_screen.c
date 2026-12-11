/*
 * Sink's, Hot Tub's and Toad's screens in the Blackfin simulator, measured as bench_gears_screen.c measures Gears' (the
 * yardstick): every part showing and moving (eight notes sounding, each encoder well up), draw() written down as a
 * list, then played into 20-row strips of the 320 x 160 screen. Cycles a frame, the mean of a few.
 *
 * Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model (docs/architecture.md); on the
 * unit drawing runs about 1.3-1.5x their figure (docs/drawing.md, speed 10).
 */
#include "jim/engines/hottub.h"
#include "jim/engines/sink.h"
#include "jim/engines/toad.h"
#include "jim/expression_host.h"
#include "jim/gfx.h"
#include "jim/platform/sim.h"

#define W 320
#define H 160
#define STRIP 20
#define FRAMES 4u

static jim_rgb565 strip[W * STRIP] __attribute__((aligned(4)));
static uint16_t words[32768];
static uint64_t state[4096 / 8], bulk[64];
static q31 left[64], right[64];

static void measure(const jim_module *m, const q15 *values)
{
    for (unsigned i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    for (unsigned i = 0; i < sizeof bulk / sizeof bulk[0]; i++) {
        bulk[i] = 0;
    }
    static jim_expression_host style; /* the synth channel's expression, as the core keeps it (Toad reads it) */
    jim_expression_host_init(&style, 0);
    const jim_module_config config = { .max_frames = 64, .bulk = bulk, .bulk_bytes = sizeof bulk,
                                       .expression = &style.service };
    m->init(state, &config);
    for (uint8_t p = 0; p < JIM_PARAM_COUNT; p++) {
        const jim_event e = { .type = JIM_EVENT_PARAM, .param = p, .value = values[p] };
        m->handle_event(state, &e);
    }
    for (int k = 0; k < 8; k++) {
        const jim_event e = { .type = JIM_EVENT_NOTE_ON, .note = (uint8_t)(55 + 2 * k), .velocity = 100 };
        m->handle_event(state, &e);
    }
    uint32_t total = 0, record = 0, used = 0;
    for (uint32_t f = 0; f < FRAMES + 8u; f++) {
        for (int i = 0; i < 16; i++) {
            m->process(state, 0, 0, left, right, 64);
        }
        if (m->idle) {
            m->idle(state);
        }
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
        if (f >= 8u) { /* after the sound has come up */
            total += jim_cycles() - t0;
            record += t1 - t0;
            used = list.overflow ? 0xFFFFFFFFu : list.used;
        }
    }
    jim_sim_puts(m->name);
    jim_sim_puts(" screen | a frame, every part showing, list and 8 strips | cycles ");
    jim_sim_put_u32(total / FRAMES);
    jim_sim_puts(" | of it the list written ");
    jim_sim_put_u32(record / FRAMES);
    jim_sim_puts(" | list words ");
    jim_sim_put_u32(used);
    jim_sim_puts("\n");
}

int main(void)
{
    static const q15 sink_values[JIM_PARAM_COUNT] = { 26000, 26000, 30000, 30000, 26000, 8000, 8000, 0 };
    static const q15 toad_values[JIM_PARAM_COUNT] = { 16000, 30000, 32767, 32767, 9000, 6000, 0, 18000 };
    static const q15 hottub_values[JIM_PARAM_COUNT] = { 32767, 30000, 32767, 32767, 9000, 6000, 0, 18000 };
    measure(&jim_engine_sink, sink_values);
    measure(&jim_engine_hottub, hottub_values);
    measure(&jim_engine_toad, toad_values);
    return 0;
}
