/*
 * The library input module (ADR 0009): browsing a sample library (a fake one here, in memory, as config->samples),
 * loading the chosen sample in idle(), playing it into the input channel (rising and fading so it never clicks),
 * pitch, loop, the host's request for the sampler, the screen, and block-size invariance.
 */
#include "jim/engines/library.h"
#include "jim/gfx.h"
#include "jim/ui.h"
#include "support/test.h"

static uint64_t state[256];
static uint64_t bulk[(JIM_LIBRARY_CAPACITY * 2u + 64u) / 8u];

/* The fake library: two folders; "drums" holds three samples, a constant, a ramp, and a 441 Hz square (the square
 * 3 s long, so it is read in pieces); "reads" count the pieces read; "not_ready" answers -2 that many times. */
#define FAKE 3u
static const char *const fake_names[FAKE] = { "kick", "ramp", "square" };
static const uint32_t fake_frames[FAKE] = { 2000, 4000, 3u * 44100u };
static uint32_t reads, fake_count = FAKE, not_ready, walking;
static int32_t fake_walk; /* added to the ids: the drive walked again */

static int16_t fake_value(uint32_t which, uint32_t n)
{
    return which == 0u ? 8000 : which == 1u ? (int16_t)(n * 8u) : (n / 50u) % 2u ? 10000 : -10000;
}

static int32_t lib_count(const char *folder)
{
    if (!folder[0]) {
        return fake_count ? 2 : 0;
    }
    return jim_str_equal(folder, "drums") ? (int32_t)fake_count : jim_str_equal(folder, "empty") ? 0 : -1;
}

static int lib_entry(const char *folder, uint32_t i, jim_sample_entry *out)
{
    if (!folder[0]) {
        if (i >= 2u || !fake_count) {
            return -1;
        }
        jim_str_copy(out->path, (int)sizeof out->path, i ? "empty" : "drums");
        jim_str_copy(out->name, (int)sizeof out->name, out->path);
        out->folder = 1;
        out->id = -1;
        out->bytes = out->frames = 0;
        return 0;
    }
    if (!jim_str_equal(folder, "drums") || i >= fake_count) {
        return -1;
    }
    jim_str_copy(out->path, (int)sizeof out->path, "drums/");
    jim_str_append(out->path, (int)sizeof out->path, fake_names[i]);
    jim_str_append(out->path, (int)sizeof out->path, ".raw");
    jim_str_copy(out->name, (int)sizeof out->name, fake_names[i]);
    out->folder = 0;
    out->id = 100 + (int32_t)i + fake_walk; /* the store's ids are its own: any number does */
    out->bytes = 2u * fake_frames[i];
    out->frames = fake_frames[i];
    return 0;
}

static int32_t lib_read(const char *path, uint32_t frame, void *into, uint32_t max_bytes)
{
    uint32_t i = 0;
    jim_sample_entry e;
    while (i < FAKE && (lib_entry("drums", i, &e) || !jim_str_equal(e.path, path))) {
        i++;
    }
    if (i >= fake_count) {
        return -1;
    }
    if (not_ready) {
        not_ready--;
        return -2;
    }
    reads++;
    int16_t *d = into;
    uint32_t n = 0;
    for (; frame + n < fake_frames[i] && 2u * (n + 1u) <= max_bytes; n++) {
        d[n] = fake_value(i, frame + n);
    }
    return (int32_t)(2u * n);
}

static int lib_indexing(void)
{
    return walking != 0;
}

static const jim_samples fake = { lib_count, lib_entry, lib_read, lib_indexing, 0 };

#define LONG 50000u
static q31 out_l[LONG], out_r[LONG];

/* What the library asked of the input service (its take_sample: a sample's id), as a log. */
static struct {
    int32_t value;
} posted[8];
static unsigned posts;
static const jim_input_status fake_input_status;
static int fake_take(const jim_input_service *input, int32_t id);
static const jim_input_service fake_input = { &fake_input_status, 0, 0, 0, fake_take };

static int fake_take(const jim_input_service *input, int32_t id)
{
    CHECK(input == &fake_input);
    if (posts < 8u) {
        posted[posts++].value = id;
    }
    return 0;
}

