/*
 * The sine engine through the runner: golden output, block-size invariance,
 * and the runner's refusal cases.
 *
 * The golden hash is the same on the Mac and in the Blackfin simulator; that
 * is the bit-exactness guarantee. If you change the sound on purpose, listen
 * to the new render first (build/host/jimos-render), then update
 * GOLDEN_CHORDS and say why in the commit message.
 */
#include "jim/engines/sine.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "support/test.h"

#define GOLDEN_CHORDS 0x85a389bdu

#define MAX_BLOCK 64u
#define STATE_WORDS 512u

static uint64_t state_memory[STATE_WORDS];

/* FNV-1a over every output sample, little-endian, left then right. */
static uint32_t render_hash(const jim_scenario *scenario, uint32_t block)
{
    jim_runner runner;
    jim_runner_status status = jim_runner_init(&runner, &jim_engine_sine, state_memory,
                                               sizeof state_memory, block,
                                               scenario->events, scenario->event_count);
    CHECK_EQ_I(status, JIM_RUNNER_OK);
    q31 left[MAX_BLOCK], right[MAX_BLOCK];
    uint32_t hash = TEST_HASH_START;
    for (uint32_t done = 0; done < scenario->frames; done += block) {
        uint32_t frames = scenario->frames - done < block ? scenario->frames - done : block;
        jim_runner_render(&runner, left, right, frames);
        hash = test_hash_stereo(hash, left, right, frames);
    }
    return hash;
}

static void test_state_fits(void)
{
    CHECK(jim_engine_sine.state_size <= sizeof state_memory);
}

static void test_golden(void)
{
    uint32_t hash = render_hash(&jim_scenario_chords, 32);
    if (hash != GOLDEN_CHORDS) {
        test_print("     chords hash ");
        test_print_hex(hash);
        test_print("\n");
    }
    CHECK(hash == GOLDEN_CHORDS);
}

/* Events land on exact frames, so the block size must not change one bit: the chords, and each play mode. */
static void test_block_size_invariance(void)
{
    static const jim_scenario *const modes[] = { &jim_scenario_mono_glide, &jim_scenario_legato, &jim_scenario_unison,
                                                 &jim_scenario_bend };
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        const uint32_t hash = render_hash(modes[i], 32);
        CHECK(render_hash(modes[i], 7) == hash);
        CHECK(render_hash(modes[i], 64) == hash);
    }
    uint32_t reference = render_hash(&jim_scenario_chords, 32);
    CHECK(render_hash(&jim_scenario_chords, 7) == reference);
    CHECK(render_hash(&jim_scenario_chords, 64) == reference);
}

static void test_runner_refusals(void)
{
    jim_runner runner;
    jim_module wrong_abi = jim_engine_sine;
    wrong_abi.abi_version = JIM_MODULE_ABI_VERSION + 1u;
    CHECK_EQ_I(jim_runner_init(&runner, &wrong_abi, state_memory, sizeof state_memory, 32, 0, 0),
               JIM_RUNNER_ABI_MISMATCH);
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_sine, state_memory, 4, 32, 0, 0),
               JIM_RUNNER_STATE_TOO_SMALL);
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_sine, (char *)state_memory + 1,
                               sizeof state_memory - 1, 32, 0, 0),
               JIM_RUNNER_STATE_MISALIGNED);
    jim_event unsorted[2] = { { .frame = 10, .type = JIM_EVENT_NOTE_ON, .note = 60 },
                              { .frame = 5, .type = JIM_EVENT_NOTE_OFF, .note = 60 } };
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_sine, state_memory, sizeof state_memory, 32,
                               unsorted, 2),
               JIM_RUNNER_EVENTS_UNSORTED);
}

int main(void)
{
    test_print("test_engine_sine\n");
    RUN(test_state_fits);
    RUN(test_runner_refusals);
    RUN(test_block_size_invariance);
    RUN(test_golden);
    return test_summary();
}
