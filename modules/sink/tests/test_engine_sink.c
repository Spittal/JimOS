/* sink: golden output through the runner, the same at any block size; its own scenario too, and every output sample
 * within full scale with no lasting offset. The golden hashes are the same on the Mac and in the Blackfin simulator; if
 * you change the sound on purpose, render it and listen first (jimos-render chords out.wav sink), then update the hash
 * and say why in the commit message. */
#include "jim/engines/sink.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "support/expression.h"
#include "support/test.h"

#define GOLDEN_CHORDS 0x9206ff6du
#define GOLDEN_SWEEP 0x87d2e58du
#define MAX_BLOCK 64u

static uint64_t state_memory[2048];

#define MS(ms) ((uint32_t)((ms) * 441u / 10u))
#define ON(ms, n) { .frame = MS(ms), .type = JIM_EVENT_NOTE_ON, .note = (n), .velocity = 100 }
#define OFF(ms, n) { .frame = MS(ms), .type = JIM_EVENT_NOTE_OFF, .note = (n) }
#define PARAM(ms, p, v) { .frame = MS(ms), .type = JIM_EVENT_PARAM, .param = (p), .value = (v) }

/* A sync sweep: the sync turned through its range on a held chord, the triangle, the master in, the sweep deep and
 * long, legato notes; then a high note, where the slave sits near the top of the pitch table. */
static const jim_event sweep_events[] = {
    PARAM(0, 0, 0), PARAM(0, 3, 0), ON(0, 48), ON(0, 55),
    PARAM(200, 0, 8000), PARAM(400, 0, 16000), PARAM(600, 0, 24000), PARAM(800, 0, 32767),
    PARAM(900, 1, 20000), PARAM(1000, 5, 24000), PARAM(1100, 6, 26000),
    OFF(1200, 48), OFF(1200, 55),
    PARAM(1300, 3, 32767), PARAM(1300, 4, 26000), PARAM(1300, 1, 32767), ON(1400, 40), ON(1700, 52), OFF(2100, 40),
    OFF(2100, 52), PARAM(2200, 0, 32767), ON(2300, 96), OFF(2700, 96),
};
static const jim_scenario sweep = { "sweep", sweep_events, sizeof sweep_events / sizeof sweep_events[0], MS(3300) };

typedef struct render {
    uint32_t hash;
    q31 peak;
    int32_t mean;  /* the left channel's mean over the render, in units of 2^-16: a lasting offset shows */
} render;

static render render_hash(const jim_scenario *scenario, uint32_t block)
{
    jim_runner runner;
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_sink, state_memory, sizeof state_memory, block, scenario->events,
                               scenario->event_count),
               JIM_RUNNER_OK);
    q31 left[MAX_BLOCK], right[MAX_BLOCK];
    render r = { TEST_HASH_START, 0, 0 };
    int32_t sum = 0;
    for (uint32_t done = 0; done < scenario->frames; done += block) {
        const uint32_t frames = scenario->frames - done < block ? scenario->frames - done : block;
        jim_runner_render(&runner, left, right, frames);
        r.hash = test_hash_stereo(r.hash, left, right, frames);
        for (uint32_t n = 0; n < frames; n++) {
            const q31 a = left[n] < 0 ? -left[n] : left[n];
            r.peak = a > r.peak ? a : r.peak;
            sum += left[n] >> 16;
        }
    }
    r.mean = sum / (int32_t)scenario->frames;
    return r;
}

static void check(const char *what, const jim_scenario *scenario, uint32_t want)
{
    const render r = render_hash(scenario, 32);
    if (r.hash != want) {
        test_print("     ");
        test_print(what);
        test_print(" hash ");
        test_print_hex(r.hash);
        test_print("\n");
    }
    CHECK(r.hash == want);
    CHECK(r.peak > (1 << 24));        /* it sounds */
    CHECK(r.peak < Q31_MAX);          /* and never reaches full scale */
    CHECK(r.mean < 64 && r.mean > -64); /* no offset: under -60 dB */
    CHECK(render_hash(scenario, 7).hash == r.hash);
#ifdef JIM_TEST_HOST
    CHECK(render_hash(scenario, 64).hash == r.hash);
#endif
}

static void test_chords(void)
{
    check("chords", &jim_scenario_chords, GOLDEN_CHORDS);
}

static void test_sweep(void)
{
    check("sweep", &sweep, GOLDEN_SWEEP);
}

/* E326: per-note expression (docs/modules.md): a note with an id, pressed, swells (tests/support/expression.h). */
static void test_pressure(void)
{
    const jim_module *m = &jim_engine_sink;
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
    test_print("test_engine_sink\n");
    CHECK(jim_engine_sink.state_size <= 1792u); /* the synth's fast share (docs/memory.md; E326: 1792) */
    RUN(test_chords);
    RUN(test_sweep);
    RUN_HOST(test_pressure);
    return test_summary();
}
