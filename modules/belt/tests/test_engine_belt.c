/*
 * Belt (granular, prototype): a made-up sample in its big memory, notes and settings moving. Golden output, the same
 * at any block size (the grains keep state from frame to frame, so a split block must carry it), silent with no
 * sample, and in range.
 */
#include "jim/engines/belt.h"
#include "support/expression.h"
#include "support/test.h"

#define GOLDEN 0xd96b541du

#define RATE 44100u
#define SAMPLE_FRAMES RATE /* a second */
#define MAX_BLOCK 64u

static uint64_t state[2048];
static int16_t bulk[(12u * RATE + 1u)];

/* A second of a rising tone with a buzz on it: something whose position and pitch can be heard (and hashed). */
static void make_sample(void)
{
    uint32_t phase = 0, inc = 30000000u, noise = 1u;
    for (uint32_t i = 0; i < SAMPLE_FRAMES; i++) {
        phase += inc;
        inc += 600u;
        noise = noise * 1664525u + 1013904223u;
        const int32_t saw = (int32_t)(phase >> 18) - 8192;
        bulk[i] = (int16_t)(saw * 2 + ((int32_t)(noise >> 20) - 2048));
    }
}

typedef struct step {
    uint32_t frame;
    jim_event event;
} step;

#define ON(f, n) { (f), { .type = JIM_EVENT_NOTE_ON, .note = (n), .velocity = 100 } }
#define OFF(f, n) { (f), { .type = JIM_EVENT_NOTE_OFF, .note = (n) } }
#define PARAM(f, p, v) { (f), { .type = JIM_EVENT_PARAM, .param = (p), .value = (v) } }

/* Position, size, shape and variation moving under a chord; transpose and the filter at the end. */
static const step score[] = {
    ON(0, 60), ON(0, 64), PARAM(0, 1, 12000),
    PARAM(8000, 0, 16000), PARAM(16000, 4, 4000), ON(20000, 67),
    PARAM(30000, 4, 30000), PARAM(40000, 5, 20000), PARAM(50000, 1, 3000),
    OFF(60000, 60), OFF(60000, 64), OFF(60000, 67),
    ON(64000, 48), PARAM(64000, 6, 24000), PARAM(70000, 2, 14000), PARAM(70000, 3, 26000),
    OFF(90000, 48),
};
#define FRAMES 110000u

static uint32_t render(uint32_t block, int with_sample)
{
    const jim_module *m = &jim_engine_belt;
    for (unsigned i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    const jim_module_config config = { .max_frames = MAX_BLOCK, .bulk = bulk, .bulk_bytes = sizeof bulk };
    m->init(state, &config);
    if (with_sample) {
        m->load(state, 0, SAMPLE_FRAMES * 2u, 0);
    }
    q31 left[MAX_BLOCK], right[MAX_BLOCK];
    uint32_t hash = TEST_HASH_START, next = 0;
    for (uint32_t done = 0; done < FRAMES;) {
        while (next < sizeof score / sizeof score[0] && score[next].frame <= done) {
            m->handle_event(state, &score[next++].event);
        }
        uint32_t frames = FRAMES - done < block ? FRAMES - done : block;
        if (next < sizeof score / sizeof score[0] && score[next].frame - done < frames) {
            frames = score[next].frame - done; /* events at their exact frame */
        }
        m->process(state, 0, 0, left, right, frames);
        hash = test_hash_stereo(hash, left, right, frames);
        done += frames;
    }
    return hash;
}

static void test_golden_and_blocks(void)
{
    make_sample();
    const uint32_t hash = render(32, 1);
    if (hash != GOLDEN) {
        test_print("     belt hash ");
        test_print_hex(hash);
        test_print("\n");
    }
    CHECK(hash == GOLDEN);
    CHECK(render(7, 1) == hash);
#ifdef JIM_TEST_HOST
    CHECK(render(64, 1) == hash);
#endif
}

static void test_silent_without_sample(void)
{
    const uint32_t silent = render(32, 0);
    /* the hash of silence, the same length */
    uint32_t want = TEST_HASH_START;
    q31 zero[MAX_BLOCK] = { 0 };
    for (uint32_t done = 0; done < FRAMES; done += 1) {
        want = test_hash_stereo(want, zero, zero, 1);
    }
    CHECK(silent == want);
}

/* E326: per-note expression (docs/modules.md): a note with an id, pressed, swells (tests/support/expression.h). */
static void test_pressure(void)
{
    const jim_module *m = &jim_engine_belt;
    make_sample();
    for (unsigned i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    const jim_module_config config = { .max_frames = MAX_BLOCK, .bulk = bulk, .bulk_bytes = sizeof bulk };
    m->init(state, &config);
    m->load(state, 0, SAMPLE_FRAMES * 2u, 0);
    q31 peaks[3];
    CHECK(jim_test_pressure_swells(m, state, 60, peaks));
}

int main(void)
{
    test_print("test_engine_belt\n");
    RUN(test_golden_and_blocks);
    RUN(test_silent_without_sample);
    RUN_HOST(test_pressure);
    return test_summary();
}
