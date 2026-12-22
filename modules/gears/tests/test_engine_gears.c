/*
 * The gears engine through the runner: golden output, block-size invariance, the play modes, the grind (before and
 * after the filter, with the sub, across the shape's spans), and the runner's refusal cases.
 *
 * The golden hashes are the same on the Mac and in the Blackfin simulator; that is the bit-exactness guarantee. If
 * you change the sound on purpose, listen to the new render first (build/host/platform/host/jimos-render), then
 * update the hash and say why in the commit message.
 */
#include "jim/engines/gears.h"
#include "jim/gfx.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "support/expression.h"
#include "support/test.h"

#define GOLDEN_CHORDS 0xec9ac425u
/* The shared voice's play modes (jim/dsp/voice.h): mono with glide, legato, unison, bend and stop, in that order. */
#define GOLDEN_PLAY_MODES 0x7731bbe1u
#define GOLDEN_GRIND 0x67fbdcd5u
/* The screen (screen.c): its pixels, everything on, eight notes sounding. Look at it before changing this:
 * ./jimos screenshot out.png --do "press synth; ..." (its session, tests/ui/gears.jss, draws the same). */
#define GOLDEN_SCREEN 0xe1b4f7b1u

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

/* ---- The screen. ---- */

#define SCREEN_W 320
#define SCREEN_H 160
static jim_rgb565 screen_a[SCREEN_W * SCREEN_H], screen_b[SCREEN_W * SCREEN_H];
static uint64_t other_state[STATE_WORDS];

/* A state as the host leaves it: set up (`big`: no longer used; the core keeps the art), every parameter turned one a frame,
 * a second's frames, eight notes sounding a while; then two frames' idle(). */
static void screen_state(void *state, int big, const q15 *values)
{
    const jim_module *m = &jim_engine_gears;
    for (unsigned i = 0; i < STATE_WORDS; i++) {
        ((uint64_t *)state)[i] = 0;
    }
    (void)big;
    const jim_module_config config = { .max_frames = MAX_BLOCK };
    m->init(state, &config);
    for (uint8_t p = 0; p < JIM_PARAM_COUNT; p++) {
        const jim_event e = { .type = JIM_EVENT_PARAM, .param = p, .value = values[p] };
        m->handle_event(state, &e);
        m->idle(state);
    }
    static q31 left[MAX_BLOCK], right[MAX_BLOCK];
    for (uint32_t n = 0; n < JIM_SAMPLE_RATE; n += MAX_BLOCK) { /* a second: the last one turned stops showing its name */
        m->process(state, 0, 0, left, right, MAX_BLOCK);
    }
    for (int f = 0; f < 30; f++) {
        m->idle(state);
    }
    for (int k = 0; k < 8; k++) {
        const jim_event e = { .type = JIM_EVENT_NOTE_ON, .note = (uint8_t)(55 + 2 * k), .velocity = 100 };
        m->handle_event(state, &e);
    }
    for (int i = 0; i < 300; i++) {
        m->process(state, 0, 0, left, right, MAX_BLOCK);
    }
    m->idle(state); /* two frames: motion alone is drawn every other one */
    m->idle(state);
}

/* As the core (E170): the screen cleared, draw() written down as a list, played in strips of `strip` rows. */
static void draw_into(const void *state, jim_rgb565 *pixels, int strip)
{
    static uint16_t words[32768];
    jim_list list;
    const jim_canvas rec = jim_list_canvas(&list, words, sizeof words / sizeof words[0], SCREEN_W, SCREEN_H);
    jim_fill(&rec, 0, 0, SCREEN_W, SCREEN_H, JIM_BLACK);
    jim_engine_gears.draw(state, &rec);
    CHECK(!list.overflow);
    for (int y = 0; y < SCREEN_H; y += strip) {
        const jim_canvas c = { pixels + y * SCREEN_W, SCREEN_W, strip, SCREEN_W, 0, y, 0 };
        jim_list_play(&list, &c);
    }
}

static int same_screens(void)
{
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++) {
        if (screen_a[i] != screen_b[i]) {
            return 0;
        }
    }
    return 1;
}

static const q15 everything[JIM_PARAM_COUNT] = { 27000, 32767, 20000, 26000, 30000, 28000, 16000, 0 };

/* The art the core keeps, played in strips, is the same picture whatever the strips; and nothing below the art (the
 * bottom bar's rows) is touched. Golden: the same bits on the
 * host and the Blackfin. */
static void test_screen(void)
{
    screen_state(state_memory, 1, everything);
    screen_state(other_state, 0, everything);
    draw_into(state_memory, screen_a, 20);
    draw_into(other_state, screen_b, 20);
    CHECK(same_screens());
    draw_into(other_state, screen_b, SCREEN_H);
    CHECK(same_screens());
    int below = 0, lit = 0;
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++) {
        below |= i >= 136 * SCREEN_W && screen_a[i] != JIM_BLACK;
        lit += screen_a[i] != JIM_BLACK;
    }
    CHECK(!below);
    CHECK(lit > 3000);
    uint32_t hash = TEST_HASH_START;
    for (int i = 0; i < SCREEN_W * SCREEN_H; i += 2) {
        const int32_t pair = (int32_t)(screen_a[i] | (uint32_t)screen_a[i + 1] << 16);
        hash = test_hash_stereo(hash, &pair, &pair, 1);
    }
    check_hash("screen", hash, GOLDEN_SCREEN);
}

/* Sounding, the driver turns, and the screen asks to be redrawn; silent and still, it doesn't. */
static void test_screen_moves(void)
{
    static const q15 quiet[JIM_PARAM_COUNT] = { 10923, 14000, 9000, 0, 0, 12000, 16000, 0 };
    screen_state(state_memory, 1, quiet);
    CHECK(!jim_engine_gears.animating(state_memory)); /* E201: no audio since the frame: the driver hasn't turned */
    draw_into(state_memory, screen_a, 20);
    static q31 left[MAX_BLOCK], right[MAX_BLOCK];
    for (int i = 0; i < 200; i++) {
        jim_engine_gears.process(state_memory, 0, 0, left, right, MAX_BLOCK);
    }
    jim_engine_gears.idle(state_memory);
    jim_engine_gears.idle(state_memory); /* motion is drawn every other frame */
    draw_into(state_memory, screen_b, 20);
    CHECK(!same_screens());
    jim_engine_gears.process(state_memory, 0, 0, left, right, MAX_BLOCK);
    CHECK(jim_engine_gears.animating(state_memory)); /* turned since */
    const jim_event stop = { .type = JIM_EVENT_STOP };
    jim_engine_gears.handle_event(state_memory, &stop);
    for (int i = 0; i < 4000 && jim_engine_gears.animating(state_memory); i++) {
        jim_engine_gears.process(state_memory, 0, 0, left, right, MAX_BLOCK);
        jim_engine_gears.idle(state_memory);
    }
    CHECK(!jim_engine_gears.animating(state_memory));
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

/* E326: per-note expression (docs/modules.md): a note with an id, pressed, swells (tests/support/expression.h). */
static void test_pressure(void)
{
    const jim_module *m = &jim_engine_gears;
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
    test_print("test_engine_gears\n");
    RUN(test_state_fits);
    RUN(test_runner_refusals);
    RUN(test_golden);
    RUN(test_block_size_invariance);
    RUN(test_play_modes);
    RUN(test_grind);
    RUN(test_grind_level);
    RUN(test_screen);
    RUN(test_screen_moves);
    RUN_HOST(test_pressure);
    return test_summary();
}
