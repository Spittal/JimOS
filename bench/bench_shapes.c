/*
 * Lines and polygons (core/gfx/src/shapes.c) and the screen built from them, Gears', in the Blackfin simulator:
 * cycles a call, and a frame of Gears' screen drawn as the unit draws it, in strips of 20 rows of 320 (hal_op1.c), at
 * its defaults and with everything on. The UI's share of the CPU is about 10 % (system-budget.md): 1.3 M cycles a
 * frame at 30 frames a second, for all of it.
 *
 * Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model (docs/architecture.md); on
 * the unit this code runs from SDRAM through the instruction cache.
 */
#include "jim/engines/gears.h"
#include "jim/gfx.h"
#include "jim/platform/sim.h"

#define W 320
#define STRIP 20
#define ROWS 160

static jim_rgb565 strip[W * STRIP] __attribute__((aligned(4)));
static uint64_t state[2048];
static uint64_t art[(320 * 136 * 2) / 8]; /* Gears' big memory: its art */

static void report(const char *what, uint32_t cycles, uint32_t count, const char *unit)
{
    jim_sim_puts("shapes | ");
    jim_sim_puts(what);
    jim_sim_puts(" | cycles ");
    jim_sim_put_u32(cycles / count);
    jim_sim_puts(unit);
    jim_sim_puts("\n");
}

static void lines(void)
{
    const jim_canvas c = { strip, W, STRIP, W, 0, 0, 0 };
    uint32_t t0 = jim_cycles();
    for (int i = 0; i < 16; i++) {
        jim_line(&c, 4 * JIM_SUB, 10 * JIM_SUB + i, 104 * JIM_SUB, 10 * JIM_SUB + i, 22, JIM_WHITE, 200);
    }
    report("line, 100 px across, 1.4 px wide", jim_cycles() - t0, 16 * 100, " a pixel of length");
    t0 = jim_cycles();
    for (int i = 0; i < 16; i++) {
        jim_line(&c, 4 * JIM_SUB + i, 0, 23 * JIM_SUB + i, 19 * JIM_SUB, 22, JIM_WHITE, 200);
    }
    report("line, 45 degrees, 19 px, 1.4 px wide", jim_cycles() - t0, 16 * 19, " a pixel of length");
    t0 = jim_cycles();
    for (int i = 0; i < 16; i++) {
        jim_line(&c, 4 * JIM_SUB + i, 5 * JIM_SUB, 6 * JIM_SUB + i, 6 * JIM_SUB, 22, JIM_WHITE, 200);
    }
    report("line, 2 px (a gear's rim segment)", jim_cycles() - t0, 16, " a call");
    t0 = jim_cycles();
    for (int i = 0; i < 16; i++) {
        jim_line(&c, 4 * JIM_SUB + i, 5 * JIM_SUB, 6 * JIM_SUB + i, 6 * JIM_SUB, 22, JIM_WHITE, 255);
    }
    report("TEST line, 2 px, set-up only", jim_cycles() - t0, 16, " a call");
    t0 = jim_cycles();
    for (int i = 0; i < 16; i++) {
        jim_line(&c, 4 * JIM_SUB + i, 50 * JIM_SUB, 6 * JIM_SUB + i, 51 * JIM_SUB, 22, JIM_WHITE, 200);
    }
    report("line off the strip (rejected)", jim_cycles() - t0, 16, " a call");
}

/* A frame of Gears' screen: idle() (its art drawn once, into big memory, or nothing without it) and draw() for each
 * strip. */
static void picture(const char *what, const q15 *values, int notes, int big)
{
    const jim_module *m = &jim_engine_gears;
    for (unsigned i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    const jim_module_config config = { .bulk = big ? art : 0, .bulk_bytes = big ? sizeof art : 0 };
    m->init(state, &config);
    for (uint8_t p = 0; p < JIM_PARAM_COUNT; p++) {
        const jim_event e = { .type = JIM_EVENT_PARAM, .param = p, .value = values[p] };
        m->handle_event(state, &e);
        m->idle(state); /* a frame between: not a load, so the last one turned dims the rest, as a hand would */
    }
    for (int k = 0; k < notes; k++) {
        const jim_event e = { .type = JIM_EVENT_NOTE_ON, .note = (uint8_t)(60 + k), .velocity = 100 };
        m->handle_event(state, &e);
    }
    static q31 l[64], r[64];
    for (int i = 0; i < 40; i++) {
        m->process(state, 0, 0, l, r, 64);
    }
    uint32_t idle = 0, strips = 0;
    for (int f = 0; f < 4; f++) {
        uint32_t t0 = jim_cycles();
        m->idle(state);
        idle += jim_cycles() - t0;
        t0 = jim_cycles();
        for (int s = 0; s < ROWS / STRIP; s++) {
            const jim_canvas c = { strip, W, STRIP, W, 0, s * STRIP, 0 };
            m->draw(state, &c);
        }
        strips += jim_cycles() - t0;
        m->process(state, 0, 0, l, r, 64); /* the gears turn: a new picture each frame */
    }
    jim_sim_puts("shapes | ");
    jim_sim_puts(what);
    jim_sim_puts(big ? ", art in big memory" : ", no big memory: drawn every strip");
    jim_sim_puts(" | cycles a frame ");
    jim_sim_put_u32((idle + strips) / 4);
    jim_sim_puts(" (idle ");
    jim_sim_put_u32(idle / 4);
    jim_sim_puts(", strips ");
    jim_sim_put_u32(strips / 4);
    jim_sim_puts(")\n");
}

int main(void)
{
    lines();
    static const q15 defaults[JIM_PARAM_COUNT] = { 14000, 12000, 10923, 0, 0, 0, 16000, 9000 };
    static const q15 everything[JIM_PARAM_COUNT] = { 32767, 32767, 27000, 32767, 32767, 0, 16000, 32767 };
    for (int big = 1; big >= 0; big--) {
        picture("gears, defaults, 8 notes", defaults, 8, big);
        picture("gears, everything on (6 gears, sub, grind, resonance), 8 notes", everything, 8, big);
    }
    return 0;
}
