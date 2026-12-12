/* hottub: golden output through the runner, the same at any block size; its own scenario too, and every output sample
 * within full scale with no lasting offset. The golden hashes are the same on the Mac and in the Blackfin simulator; if
 * you change the sound on purpose, render it and listen first (jimos-render chords out.wav hottub), then update the hash
 * and say why in the commit message. */
#include "jim/engines/hottub.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "support/expression.h"
#include "support/test.h"

#define GOLDEN_CHORDS 0x622e66d1u
#define GOLDEN_LOFI 0x3679128du
#define MAX_BLOCK 64u

static uint64_t state_memory[2048];

#define MS(ms) ((uint32_t)((ms) * 441u / 10u))
#define ON(ms, n) { .frame = MS(ms), .type = JIM_EVENT_NOTE_ON, .note = (n), .velocity = 100 }
#define OFF(ms, n) { .frame = MS(ms), .type = JIM_EVENT_NOTE_OFF, .note = (n) }
#define PARAM(ms, p, v) { .frame = MS(ms), .type = JIM_EVENT_PARAM, .param = (p), .value = (v) }

/* A pad through the lo-fi: a chord swelling with the sub and drive in, the resonance up as the cutoff sweeps, the lo-fi
 * turned through its range (drift, wow, then the crush), released into its tail. */
static const jim_event lofi_events[] = {
    PARAM(0, 6, 20000), PARAM(0, 5, 24000), ON(0, 45), ON(0, 52), ON(0, 57), ON(0, 64),
    PARAM(300, 1, 28000), PARAM(500, 0, 6000), PARAM(800, 0, 26000), PARAM(1000, 3, 8000), PARAM(1300, 3, 20000),
    PARAM(1600, 3, 32767), PARAM(1800, 2, 32767), PARAM(1900, 1, 32767), PARAM(2000, 0, 32767),
    OFF(2200, 45), OFF(2200, 52), OFF(2200, 57), OFF(2200, 64),
};
static const jim_scenario lofi = { "lofi", lofi_events, sizeof lofi_events / sizeof lofi_events[0], MS(4200) };

typedef struct render {
    uint32_t hash;
    q31 peak;
    int32_t mean;  /* the left channel's mean over the render, in units of 2^-16: a lasting offset shows */
} render;

static render render_hash(const jim_scenario *scenario, uint32_t block)
{
    jim_runner runner;
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_hottub, state_memory, sizeof state_memory, block, scenario->events,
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

static void test_lofi(void)
{
    check("lofi", &lofi, GOLDEN_LOFI);
}

/* E326: per-note expression (docs/modules.md): a note with an id, pressed, swells (tests/support/expression.h). */
static void test_pressure(void)
{
    const jim_module *m = &jim_engine_hottub;
    for (unsigned i = 0; i < sizeof state_memory / sizeof state_memory[0]; i++) {
        state_memory[i] = 0;
    }
    const jim_module_config config = { .max_frames = 64 };
    m->init(state_memory, &config);
    q31 peaks[3];
    CHECK(jim_test_pressure_swells(m, state_memory, 60, peaks));
    uint32_t motion[2]; /* and its timbre opens the filter */
    CHECK(jim_test_timbre_brightens(m, state_memory, 48, motion));
}

int main(void)
{
    test_print("test_engine_hottub\n");
    CHECK(jim_engine_hottub.state_size <= 1792u); /* the synth's fast share (docs/memory.md; E326: 1792) */
    RUN(test_chords);
    RUN(test_lofi);
    RUN_HOST(test_pressure);
    return test_summary();
}
