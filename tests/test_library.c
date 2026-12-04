/*
 * The library input module (ADR 0009): browsing a sample library (a fake one here, in memory, as config->samples),
 * loading the chosen sample in idle(), playing it into the input channel (rising and fading so it never clicks),
 * pitch, loop, the host's request for the sampler, the screen, and block-size invariance.
 */
#include "jim/engines/library.h"
#include "jim/gfx.h"
#include "jim/ui.h"
#include "support/test.h"

static uint64_t state[128];
static uint64_t bulk[(JIM_LIBRARY_CAPACITY * 2u + 64u) / 8u];

/* The fake library: three samples, a constant, a ramp, and a 441 Hz square; "reads" count how often it was read. */
#define FAKE 3u
static const char *const fake_names[FAKE] = { "kick", "ramp", "square" };
static const uint32_t fake_frames[FAKE] = { 2000, 4000, 44100 };
static uint32_t reads, fake_count = FAKE;

static int16_t fake_value(uint32_t which, uint32_t n)
{
    return which == 0u ? 8000 : which == 1u ? (int16_t)(n * 8u) : (n / 50u) % 2u ? 10000 : -10000;
}

static uint32_t lib_count(void)
{
    return fake_count;
}

static int lib_name(uint32_t i, char *out, uint32_t max)
{
    if (i >= fake_count) {
        return -1;
    }
    jim_str_copy(out, (int)max, fake_names[i]);
    return 0;
}

static int32_t lib_read(uint32_t i, void *into, uint32_t max_bytes)
{
    if (i >= fake_count) {
        return -1;
    }
    reads++;
    int16_t *d = into;
    uint32_t n = 0;
    for (; n < fake_frames[i] && 2u * (n + 1u) <= max_bytes; n++) {
        d[n] = fake_value(i, n);
    }
    return (int32_t)(2u * n);
}

static uint32_t lib_bytes(uint32_t i)
{
    return i < fake_count ? 44u + 2u * fake_frames[i] : 0u;
}

static const jim_samples fake = { lib_count, lib_name, lib_read, lib_bytes };

#define LONG 50000u
static q31 out_l[LONG], out_r[LONG];

