/*
 * trim's tests (docs/modules.md, "Testing"): a master secondary with a process() (E300). At the top the sound passes
 * as it came; turned down it glides to the level; golden, and the same whatever the host's block size. The same on
 * the Mac and in the Blackfin simulator.
 */
#include "jim/engines/trim.h"
#include "support/test.h"

#define GOLDEN 0x1875a96eu /* a triangle through the level turned to a half at frame 1001, 4096 frames */
#define FRAMES 4096u
#define TURN_AT 1001u /* a frame no block size aligns to */

static uint64_t memory[8];

static void *fresh(void)
{
    CHECK(jim_engine_trim.state_size <= sizeof memory);
    for (uint32_t i = 0; i < sizeof memory / sizeof memory[0]; i++) {
        memory[i] = 0;
    }
    const jim_module_config config = { .max_frames = 64u };
    jim_engine_trim.init(memory, &config);
    return memory;
}

/* The input: a triangle of 200 frames, the right side its opposite. */
static q31 triangle(uint32_t frame)
{
    const int32_t at = (int32_t)(frame % 200u);
    return ((at < 100 ? at : 200 - at) - 50) * 0x01000000;
}

/* The triangle through trim in place, in blocks of `block` frames, the level turned to a half at TURN_AT (a block is
 * split there, as the host does); the hash, and the last frame's left sample. */
static uint32_t render(uint32_t block, int turn, q31 *last)
{
    static q31 left[64], right[64];
    void *s = fresh();
    uint32_t hash = TEST_HASH_START;
    for (uint32_t done = 0; done < FRAMES;) {
        if (turn && done == TURN_AT) {
            const jim_event half = { .type = JIM_EVENT_PARAM, .param = TRIM_PARAM_LEVEL, .value = 16384 };
            jim_engine_trim.handle_event(s, &half);
        }
        uint32_t n = block;
        n = done < TURN_AT && done + n > TURN_AT ? TURN_AT - done : n;
        n = done + n > FRAMES ? FRAMES - done : n;
        for (uint32_t i = 0; i < n; i++) {
            left[i] = triangle(done + i);
            right[i] = -left[i];
        }
        jim_engine_trim.process(s, left, right, left, right, n);
        hash = test_hash_stereo(hash, left, right, n);
        *last = left[n - 1u];
        done += n;
    }
    return hash;
}

static void its_type(void)
{
    CHECK_EQ_I(jim_engine_trim.kind, JIM_MODULE_MASTER_SECONDARY);
    CHECK(jim_engine_trim.process != 0); /* a stage on the master's sound, not a page only */
    CHECK(jim_engine_trim.draw == 0);    /* its page is the kit's blocks, from its named parameter */
}

static void through_at_the_top(void)
{
    static q31 left[64], right[64];
    void *s = fresh();
    for (uint32_t i = 0; i < 64u; i++) {
        left[i] = triangle(i * 7u) + (q31)i;
        right[i] = -left[i];
    }
    jim_engine_trim.process(s, left, right, left, right, 64);
    for (uint32_t i = 0; i < 64u; i++) {
        CHECK_EQ_I(left[i], triangle(i * 7u) + (q31)i); /* bit for bit */
        CHECK_EQ_I(right[i], -(triangle(i * 7u) + (q31)i));
    }
}

static void golden_and_level(void)
{
    q31 last;
    CHECK_EQ_I(render(64, 1, &last), GOLDEN);
    const q31 in = triangle(FRAMES - 1u);
    CHECK(last >= in / 2 - 4 && last <= in / 2 + 4); /* settled at a half */
}

static void block_size_invariance(void)
{
    q31 last;
    const uint32_t whole = render(64, 1, &last);
    CHECK_EQ_I(render(49, 1, &last), whole);
    CHECK_EQ_I(render(1, 1, &last), whole);
}

int main(void)
{
    RUN(its_type);
    RUN(through_at_the_top);
    RUN(golden_and_level);
    RUN(block_size_invariance);
    return test_summary();
}
