/* Bricks (FM): golden output through the runner, the same at any block size; every stacking at full depth and
 * feedback stays in range; the state holds no pointers (test_relocate moves it). */
#include "jim/engines/bricks.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "support/expression.h"
#include "support/test.h"

#define GOLDEN_CHORDS 0x212a9955u
#define GOLDEN_BUILD 0x6e71db25u
#define GOLDEN_UNISON 0x4d8d80fau
#define MAX_BLOCK 64u

static uint64_t state_memory[2048];

#define MS(ms) ((uint32_t)((ms) * 441u / 10u))
#define ON(ms, n) { .frame = MS(ms), .type = JIM_EVENT_NOTE_ON, .note = (n), .velocity = 100 }
#define OFF(ms, n) { .frame = MS(ms), .type = JIM_EVENT_NOTE_OFF, .note = (n) }
#define PARAM(ms, p, v) { .frame = MS(ms), .type = JIM_EVENT_PARAM, .param = (p), .value = (v) }
#define CHOICE(i, n) ((q15)(((i) * 32767) / ((n) - 1)))

/* Building: each stacking in turn under a held chord, the depth and feedback up, detune, a bell's top ratio, the
 * modulators' envelope short and then long, and a note released over it all. */
static const jim_event build_events[] = {
    ON(0, 48), ON(0, 55), ON(0, 64),
    PARAM(300, 0, CHOICE(1, 6)), PARAM(500, 1, 22000), PARAM(600, 0, CHOICE(2, 6)), PARAM(800, 3, 30000),
    PARAM(900, 0, CHOICE(3, 6)), PARAM(1000, 7, CHOICE(2, 14)), PARAM(1100, 4, 32767), ON(1150, 72),
    PARAM(1200, 0, CHOICE(4, 6)), PARAM(1300, 2, CHOICE(5, 13)), PARAM(1400, 0, CHOICE(5, 6)),
    PARAM(1500, 5, 2000), PARAM(1500, 6, 0), ON(1550, 60), PARAM(1700, 0, CHOICE(0, 6)),
    OFF(1800, 48), OFF(1800, 55), OFF(1800, 64), OFF(1800, 72), OFF(1900, 60),
};
static const jim_scenario build = { "build", build_events, sizeof build_events / sizeof build_events[0], MS(3500) };

static uint32_t render_hash(const jim_scenario *scenario, uint32_t block, q31 *peak)
{
    jim_runner runner;
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_bricks, state_memory, sizeof state_memory, block, scenario->events,
                               scenario->event_count),
               JIM_RUNNER_OK);
    q31 left[MAX_BLOCK], right[MAX_BLOCK];
    uint32_t hash = TEST_HASH_START;
    for (uint32_t done = 0; done < scenario->frames; done += block) {
        const uint32_t frames = scenario->frames - done < block ? scenario->frames - done : block;
        jim_runner_render(&runner, left, right, frames);
        hash = test_hash_stereo(hash, left, right, frames);
        for (uint32_t i = 0; peak && i < frames; i++) {
            const q31 l = left[i] < 0 ? -left[i] : left[i], r = right[i] < 0 ? -right[i] : right[i];
            *peak = l > *peak ? l : *peak;
            *peak = r > *peak ? r : *peak;
        }
    }
    return hash;
}

static void check(const char *what, const jim_scenario *scenario, uint32_t want)
{
    const uint32_t hash = render_hash(scenario, 32, 0);
    if (hash != want) {
        test_print("     ");
        test_print(what);
        test_print(" hash ");
        test_print_hex(hash);
        test_print("\n");
    }
    CHECK(hash == want);
    CHECK(render_hash(scenario, 7, 0) == hash);
}

static void test_chords(void)
{
    check("chords", &jim_scenario_chords, GOLDEN_CHORDS);
}

static void test_build(void)
{
    check("build", &build, GOLDEN_BUILD);
}

/* Unison: four voices spread across the stereo field (the voices off the middle). */
static void test_unison(void)
{
    check("unison", &jim_scenario_unison, GOLDEN_UNISON);
}

/* Every stacking with everything up, a four-note chord: heard, and under full scale (no voice sum wraps). */
static void test_every_stacking(void)
{
    for (int a = 0; a < 6; a++) {
        const jim_event events[] = {
            PARAM(0, 0, CHOICE(a, 6)), PARAM(0, 1, 32767), PARAM(0, 3, 32767), PARAM(0, 4, 32767),
            PARAM(0, 6, 32767), PARAM(0, 7, 32767), ON(0, 36), ON(0, 48), ON(0, 55), ON(0, 64),
        };
        const jim_scenario loud = { "loud", events, sizeof events / sizeof events[0], MS(300) };
        q31 peak = 0;
        render_hash(&loud, 32, &peak);
        CHECK(peak > Q31_MAX / 64);  /* heard */
        CHECK(peak < Q31_MAX / 10 * 9); /* four voices of at most a quarter each, centred */
    }
}

/* E326: per-note expression (docs/modules.md): a note with an id, pressed, swells (tests/support/expression.h). */
static void test_pressure(void)
{
    const jim_module *m = &jim_engine_bricks;
    for (unsigned i = 0; i < sizeof state_memory / sizeof state_memory[0]; i++) {
        state_memory[i] = 0;
    }
    const jim_module_config config = { .max_frames = 64 };
    m->init(state_memory, &config);
    q31 peaks[3];
    CHECK(jim_test_pressure_swells(m, state_memory, 60, peaks));
}

int main(void)
{
    test_print("test_bricks\n");
    CHECK(jim_engine_bricks.state_size <= sizeof state_memory);
    RUN(test_chords);
    RUN(test_build);
    RUN(test_unison);
    RUN(test_every_stacking);
    RUN_HOST(test_pressure);
    return test_summary();
}