static void fresh_with(const jim_samples *samples)
{
    for (uint32_t i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    reads = 0;
    fake_count = FAKE;
    jim_module_config config = { .max_frames = 64, .bulk = bulk, .bulk_bytes = jim_engine_library.bulk_size,
                                 .samples = samples };
    jim_engine_library.init(state, &config);
}

static void send(uint8_t type, uint8_t param, q15 value)
{
    jim_event e = { .type = type, .param = param, .value = value };
    jim_engine_library.handle_event(state, &e);
}

static void run_block(uint32_t frames, uint32_t block)
{
    for (uint32_t done = 0; done < frames; done += block) {
        uint32_t n = frames - done < block ? frames - done : block;
        jim_engine_library.process(state, 0, 0, out_l + done, out_r + done, n);
    }
}

static void run(uint32_t frames)
{
    run_block(frames, 64);
}

static void test_descriptor(void)
{
    const jim_module *m = &jim_engine_library;
    CHECK_EQ_I(m->abi_version, JIM_MODULE_ABI_VERSION);
    CHECK_EQ_I(m->kind, JIM_MODULE_INPUT);
    CHECK(m->state_size <= sizeof state);
    CHECK(m->bulk_size <= sizeof bulk);
    CHECK(m->choices[JIM_LIBRARY_LOOP] != 0);
    for (unsigned p = 0; p < JIM_ENCODERS; p++) {
        CHECK(m->params[p].name != 0);
    }
}

/* Choosing a sample loads it (once) and plays it from the start: up over 64 frames, then the sample at full level,
 * then down over its last 64, then silence. */
static void test_load_and_play(void)
{
    fresh_with(&fake);
    run(256);
    CHECK_EQ_I(out_l[100], 0); /* nothing loaded until idle() */
    jim_engine_library.idle(state);
    CHECK_EQ_I(reads, 1);
    jim_engine_library.idle(state);
    CHECK_EQ_I(reads, 1);
    CHECK_EQ_I(jim_library_loaded(state), 0);
    CHECK_EQ_I(jim_library_length(state), 2000);
    run(3000);
    CHECK(out_l[0] == 0 && out_l[30] > 0 && out_l[30] < out_l[70]);
    /* steady: 8000 x 32767 x 2 at full level (the gain's ramp lands within a few steps of it) */
    const int32_t full = 8000 * 32767 * 2;
    CHECK(out_l[1000] > full - 8000 * 4 && out_l[1000] <= full);
    CHECK_EQ_I(out_r[1000], out_l[1000]);
    CHECK(out_l[1990] < out_l[1900]); /* the fade */
    CHECK_EQ_I(out_l[2100], 0);
    CHECK(!jim_library_playing(state));
    send(JIM_EVENT_TAP, 0, 0); /* blue click: again */
    run(1000);
    CHECK(out_l[500] > full - 8000 * 4);
}

/* Orange scrolls (clamped to the list); resting on another sample loads and auditions it. */
static void test_scroll(void)
{
    fresh_with(&fake);
    jim_engine_library.idle(state);
    send(JIM_EVENT_TURN, JIM_LIBRARY_PICK, 1);
    CHECK_EQ_I(jim_library_selected(state), 1);
    jim_engine_library.idle(state);
    CHECK_EQ_I(jim_library_loaded(state), 1);
    CHECK_EQ_I(jim_library_length(state), 4000);
    send(JIM_EVENT_TURN, JIM_LIBRARY_PICK, 10);
    CHECK_EQ_I(jim_library_selected(state), 2);
    send(JIM_EVENT_TURN, JIM_LIBRARY_PICK, -10);
    CHECK_EQ_I(jim_library_selected(state), 0);
}

/* Pitch: the square an octave up has twice the crossings; loop: it keeps going past its end. */
static void test_pitch_and_loop(void)
{
    fresh_with(&fake);
    jim_engine_library.idle(state); /* the list's length comes with the first idle() */
    send(JIM_EVENT_TURN, JIM_LIBRARY_PICK, 2);
    jim_engine_library.idle(state);
    send(JIM_EVENT_TURN, JIM_LIBRARY_PITCH, 12);
    run(22050);
    unsigned rising = 0;
    for (uint32_t n = 1; n < 22050; n++) {
        rising += out_l[n - 1] < 0 && out_l[n] >= 0;
    }
    CHECK(rising >= 439 && rising <= 441); /* 441 Hz doubled, for half a second */
    CHECK_EQ_I(out_l[22049], 0);           /* the second's sample, twice as fast, ended */
    send(JIM_EVENT_TURN, JIM_LIBRARY_PITCH, -12);
    send(JIM_EVENT_PARAM, JIM_LIBRARY_LOOP, Q15_MAX);
    run(LONG);
    CHECK(out_l[LONG - 100] != 0);
    CHECK(jim_library_playing(state));
    send(JIM_EVENT_STOP, 0, 0);
    run(64);
    CHECK_EQ_I(out_l[10], 0);
}

/* The orange click asks the host to load the sample into the sampler on screen, once. */
static void test_request(void)
{
    fresh_with(&fake);
    send(JIM_EVENT_TAP, 3, 0);
    CHECK_EQ_I(jim_library_take_request(state), -1); /* nothing loaded yet */
    jim_engine_library.idle(state);
    send(JIM_EVENT_TURN, JIM_LIBRARY_PICK, 1);
    jim_engine_library.idle(state);
    send(JIM_EVENT_TAP, 3, 0);
    CHECK_EQ_I(jim_library_take_request(state), 1);
    CHECK_EQ_I(jim_library_take_request(state), -1);
}

/* The level halves it; the same output at every block size. */
static void test_level_and_blocks(void)
{
    fresh_with(&fake);
    jim_engine_library.idle(state);
    send(JIM_EVENT_TURN, JIM_LIBRARY_PICK, 1);
    jim_engine_library.idle(state);
    send(JIM_EVENT_PARAM, JIM_LIBRARY_LEVEL, Q15_MAX / 2);
    run_block(5000, 64);
    uint32_t h64 = test_hash_stereo(TEST_HASH_START, out_l, out_r, 5000);
    CHECK(out_l[3000] > 3000 * 8 * 16383 * 2 - 100000 && out_l[3000] < 3000 * 8 * 16383 * 2 + 100000);
    static const uint32_t blocks[] = { 1, 7, 33, 128 };
    for (unsigned b = 0; b < 4; b++) {
        send(JIM_EVENT_TAP, 0, 0);
        run_block(5000, blocks[b]);
        CHECK_EQ_I(test_hash_stereo(TEST_HASH_START, out_l, out_r, 5000), h64);
    }
}

/* ---- the screen ---- */

static jim_rgb565 pixels[320 * 160];

static const char *drawn(const char *what)
{
    const jim_canvas c = { pixels, 320, 160, 320, 0, 0 };
    jim_engine_library.idle(state);
    jim_ui_begin();
    jim_engine_library.draw(state, &c);
    const jim_ui_item *item = jim_ui_find(what);
    return item ? item->value : "";
}

static int text_is(const char *got, const char *want)
{
    if (!jim_str_equal(got, want)) {
        test_print("     got ");
        test_print(got);
        test_print(", wanted ");
        test_print(want);
        test_print("\n");
        return 0;
    }
    return 1;
}

static void test_screen(void)
{
    fresh_with(0);
    CHECK(text_is(drawn("empty"), "no samples"));
    fresh_with(&fake);
    fake_count = 0;
    CHECK(text_is(drawn("empty"), "no samples"));
    fake_count = FAKE;
    CHECK(text_is(drawn("list.selected"), "kick"));
    CHECK(text_is(drawn("list.rows"), "3"));
    CHECK(text_is(drawn("list.value"), "5 kB")); /* 4,044 bytes, rounded up: its size (the owner: shown in the browser) */
    send(JIM_EVENT_TURN, JIM_LIBRARY_PICK, 2);
    CHECK(text_is(drawn("list.selected"), "square"));
}

int main(void)
{
    RUN(test_descriptor);
    RUN(test_load_and_play);
    RUN(test_scroll);
    RUN(test_pitch_and_loop);
    RUN(test_request);
    RUN(test_level_and_blocks);
    RUN(test_screen);
    return test_summary();
}
