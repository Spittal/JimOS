/*
 * Bricks (FM) in the Blackfin simulator: the audio, cycles a 32-frame block with 4 and 8 voices in each stacking (Gears'
 * held4 and held8 beside them, the yardstick), then its screen as the unit draws it (draw() written down as a list,
 * played into 20-row strips), cycles a frame while eight notes sound.
 *
 * Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model (docs/architecture.md); on
 * the unit compiled code in L1 matched them within 1 % (E11), drawing has run 1.3-1.5x them (docs/drawing.md).
 */
#include "jim/engines/bricks.h"
#include "jim/engines/gears.h"
#include "jim/gfx.h"
#include "jim/platform/sim.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"

#define BLOCK 32u
#define CORE_HZ 400000000u
#define BUDGET_PER_BLOCK ((uint32_t)(((uint64_t)CORE_HZ * BLOCK) / JIM_SAMPLE_RATE))

static uint64_t state_memory[2048];

#define CHOICE(i, n) ((q15)(((i) * 32767) / ((n) - 1)))
#define NOTE(n) { .frame = 0, .type = JIM_EVENT_NOTE_ON, .note = (n), .velocity = 100 }
/* Everything up: full depth, feedback, detune, a bell's top ratio. */
#define PARAMS(a)                                                                                                     \
    { .frame = 0, .type = JIM_EVENT_PARAM, .param = 0, .value = CHOICE(a, 6) },                                     \
        { .frame = 0, .type = JIM_EVENT_PARAM, .param = 1, .value = 32767 },                                        \
        { .frame = 0, .type = JIM_EVENT_PARAM, .param = 3, .value = 32767 },                                        \
        { .frame = 0, .type = JIM_EVENT_PARAM, .param = 4, .value = 32767 },                                        \
        { .frame = 0, .type = JIM_EVENT_PARAM, .param = 7, .value = CHOICE(2, 14) }
#define FOUR NOTE(48), NOTE(55), NOTE(60), NOTE(64)
#define EIGHT FOUR, NOTE(67), NOTE(71), NOTE(72), NOTE(76)
#define STACKING(a)                                                                                                   \
    static const jim_event four_##a[] = { PARAMS(a), FOUR };                                                         \
    static const jim_event eight_##a[] = { PARAMS(a), EIGHT };
STACKING(0)
static const jim_event none_0[] = { PARAMS(0) };
static const jim_event one_0[] = { PARAMS(0), NOTE(60) };
STACKING(1)
STACKING(2)
STACKING(3)
STACKING(4)
STACKING(5)

typedef struct bench_case {
    const jim_module *engine;
    const char *name;
    const jim_event *events;
    uint32_t event_count, voices;
} bench_case;

#define CASE(a, name)                                                                                                 \
    { &jim_engine_bricks, name " 4", four_##a, 9, 4 }, { &jim_engine_bricks, name " 8", eight_##a, 13, 8 }

static int bench(const bench_case *c)
{
    jim_runner runner;
    if (jim_runner_init(&runner, c->engine, state_memory, sizeof state_memory, BLOCK, c->events, c->event_count) !=
        JIM_RUNNER_OK) {
        jim_sim_puts("runner init failed\n");
        return 1;
    }
    q31 left[BLOCK], right[BLOCK];
    for (int i = 0; i < 128; i++) { /* past the attack */
        jim_runner_render(&runner, left, right, BLOCK);
    }
    uint32_t worst = 0;
    uint64_t total = 0;
    for (int i = 0; i < 200; i++) {
        const uint32_t start = jim_cycles();
        jim_runner_render(&runner, left, right, BLOCK);
        const uint32_t spent = jim_cycles() - start;
        total += spent;
        worst = spent > worst ? spent : worst;
    }
    const uint32_t mean = (uint32_t)(total / 200u);
    jim_sim_puts(c->engine->name);
    jim_sim_puts(" | ");
    jim_sim_puts(c->name);
    jim_sim_puts(" voices | block mean ");
    jim_sim_put_u32(mean);
    jim_sim_puts(" worst ");
    jim_sim_put_u32(worst);
    jim_sim_puts(" | a sample a voice ");
    jim_sim_put_u32((mean + BLOCK * c->voices / 2u) / (BLOCK * c->voices));
    jim_sim_puts(" | cpu/1000 ");
    jim_sim_put_u32((uint32_t)((uint64_t)mean * 1000u / BUDGET_PER_BLOCK));
    jim_sim_puts("\n");
    return 0;
}

#define W 320
#define H 160
#define STRIP 20
#define FRAMES 4u

static jim_rgb565 strip[W * STRIP] __attribute__((aligned(4)));
static uint16_t words[32768];

/* The screen with eight notes sounding, the stack (the tallest), everything up, a feedback loop and detune. */
static void bench_screen(void)
{
    const jim_module *m = &jim_engine_bricks;
    const jim_module_config config = { .max_frames = 64 };
    void *state = state_memory;
    m->init(state, &config);
    static const q15 everything[JIM_PARAM_COUNT] = { 0, 30000, CHOICE(4, 13), 26000, 20000, 20000, 24000,
                                                     CHOICE(13, 14) };
    for (uint8_t p = 0; p < JIM_PARAM_COUNT; p++) {
        const jim_event e = { .type = JIM_EVENT_PARAM, .param = p, .value = everything[p] };
        m->handle_event(state, &e);
    }
    q31 left[64], right[64];
    for (uint32_t n = 0; n < JIM_SAMPLE_RATE; n += 64) { /* a second: the words go */
        m->process(state, 0, 0, left, right, 64);
    }
    m->idle(state);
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
    jim_sim_puts("bricks screen | a frame, eight notes, list and 8 strips | cycles ");
    jim_sim_put_u32(total / FRAMES);
    jim_sim_puts(" | of it the list written ");
    jim_sim_put_u32(record / FRAMES);
    jim_sim_puts(" | list words ");
    jim_sim_put_u32(used);
    jim_sim_puts("\n");
}

int main(void)
{
    static const bench_case cases[] = {
        { &jim_engine_gears, "held 4", 0, 0, 4 }, { &jim_engine_gears, "held 8", 0, 0, 8 },
        { &jim_engine_bricks, "silent 0", none_0, 5, 1 }, { &jim_engine_bricks, "stack 1", one_0, 6, 1 },
        CASE(0, "stack"), CASE(1, "branch"), CASE(2, "3 into 1"), CASE(3, "2 + 2"), CASE(4, "1 into 3"),
        CASE(5, "parallel"),
    };
    jim_sim_puts("cycles a 32-frame block, past the attack; budget/block ");
    jim_sim_put_u32(BUDGET_PER_BLOCK);
    jim_sim_puts("\n");
    int failed = 0;
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        bench_case c = cases[i];
        if (!c.events) { /* Gears: the shared scenarios */
            const jim_scenario *s = c.voices == 4 ? &jim_scenario_held4 : &jim_scenario_held8;
            c.events = s->events;
            c.event_count = s->event_count;
        }
        failed |= bench(&c);
    }
    bench_screen();
    return failed;
}
