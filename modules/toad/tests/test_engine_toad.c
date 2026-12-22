/* Toad (formant, prototype): golden output through the runner, the same at any block size; talking too. */
#include "jim/engines/toad.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "support/expression.h"
#include "support/test.h"

#define GOLDEN_CHORDS 0x6e4290d5u
#define GOLDEN_TALK 0xb47f2d85u
#define MAX_BLOCK 64u

static uint64_t state_memory[2048];

#define MS(ms) ((uint32_t)((ms) * 441u / 10u))
#define ON(ms, n) { .frame = MS(ms), .type = JIM_EVENT_NOTE_ON, .note = (n), .velocity = 100 }
#define OFF(ms, n) { .frame = MS(ms), .type = JIM_EVENT_NOTE_OFF, .note = (n) }
#define PARAM(ms, p, v) { .frame = MS(ms), .type = JIM_EVENT_PARAM, .param = (p), .value = (v) }

/* Talking, buzzing hard (the croak), a big toad on noise then a pulse, vibrato. */
static const jim_event talk_events[] = {
    PARAM(0, 4, 22000), PARAM(0, 2, 28000), PARAM(0, 3, 4000), PARAM(0, 7, 20000), ON(0, 45), ON(0, 52),
    PARAM(800, 6, 30000), PARAM(1400, 6, 8000), PARAM(1600, 1, 26000), PARAM(1800, 5, 30000),
    OFF(2200, 45), OFF(2200, 52),
};
static const jim_scenario talk = { "talk", talk_events, sizeof talk_events / sizeof talk_events[0], MS(3000) };

static uint32_t render_hash(const jim_scenario *scenario, uint32_t block)
{
    jim_runner runner;
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_toad, state_memory, sizeof state_memory, block, scenario->events,
                               scenario->event_count),
               JIM_RUNNER_OK);
    q31 left[MAX_BLOCK], right[MAX_BLOCK];
    uint32_t hash = TEST_HASH_START;
    for (uint32_t done = 0; done < scenario->frames; done += block) {
        const uint32_t frames = scenario->frames - done < block ? scenario->frames - done : block;
        jim_runner_render(&runner, left, right, frames);
        hash = test_hash_stereo(hash, left, right, frames);
    }
    return hash;
}

static void check(const char *what, const jim_scenario *scenario, uint32_t want)
{
    const uint32_t hash = render_hash(scenario, 32);
    if (hash != want) {
        test_print("     ");
        test_print(what);
        test_print(" hash ");
        test_print_hex(hash);
        test_print("\n");
    }
    CHECK(hash == want);
    CHECK(render_hash(scenario, 7) == hash);
}

static void test_chords(void)
{
    check("chords", &jim_scenario_chords, GOLDEN_CHORDS);
}

static void test_talk(void)
{
    check("talk", &talk, GOLDEN_TALK);
}

/* E326: per-note expression (docs/modules.md): a note with an id, pressed, swells (tests/support/expression.h). */
static void test_pressure(void)
{
    const jim_module *m = &jim_engine_toad;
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
    test_print("test_engine_toad\n");
    CHECK(jim_engine_toad.state_size <= sizeof state_memory);
    RUN(test_chords);
    RUN(test_talk);
    RUN_HOST(test_pressure);
    return test_summary();
}
