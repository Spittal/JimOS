/* Fabric (wavetable, prototype): its tables built into a buffer, notes with every setting moving. Golden output, the
 * same at any block size; silent without big memory. */
#include "jim/engines/fabric.h"
#include "support/expression.h"
#include "support/test.h"

#define GOLDEN 0x0574475au
#define MAX_BLOCK 64u

static uint64_t state[2048];
static uint64_t bulk[(5u * 8u * 7u * 256u * 2u + 7u * 256u * 4u) / 8u + 1u];

typedef struct step {
    uint32_t frame;
    jim_event event;
} step;

#define ON(f, n) { (f), { .type = JIM_EVENT_NOTE_ON, .note = (n), .velocity = 100 } }
#define OFF(f, n) { (f), { .type = JIM_EVENT_NOTE_OFF, .note = (n) } }
#define PARAM(f, p, v) { (f), { .type = JIM_EVENT_PARAM, .param = (p), .value = (v) } }

/* Every table, the position swept, the bend, spread and width, drift and fold; low and high notes. */
static const step score[] = {
    ON(0, 48), ON(0, 55), PARAM(4000, 1, 8000), PARAM(8000, 1, 20000), PARAM(12000, 1, 32767),
    PARAM(16000, 0, 8192), PARAM(20000, 2, 24000), PARAM(24000, 4, 4000), PARAM(28000, 0, 16384),
    PARAM(30000, 3, 26000), PARAM(32000, 7, 32767), OFF(36000, 48), OFF(36000, 55),
    ON(38000, 84), PARAM(38000, 0, 24576), PARAM(40000, 5, 30000), PARAM(46000, 6, 20000),
    ON(50000, 36), PARAM(52000, 0, 32767), PARAM(56000, 2, 0), OFF(60000, 84), OFF(62000, 36),
};
#define FRAMES 80000u

static uint32_t render(uint32_t block, int big)
{
    const jim_module *m = &jim_engine_fabric;
    for (unsigned i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    const jim_module_config config = { .max_frames = MAX_BLOCK, .bulk = big ? bulk : 0, .bulk_bytes = big ? sizeof bulk : 0 };
    m->init(state, &config);
    q31 left[MAX_BLOCK], right[MAX_BLOCK];
    uint32_t hash = TEST_HASH_START, next = 0;
    for (uint32_t done = 0; done < FRAMES;) {
        while (next < sizeof score / sizeof score[0] && score[next].frame <= done) {
            m->handle_event(state, &score[next++].event);
        }
        uint32_t frames = FRAMES - done < block ? FRAMES - done : block;
        if (next < sizeof score / sizeof score[0] && score[next].frame - done < frames) {
            frames = score[next].frame - done;
        }
        m->process(state, 0, 0, left, right, frames);
        hash = test_hash_stereo(hash, left, right, frames);
        done += frames;
    }
    return hash;
}

static void test_golden_and_blocks(void)
{
    const uint32_t hash = render(32, 1);
    if (hash != GOLDEN) {
        test_print("     fabric hash ");
        test_print_hex(hash);
        test_print("\n");
    }
    CHECK(hash == GOLDEN);
    CHECK(render(7, 1) == hash);
}

static void test_silent_without_tables(void)
{
    uint32_t want = TEST_HASH_START;
    q31 zero[1] = { 0 };
    for (uint32_t i = 0; i < FRAMES; i++) {
        want = test_hash_stereo(want, zero, zero, 1);
    }
    CHECK(render(32, 0) == want);
}

/* E326: per-note expression (docs/modules.md): a note with an id, pressed, swells (tests/support/expression.h). */
static void test_pressure(void)
{
    const jim_module *m = &jim_engine_fabric;
    for (unsigned i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    const jim_module_config config = { .max_frames = 64, .bulk = bulk, .bulk_bytes = sizeof bulk };
    m->init(state, &config);
    q31 peaks[3];
    CHECK(jim_test_pressure_swells(m, state, 60, peaks));
}

int main(void)
{
    test_print("test_engine_fabric\n");
    CHECK(jim_engine_fabric.state_size <= sizeof state);
    RUN(test_golden_and_blocks);
    RUN(test_silent_without_tables);
    RUN_HOST(test_pressure);
    return test_summary();
}
