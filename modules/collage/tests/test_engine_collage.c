/* Collage (cluster, prototype): golden output through the runner, the same at any block size; every setting moving. */
#include "jim/engines/collage.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "support/expression.h"
#include "support/test.h"

#define GOLDEN_CHORDS 0x163c30dfu
#define GOLDEN_TALK 0xcced6a5eu
#define GOLDEN_CHORDS_EVENTS 0x689bca21u /* E337: the same render to its last event and 100 ms */
#define MAX_BLOCK 64u

static uint64_t state_memory[2048];

#define MS(ms) ((uint32_t)((ms) * 441u / 10u))
#define ON(ms, n) { .frame = MS(ms), .type = JIM_EVENT_NOTE_ON, .note = (n), .velocity = 100 }
#define OFF(ms, n) { .frame = MS(ms), .type = JIM_EVENT_NOTE_OFF, .note = (n) }
#define PARAM(ms, p, v) { .frame = MS(ms), .type = JIM_EVENT_PARAM, .param = (p), .value = (v) }

/* Eight oscillators fading in, spread, the waves, energy and its rate, width, every chord, brightness. */
static const jim_event talk_events[] = {
    PARAM(0, 0, 32767), PARAM(0, 1, 20000), ON(0, 45), ON(0, 52), PARAM(300, 0, 20000), PARAM(600, 2, 0),
    PARAM(900, 2, 32767), PARAM(1200, 3, 26000), PARAM(1200, 7, 30000), PARAM(1400, 4, 32767), PARAM(1600, 5, 10923),
    PARAM(1900, 5, 21845), PARAM(2200, 5, 32767), PARAM(2300, 6, 8000), OFF(2600, 45), OFF(2600, 52),
};
static const jim_scenario talk = { "talk", talk_events, sizeof talk_events / sizeof talk_events[0], MS(3000) };

/* The hash of the first `upto` frames, at blocks of `block`; *at_events the hash after the scenario's last event
 * (EVENTS_END frames: a block is cut there, which the output doesn't depend on), if it renders that far. */
#define EVENTS_END MS(3100) /* jim_scenario_chords' last event is at 3000 ms; after it only the notes' release */
static uint32_t render_upto(const jim_scenario *scenario, uint32_t block, uint32_t upto, uint32_t *at_events)
{
    jim_runner runner;
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_collage, state_memory, sizeof state_memory, block, scenario->events,
                               scenario->event_count),
               JIM_RUNNER_OK);
    q31 left[MAX_BLOCK], right[MAX_BLOCK];
    uint32_t hash = TEST_HASH_START;
    for (uint32_t done = 0; done < upto;) {
        uint32_t frames = upto - done < block ? upto - done : block;
        frames = done < EVENTS_END && EVENTS_END - done < frames ? EVENTS_END - done : frames;
        jim_runner_render(&runner, left, right, frames);
        hash = test_hash_stereo(hash, left, right, frames);
        done += frames;
        if (done == EVENTS_END && at_events) {
            *at_events = hash;
        }
    }
    return hash;
}

static uint32_t render_hash(const jim_scenario *scenario, uint32_t block)
{
    return render_upto(scenario, block, scenario->frames, 0);
}

/* The golden at blocks of `block`: at 32, and at 7 (the same at any block size), each its own test so the
 * simulator's shards run them apart (E337: one shard took over 3 minutes under the suite's load). The chords at 7 are
 * rendered to their last event and its first 100 ms (GOLDEN_CHORDS_EVENTS, which the render at 32 checks on its way
 * to GOLDEN_CHORDS): every event at blocks of 7, without the release tail. */
static void check(const char *what, const jim_scenario *scenario, uint32_t want, uint32_t block)
{
    const uint32_t hash = render_hash(scenario, block);
    if (hash != want) {
        test_print("     ");
        test_print(what);
        test_print(" hash ");
        test_print_hex(hash);
        test_print("\n");
    }
    CHECK(hash == want);
}

static void test_chords(void)
{
    uint32_t at_events = 0;
    const uint32_t hash = render_upto(&jim_scenario_chords, 32, jim_scenario_chords.frames, &at_events);
    if (hash != GOLDEN_CHORDS || at_events != GOLDEN_CHORDS_EVENTS) {
        test_print("     chords hash ");
        test_print_hex(hash);
        test_print(", to its last event ");
        test_print_hex(at_events);
        test_print("\n");
    }
    CHECK(hash == GOLDEN_CHORDS);
    CHECK(at_events == GOLDEN_CHORDS_EVENTS);
}

static void test_chords_blocks(void)
{
    const uint32_t hash = render_upto(&jim_scenario_chords, 7, EVENTS_END, 0);
    if (hash != GOLDEN_CHORDS_EVENTS) {
        test_print("     chords at blocks of 7, to its last event, hash ");
        test_print_hex(hash);
        test_print("\n");
    }
    CHECK(hash == GOLDEN_CHORDS_EVENTS);
}

static void test_talk(void)
{
    check("talk", &talk, GOLDEN_TALK, 32);
}

static void test_talk_blocks(void)
{
    check("talk at blocks of 7", &talk, GOLDEN_TALK, 7);
}

/* E326: per-note expression (docs/modules.md): a note with an id, pressed, swells (tests/support/expression.h). */
static void test_pressure(void)
{
    const jim_module *m = &jim_engine_collage;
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
    test_print("test_engine_collage\n");
    CHECK(jim_engine_collage.state_size <= sizeof state_memory);
    RUN(test_chords);
    RUN(test_chords_blocks);
    RUN(test_talk);
    RUN(test_talk_blocks);
    RUN(test_pressure);
    return test_summary();
}
