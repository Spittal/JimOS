/*
 * The sub engine through the runner: golden output, block-size invariance,
 * and the runner's refusal cases.
 *
 * The golden hash is the same on the Mac and in the Blackfin simulator; that
 * is the bit-exactness guarantee. If you change the sound on purpose, listen
 * to the new render first (build/host/jimos-render), then update
 * GOLDEN_CHORDS and say why in the commit message.
 */
#include "jim/engines/sub.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "support/test.h"

#define GOLDEN_CHORDS 0x327f3ea7u
#define GOLDEN_CHORDS_BLEP4 0xbfc08a9eu /* jim_engine_sub_blep4 (E13) */

#define MAX_BLOCK 64u
#define STATE_WORDS 2048u

static uint64_t state_memory[STATE_WORDS];

/* FNV-1a over every output sample, little-endian, left then right. */
static uint32_t hash_block(uint32_t hash, const q31 *left, const q31 *right, uint32_t frames)
{
    for (uint32_t n = 0; n < frames; n++) {
        uint32_t samples[2] = { (uint32_t)left[n], (uint32_t)right[n] };
        for (int c = 0; c < 2; c++) {
            for (int byte = 0; byte < 4; byte++) {
                hash ^= (samples[c] >> (8 * byte)) & 0xFFu;
                hash *= 16777619u;
            }
        }
    }
    return hash;
}

static uint32_t render_hash(const jim_engine *engine, const jim_scenario *scenario, uint32_t block)
{
    jim_runner runner;
    jim_runner_status status = jim_runner_init(&runner, engine, state_memory,
                                               sizeof state_memory, block,
                                               scenario->events, scenario->event_count);
    CHECK_EQ_I(status, JIM_RUNNER_OK);
    q31 left[MAX_BLOCK], right[MAX_BLOCK];
    uint32_t hash = 2166136261u;
    for (uint32_t done = 0; done < scenario->frames; done += block) {
        uint32_t frames = scenario->frames - done < block ? scenario->frames - done : block;
        jim_runner_render(&runner, left, right, frames);
        hash = hash_block(hash, left, right, frames);
    }
    return hash;
}

static void test_state_fits(void)
{
    CHECK(jim_engine_sub.state_size <= sizeof state_memory);
}

/*
 * Golden output, then block-size invariance against the same render: events
 * land on exact frames and control ticks sit on an absolute grid, so the
 * block size must not change one bit. The simulator runs this engine about
 * 100x slower than the host, so there it checks the hardest split (7 frames,
 * never aligned to the 32-frame tick) and leaves 64 to the host.
 */
static void test_golden_and_block_size_invariance(void)
{
    uint32_t reference = render_hash(&jim_engine_sub, &jim_scenario_chords, 32);
    if (reference != GOLDEN_CHORDS) {
        test_print("     chords hash ");
        test_print_hex(reference);
        test_print("\n");
    }
    CHECK(reference == GOLDEN_CHORDS);
    CHECK(render_hash(&jim_engine_sub, &jim_scenario_chords, 7) == reference);
#ifdef JIM_TEST_HOST
    CHECK(render_hash(&jim_engine_sub, &jim_scenario_chords, 64) == reference);
#endif
}

/* The 4-point variant: golden everywhere, block-size invariance on the host (simulator time). */
static void test_blep4_golden(void)
{
    uint32_t reference = render_hash(&jim_engine_sub_blep4, &jim_scenario_chords, 32);
    if (reference != GOLDEN_CHORDS_BLEP4) {
        test_print("     blep4 chords hash ");
        test_print_hex(reference);
        test_print("\n");
    }
    CHECK(reference == GOLDEN_CHORDS_BLEP4);
#ifdef JIM_TEST_HOST
    CHECK(render_hash(&jim_engine_sub_blep4, &jim_scenario_chords, 7) == reference);
    CHECK(render_hash(&jim_engine_sub_blep4, &jim_scenario_chords, 64) == reference);
#endif
}

static void test_runner_refusals(void)
{
    jim_runner runner;
    jim_engine wrong_abi = jim_engine_sub;
    wrong_abi.abi_version = JIM_ENGINE_ABI_VERSION + 1u;
    CHECK_EQ_I(jim_runner_init(&runner, &wrong_abi, state_memory, sizeof state_memory, 32, 0, 0),
               JIM_RUNNER_ABI_MISMATCH);
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_sub, state_memory, 4, 32, 0, 0),
               JIM_RUNNER_STATE_TOO_SMALL);
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_sub, (char *)state_memory + 1,
                               sizeof state_memory - 1, 32, 0, 0),
               JIM_RUNNER_STATE_MISALIGNED);
    jim_event unsorted[2] = { { .frame = 10, .type = JIM_EVENT_NOTE_ON, .note = 60 },
                              { .frame = 5, .type = JIM_EVENT_NOTE_OFF, .note = 60 } };
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_sub, state_memory, sizeof state_memory, 32,
                               unsorted, 2),
               JIM_RUNNER_EVENTS_UNSORTED);
}

int main(void)
{
    test_print("test_engine_sub\n");
    RUN(test_state_fits);
    RUN(test_runner_refusals);
    RUN(test_golden_and_block_size_invariance);
    RUN(test_blep4_golden);
    return test_summary();
}