static void fresh_with(const jim_samples *samples)
{
    posts = 0;
    fake_walk = 0;
    for (uint32_t i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    reads = 0;
    fake_count = FAKE;
    not_ready = walking = 0;
    jim_module_config config = { .max_frames = 64, .bulk = bulk, .bulk_bytes = jim_engine_library.bulk_size,
                                 .samples = samples, .input = &fake_input };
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

/* Into the drums folder (an orange click), the first sample loading and playing. */
static void open_drums(void)
{
    jim_engine_library.idle(state); /* the folders */
    send(JIM_EVENT_TAP, 3, 0);
    jim_engine_library.idle(state); /* in, and the first loaded */
}

/* Choosing a sample loads it (once) and plays it from the start: up over 64 frames, then the sample at full level,
 * then down over its last 64, then silence. */
static void test_load_and_play(void)
{
    fresh_with(&fake);
    run(256);
    CHECK_EQ_I(out_l[100], 0); /* nothing loaded until idle() */
    jim_engine_library.idle(state);
    CHECK(jim_str_equal(jim_library_folder(state), ""));
    CHECK_EQ_I(reads, 0); /* the folders: nothing to load */
    open_drums();
    CHECK(jim_str_equal(jim_library_folder(state), "drums"));
    CHECK_EQ_I(reads, 1);
    jim_engine_library.idle(state);
    CHECK_EQ_I(reads, 1);
    CHECK(jim_str_equal(jim_library_loaded(state), "drums/kick.raw"));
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
    send(JIM_EVENT_TAP, 1, 0); /* green click: again */
    run(1000);
    CHECK(out_l[500] > full - 8000 * 4);
}

/* Orange scrolls (clamped to the list); resting on another sample loads and auditions it; a blue click goes back to
 * the folders, on the folder it came from. */
static void test_scroll(void)
{
    fresh_with(&fake);
    open_drums();
    send(JIM_EVENT_TURN, JIM_LIBRARY_PICK, 1);
    CHECK_EQ_I(jim_library_selected(state), 1);
    jim_engine_library.idle(state);
    CHECK(jim_str_equal(jim_library_loaded(state), "drums/ramp.raw"));
    CHECK_EQ_I(jim_library_length(state), 4000);
    send(JIM_EVENT_TURN, JIM_LIBRARY_PICK, 10);
    CHECK_EQ_I(jim_library_selected(state), 2);
    send(JIM_EVENT_TURN, JIM_LIBRARY_PICK, -10);
    CHECK_EQ_I(jim_library_selected(state), 0);
    send(JIM_EVENT_TAP, 0, 0);
    jim_engine_library.idle(state);
    CHECK(jim_str_equal(jim_library_folder(state), ""));
    CHECK_EQ_I(jim_library_selected(state), 0);
    send(JIM_EVENT_TURN, JIM_LIBRARY_PICK, 1); /* the empty folder: in, nothing listed, back */
    jim_engine_library.idle(state);
    send(JIM_EVENT_TAP, 3, 0);
    jim_engine_library.idle(state);
    CHECK(jim_str_equal(jim_library_folder(state), "empty"));
    CHECK_EQ_I(jim_library_selected(state), -1);
    send(JIM_EVENT_TAP, 0, 0);
    jim_engine_library.idle(state);
    CHECK_EQ_I(jim_library_selected(state), 1);
}

/* A long sample is read a piece an idle() (64 KB, ~8 ms on the unit), silent meanwhile; "not ready" waits. */
static void test_pieces(void)
{
    fresh_with(&fake);
    open_drums();
    send(JIM_EVENT_TURN, JIM_LIBRARY_PICK, 2); /* the square, 3 s: 264,600 bytes, 5 pieces */
    not_ready = 2;
    reads = 0;
    unsigned calls = 0;
    jim_engine_library.idle(state);
    calls++;
    CHECK(jim_str_equal(jim_library_loaded(state), "")); /* loading */
    CHECK(!jim_library_playing(state));
    while (calls < 100u && jim_library_loaded(state)[0] == 0) {
        jim_engine_library.idle(state);
        calls++;
    }
    CHECK_EQ_I(reads, 5);
    CHECK_EQ_I(calls, 7); /* two not ready, then five pieces */
    CHECK_EQ_I(jim_library_length(state), 3u * 44100u);
    run(64);
    CHECK(jim_library_playing(state));
}

/* Pitch: the square an octave up has twice the crossings; loop: it keeps going past its end. */
static void test_pitch_and_loop(void)
{
    fresh_with(&fake);
    open_drums();
    send(JIM_EVENT_TURN, JIM_LIBRARY_PICK, 2);
    for (int i = 0; i < 10; i++) {
        jim_engine_library.idle(state);
    }
    send(JIM_EVENT_TURN, JIM_LIBRARY_PITCH, 12);
    run(22050);
    unsigned rising = 0;
    for (uint32_t n = 1; n < 22050; n++) {
        rising += out_l[n - 1] < 0 && out_l[n] >= 0;
    }
    CHECK(rising >= 439 && rising <= 441); /* 441 Hz doubled, for half a second */
    send(JIM_EVENT_TURN, JIM_LIBRARY_PITCH, -12);
    send(JIM_EVENT_PARAM, JIM_LIBRARY_LOOP, Q15_MAX);
    send(JIM_EVENT_TURN, JIM_LIBRARY_PICK, -1); /* the ramp, looped */
    jim_engine_library.idle(state);
    run(LONG);
    CHECK(out_l[LONG - 100] != 0);
    CHECK(jim_library_playing(state));
    send(JIM_EVENT_STOP, 0, 0);
    run(64);
    CHECK_EQ_I(out_l[10], 0);
}

/* The orange click in a folder asks the host to load the sample into the sampler on screen, once, by its id
 * (the input service's take_sample: a request, as every one). */
static void test_request(void)
{
    fresh_with(&fake);
    open_drums();
    CHECK_EQ_I(posts, 0); /* that click opened the folder */
    send(JIM_EVENT_TURN, JIM_LIBRARY_PICK, 1);
    jim_engine_library.idle(state);
    send(JIM_EVENT_TAP, 3, 0);
    jim_engine_library.idle(state);
    CHECK_EQ_I(posts, 1);
    CHECK_EQ_I(posted[0].value, 101); /* the ramp's id */
    jim_engine_library.idle(state);
    CHECK_EQ_I(posts, 1); /* once */
    const uint32_t read_before = reads;
    fake_walk = 1000; /* the drive walked again (a file saved anywhere): the same sample, a new id */
    jim_engine_library.idle(state);
    send(JIM_EVENT_TAP, 3, 0);
    jim_engine_library.idle(state);
    CHECK_EQ_I(posts, 2);
    CHECK_EQ_I(posted[1].value, 1101);
    CHECK_EQ_I(reads, read_before); /* not read again for it */
    send(JIM_EVENT_TAP, 0, 0);
    jim_engine_library.idle(state);
    send(JIM_EVENT_TAP, 3, 0); /* at the top: it opens a folder, asks for nothing */
    jim_engine_library.idle(state);
    CHECK_EQ_I(posts, 2);
}

/* The level halves it; the same output at every block size. */
static void test_level_and_blocks(void)
{
    fresh_with(&fake);
    open_drums();
    send(JIM_EVENT_TURN, JIM_LIBRARY_PICK, 1);
    jim_engine_library.idle(state);
    send(JIM_EVENT_PARAM, JIM_LIBRARY_LEVEL, Q15_MAX / 2);
    run_block(5000, 64);
    uint32_t h64 = test_hash_stereo(TEST_HASH_START, out_l, out_r, 5000);
    CHECK(out_l[3000] > 3000 * 8 * 16383 * 2 - 100000 && out_l[3000] < 3000 * 8 * 16383 * 2 + 100000);
    static const uint32_t blocks[] = { 1, 7, 33, 128 };
    for (unsigned b = 0; b < 4; b++) {
        send(JIM_EVENT_TAP, 1, 0);
        run_block(5000, blocks[b]);
        CHECK_EQ_I(test_hash_stereo(TEST_HASH_START, out_l, out_r, 5000), h64);
    }
}

/* ---- the screen ---- */

static jim_rgb565 pixels[320 * 160];

static const char *drawn(const char *what)
{
    const jim_canvas c = { pixels, 320, 160, 320, 0, 0, 0 };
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
    walking = 1;
    CHECK(text_is(drawn("empty"), "reading the drive"));
    walking = 0;
    CHECK(text_is(drawn("empty"), "no samples"));
    fake_count = FAKE;
    CHECK(text_is(drawn("list.selected"), "drums"));
    CHECK(text_is(drawn("list.rows"), "2"));
    CHECK(text_is(drawn("list.value"), ">")); /* a folder: it opens */
    send(JIM_EVENT_TAP, 3, 0);
    CHECK(text_is(drawn("list.selected"), "kick"));
    CHECK(text_is(drawn("library.folder"), "drums"));
    CHECK(text_is(drawn("list.value"), "4 kB 0.0 s")); /* 4,000 bytes, 2,000 frames: its size and length */
    send(JIM_EVENT_TURN, JIM_LIBRARY_PICK, 2);
    CHECK(text_is(drawn("list.selected"), "square"));
    CHECK(text_is(drawn("list.value"), "265 kB 3.0 s"));
    CHECK(text_is(drawn("library.waveform"), "loading")); /* the first of its five pieces read */
}

int main(void)
{
    RUN(test_descriptor);
    RUN(test_load_and_play);
    RUN(test_scroll);
    RUN(test_pieces);
    RUN(test_pitch_and_loop);
    RUN(test_request);
    RUN(test_level_and_blocks);
    RUN(test_screen);
    return test_summary();
}
