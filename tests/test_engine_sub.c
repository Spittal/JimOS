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

#define GOLDEN_CHORDS 0x9d8b811eu
#define GOLDEN_CHORDS_BLEP4 0x6aad857bu /* jim_engine_sub_blep4 (E13) */
/* The shared voice's play modes (jim/dsp/voice.h): mono with glide, legato, unison, bend and stop, in that order. */
#define GOLDEN_PLAY_MODES 0xe31ef29du

#define MAX_BLOCK 64u
#define STATE_WORDS 2048u

static uint64_t state_memory[STATE_WORDS];

/* FNV-1a over every output sample, little-endian, left then right. */
static uint32_t render_hash(const jim_module *engine, const jim_scenario *scenario, uint32_t block)
{
    jim_runner runner;
    jim_runner_status status = jim_runner_init(&runner, engine, state_memory,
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
    CHECK(jim_engine_sub.state_size <= sizeof state_memory);
}

/*
 * Golden output, then block-size invariance against the same render: events
 * land on exact frames and control ticks sit on an absolute grid, so the
 * block size must not change one bit. The simulator runs this engine about
 * 100x slower than the host, so there it checks the hardest split (7 frames,
 * never aligned to the 32-frame tick) and leaves 64 to the host.
 */
static void test_golden(void)
{
    uint32_t reference = render_hash(&jim_engine_sub, &jim_scenario_chords, 32);
    if (reference != GOLDEN_CHORDS) {
        test_print("     chords hash ");
        test_print_hex(reference);
        test_print("\n");
    }
    CHECK(reference == GOLDEN_CHORDS);
}

/* Events and blocks: any block size gives the golden's bits (a run of its own: each render is long in the
 * Blackfin simulator, so the golden and this run side by side). */
static void test_block_size_invariance(void)
{
    CHECK(render_hash(&jim_engine_sub, &jim_scenario_chords, 7) == GOLDEN_CHORDS);
#ifdef JIM_TEST_HOST
    CHECK(render_hash(&jim_engine_sub, &jim_scenario_chords, 64) == GOLDEN_CHORDS);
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

/* Each play mode's scenario: one hash for the four, and each the same at 7 frames a block (the simulator checks the
 * first, the host all of them). */
static void test_play_modes(void)
{
    static const jim_scenario *const modes[] = { &jim_scenario_mono_glide, &jim_scenario_legato, &jim_scenario_unison,
                                                 &jim_scenario_bend };
    uint32_t combined = TEST_HASH_START;
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        const uint32_t hash = render_hash(&jim_engine_sub, modes[i], 32);
        combined = test_hash_stereo(combined, (const int32_t *)&hash, (const int32_t *)&hash, 1);
#ifndef JIM_TEST_HOST
        if (i > 0) {
            continue;
        }
#endif
        CHECK(render_hash(&jim_engine_sub, modes[i], 7) == hash);
    }
    if (combined != GOLDEN_PLAY_MODES) {
        test_print("     play modes hash ");
        test_print_hex(combined);
        test_print("\n");
    }
    CHECK(combined == GOLDEN_PLAY_MODES);
}

static void test_runner_refusals(void)
{
    jim_runner runner;
    jim_module wrong_abi = jim_engine_sub;
    wrong_abi.abi_version = JIM_MODULE_ABI_VERSION + 1u;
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
    RUN(test_golden);
    RUN(test_block_size_invariance);
    RUN(test_blep4_golden);
    RUN(test_play_modes);
    return test_summary();
}
