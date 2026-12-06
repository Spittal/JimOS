/*
 * The gears engine through the runner: golden output, block-size invariance, the play modes, the grind (before and
 * after the filter, with the sub, across the shape's spans), and the runner's refusal cases.
 *
 * The golden hashes are the same on the Mac and in the Blackfin simulator; that is the bit-exactness guarantee. If
 * you change the sound on purpose, listen to the new render first (build/host/platform/host/jimos-render), then
 * update the hash and say why in the commit message.
 */
#include "jim/engines/gears.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "support/test.h"

#define GOLDEN_CHORDS 0x5f887cd0u
/* The shared voice's play modes (jim/dsp/voice.h): mono with glide, legato, unison, bend and stop, in that order. */
#define GOLDEN_PLAY_MODES 0xf61b8839u
#define GOLDEN_GRIND 0xebd40d3eu

#define MAX_BLOCK 64u
#define STATE_WORDS 2048u

static uint64_t state_memory[STATE_WORDS];

#define MS(ms) ((uint32_t)((ms) * 441u / 10u))
#define ON(ms, n) { .frame = MS(ms), .type = JIM_EVENT_NOTE_ON, .note = (n), .velocity = 100 }
#define OFF(ms, n) { .frame = MS(ms), .type = JIM_EVENT_NOTE_OFF, .note = (n) }
#define PARAM(ms, p, v) { .frame = MS(ms), .type = JIM_EVENT_PARAM, .param = (p), .value = (v) }

/* Grind before the filter, then after it; the sub in; the shape through its three spans (sine to saw, saw to square,
 * square to the narrowest pulse) while a chord sounds and dies away, so the backlash hears loud and quiet. */
static const jim_event grind_events[] = {
    PARAM(0, 3, 22000), PARAM(0, 4, 16000), PARAM(0, 0, 0),
    ON(0, 43), ON(0, 50), ON(0, 55),
    PARAM(300, 0, 8000), PARAM(600, 0, 16000), PARAM(900, 0, 26000), PARAM(1200, 0, 32767),
    OFF(1400, 43), OFF(1400, 50), OFF(1400, 55),
    PARAM(2000, 7, 32767), PARAM(2000, 0, 10923), PARAM(2000, 5, 24000),
    ON(2000, 36), ON(2000, 48),
    PARAM(2400, 3, 32767), PARAM(2700, 2, 20000),
    OFF(2900, 36), OFF(2900, 48),
};
static const jim_scenario grind_scenario = { "grind", grind_events, sizeof grind_events / sizeof grind_events[0],
                                             MS(3600) };

/* FNV-1a over every output sample, little-endian, left then right. */
static uint32_t render_hash(const jim_module *engine, const jim_scenario *scenario, uint32_t block)
{
    jim_runner runner;
    jim_runner_status status = jim_runner_init(&runner, engine, state_memory, sizeof state_memory, block,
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

static void check_hash(const char *what, uint32_t got, uint32_t want)
{
    if (got != want) {
        test_print("     ");
        test_print(what);
        test_print(" hash ");
        test_print_hex(got);
        test_print("\n");
    }
    CHECK(got == want);
}

static void test_state_fits(void)
{
    CHECK(jim_engine_gears.state_size <= sizeof state_memory);
}

/* Golden output at 32 frames a block. */
static void test_golden(void)
{
    check_hash("chords", render_hash(&jim_engine_gears, &jim_scenario_chords, 32), GOLDEN_CHORDS);
}

/* Events land on exact frames and control ticks sit on an absolute grid, so any block size gives the golden's bits.
 * The simulator checks the hardest split (7 frames, never aligned to the 32-frame tick); the host 64 as well. */
static void test_block_size_invariance(void)
{
    CHECK(render_hash(&jim_engine_gears, &jim_scenario_chords, 7) == GOLDEN_CHORDS);
#ifdef JIM_TEST_HOST
    CHECK(render_hash(&jim_engine_gears, &jim_scenario_chords, 64) == GOLDEN_CHORDS);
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
        const uint32_t hash = render_hash(&jim_engine_gears, modes[i], 32);
        combined = test_hash_stereo(combined, (const int32_t *)&hash, (const int32_t *)&hash, 1);
#ifndef JIM_TEST_HOST
        if (i > 0) {
            continue;
        }
#endif
        CHECK(render_hash(&jim_engine_gears, modes[i], 7) == hash);
    }
    check_hash("play modes", combined, GOLDEN_PLAY_MODES);
}

/* The grind and the sub, before and after the filter, every span of the shape: golden, and block-size invariant (the
 * backlash keeps state from sample to sample, so a split block must carry it). */
static void test_grind(void)
{
    const uint32_t hash = render_hash(&jim_engine_gears, &grind_scenario, 32);
    check_hash("grind", hash, GOLDEN_GRIND);
    CHECK(render_hash(&jim_engine_gears, &grind_scenario, 7) == hash);
}

/* Grind at its top stays within full scale and doesn't get louder than the clean voice by more than the clip's
 * knee allows: the peak of one held note, clean against ground hard. */
static q31 peak_of(q15 grind)
{
    const jim_event events[] = { PARAM(0, 3, grind), ON(0, 48) };
    const jim_scenario held = { "held", events, 2, MS(400) };
    jim_runner runner;
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_gears, state_memory, sizeof state_memory, 32, held.events,
                               held.event_count),
               JIM_RUNNER_OK);
    q31 left[32], right[32], peak = 0;
    for (uint32_t done = 0; done < held.frames; done += 32) {
        jim_runner_render(&runner, left, right, 32);
        for (unsigned i = 0; i < 32; i++) {
            const q31 a = left[i] < 0 ? -left[i] : left[i], b = right[i] < 0 ? -right[i] : right[i];
            peak = a > peak ? a : peak;
            peak = b > peak ? b : peak;
        }
    }
    return peak;
}

static void test_grind_level(void)
{
    const q31 clean = peak_of(0), ground = peak_of(Q15_MAX);
    CHECK(clean > 0);
    CHECK(ground > clean / 4);     /* still sounds */
    CHECK(ground < clean * 2);     /* not much louder: the output is brought back by 1 / drive */
}

static void test_runner_refusals(void)
{
    jim_runner runner;
    jim_module wrong_abi = jim_engine_gears;
    wrong_abi.abi_version = JIM_MODULE_ABI_VERSION + 1u;
    CHECK_EQ_I(jim_runner_init(&runner, &wrong_abi, state_memory, sizeof state_memory, 32, 0, 0),
               JIM_RUNNER_ABI_MISMATCH);
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_gears, state_memory, 4, 32, 0, 0), JIM_RUNNER_STATE_TOO_SMALL);
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_gears, (char *)state_memory + 1, sizeof state_memory - 1, 32, 0,
                               0),
               JIM_RUNNER_STATE_MISALIGNED);
}

int main(void)
{
    test_print("test_engine_gears\n");
    RUN(test_state_fits);
    RUN(test_runner_refusals);
    RUN(test_golden);
    RUN(test_block_size_invariance);
    RUN(test_play_modes);
    RUN(test_grind);
    RUN(test_grind_level);
    return test_summary();
}
