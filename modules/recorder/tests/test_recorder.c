/*
 * The recorder (issue #39, ADR 0009) through its module ABI: what it records plays back sample for
 * sample over the master; recording passes the master through untouched, overwrites the last recording, stops when
 * the memory is full; bulk_used is 0 while recording; the playhead moves; trim and level; save and load; the same
 * bits whatever the block size.
 */
#include "jim/engines/recorder.h"
#include "jim/ui.h"
#include "support/test.h"

#define CAPACITY 20000u /* frames of memory */
#define BLOCK 64u

static uint64_t state[1024];
static int16_t memory[CAPACITY * 2u];
static q31 in_l[BLOCK], in_r[BLOCK], out_l[BLOCK], out_r[BLOCK];
static jim_rgb565 pixels[320 * 160];
static uint32_t frame; /* the input's clock */

static void start(uint32_t bytes)
{
    CHECK(jim_engine_recorder.state_size <= sizeof state);
    for (unsigned i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    for (unsigned i = 0; i < CAPACITY * 2u; i++) {
        memory[i] = 0x5555; /* not zeroed: the recorder must not read what it hasn't written */
    }
    const jim_module_config config = { .max_frames = BLOCK, .bulk = bytes ? memory : 0, .bulk_bytes = bytes };
    jim_engine_recorder.init(state, &config);
    frame = 0;
}

static void key(jim_module_key k)
{
    const jim_event down = { 0, JIM_EVENT_KEY, 0, 1, (uint8_t)k, 0 }, up = { 0, JIM_EVENT_KEY, 0, 0, (uint8_t)k, 0 };
    jim_engine_recorder.handle_event(state, &down);
    jim_engine_recorder.handle_event(state, &up);
}

static void event(jim_event_type type, uint8_t param, q15 value)
{
    const jim_event e = { 0, type, 0, 0, param, value };
    jim_engine_recorder.handle_event(state, &e);
}

/* The master: a different value every frame, left and right apart, with bits below 16 to be rounded. */
static q31 master(uint32_t f, int right)
{
    const int32_t v = (int32_t)((f * 2654435761u) >> 17) - 16384; /* -16384..16383 */
    return (q31)((uint32_t)(right ? -v : v) << 16) + (q31)(f & 0x7FFFu);
}

static int16_t rounded(q31 x)
{
    const int32_t v = ((x >> 15) + 1) >> 1;
    return (int16_t)(v > 32767 ? 32767 : v);
}

/* Issue #82, the dither as specified (recorder.c): from the seed at the recording's start, two steps of the generator
 * a sample, left then right; the sum of their top halves less 65,535 added before rounding. Frame f's, side `right`. */
#define DITHERED 20000u
static int32_t tpdf_table[2u * DITHERED];
static int32_t tpdf(uint32_t f, int right)
{
    static int made;
    if (!made) {
        uint32_t seed = 0x2545F491u;
        for (uint32_t i = 0; i < 2u * DITHERED; i++) {
            seed = seed * 1664525u + 1013904223u;
            const uint32_t u = seed >> 16;
            seed = seed * 1664525u + 1013904223u;
            tpdf_table[i] = (int32_t)(u + (seed >> 16)) - 65535;
        }
        made = 1;
    }
    return f < DITHERED ? tpdf_table[2u * f + (right ? 1u : 0u)] : 0;
}

/* What frame f of a recording holds for input x: dithered, rounded, saturated. */
static int16_t stored(q31 x, uint32_t f, int right)
{
    return rounded(q31_add_sat(x, tpdf(f, right)));
}

/* Runs `frames` with the master (or silence) in, in blocks of `block`; counts outputs that aren't `in` + `expect`. */
static int run(uint32_t frames, int with_master, uint32_t block, int32_t (*expect)(uint32_t, int), uint32_t from)
{
    int bad = 0;
    for (uint32_t done = 0; done < frames;) {
        const uint32_t n = frames - done < block ? frames - done : block;
        for (uint32_t i = 0; i < n; i++) {
            in_l[i] = with_master ? master(frame + i, 0) : 0;
            in_r[i] = with_master ? master(frame + i, 1) : 0;
        }
        jim_engine_recorder.process(state, in_l, in_r, out_l, out_r, n);
        for (uint32_t i = 0; i < n; i++) {
            const q31 el = q31_add_sat(with_master ? master(frame + i, 0) : 0,
                                       (q31)((uint32_t)(expect ? expect(from + done + i, 0) : 0) << 16));
            const q31 er = q31_add_sat(with_master ? master(frame + i, 1) : 0,
                                       (q31)((uint32_t)(expect ? expect(from + done + i, 1) : 0) << 16));
            bad += out_l[i] != el || out_r[i] != er;
        }
        frame += n;
        done += n;
    }
    return bad;
}

static uint32_t rec_len; /* frames the expected recording holds */
static int32_t recorded(uint32_t f, int right)
{
    return f < rec_len ? stored(master(f, right), f, right) : 0;
}

static const char *note(const char *name)
{
    const jim_canvas c = { pixels, 320, 160, 320, 0, 0, 0 };
    jim_ui_set_safe((jim_rect){ 0, 0, 317, 147 });
    jim_ui_begin();
    jim_engine_recorder.draw(state, &c);
    const jim_ui_item *item = jim_ui_find(name);
    return item ? item->value : "";
}

static void test_records_and_plays_back(void)
{
    start(sizeof memory);
    rec_len = 5000;
    key(JIM_MKEY_T1);
    CHECK(jim_str_equal(note("recorder.state"), "rec"));
    CHECK_EQ_I(run(5000, 1, BLOCK, 0, 0), 0); /* the master passes untouched while recording */
    CHECK_EQ_I(jim_engine_recorder.bulk_used(state), 0); /* recording: not yet */
    key(JIM_MKEY_T3);
    CHECK_EQ_I(jim_engine_recorder.bulk_used(state), 5000u * 4u);
    CHECK(jim_str_equal(note("recorder.length"), "0:00.1"));
    for (uint32_t f = 0; f < 5000u; f++) { /* what is in memory: interleaved, dithered and rounded */
        if (memory[2u * f] != stored(master(f, 0), f, 0) || memory[2u * f + 1u] != stored(master(f, 1), f, 1)) {
            CHECK_EQ_I(f, -1);
            break;
        }
    }
    key(JIM_MKEY_T2); /* from where it stopped: the end, so from the start */
    CHECK(jim_str_equal(note("recorder.state"), "play"));
    CHECK_EQ_I(run(6000, 0, BLOCK, recorded, 0), 0); /* then silence after its end */
    CHECK(jim_str_equal(note("recorder.state"), "stop"));
    key(JIM_MKEY_T2);
    frame = 0;
    CHECK_EQ_I(run(3000, 1, BLOCK, recorded, 0), 0); /* over the master: added */
}

static void test_stop_twice_and_position(void)
{
    start(sizeof memory);
    rec_len = 10000;
    key(JIM_MKEY_T1);
    run(10000, 1, BLOCK, 0, 0);
    key(JIM_MKEY_T3);
    key(JIM_MKEY_T3); /* again: to the start */
    CHECK(jim_str_equal(note("recorder.time"), "0:00.0"));
    event(JIM_EVENT_TURN, 1, 3); /* green: 3 x 10 ms */
    CHECK(jim_str_equal(note("recorder.time"), "0:00.0"));
    event(JIM_EVENT_TURN, 0, 1); /* blue: half a second, past the end: the end */
    CHECK(jim_str_equal(note("recorder.time"), "0:00.2"));
    event(JIM_EVENT_TURN, 0, -1);
    event(JIM_EVENT_TURN, 1, 3);
    key(JIM_MKEY_T2);
    frame = 0;
    CHECK_EQ_I(run(1000, 0, BLOCK, recorded, 3u * 441u), 0); /* from 30 ms: frame 1323 on */
}

static void test_overwrites_and_fills(void)
{
    start(sizeof memory);
    key(JIM_MKEY_T1);
    run(8000, 1, BLOCK, 0, 0);
    key(JIM_MKEY_T3);
    frame = 0;
    key(JIM_MKEY_T1); /* over it: the new one only */
    run(5000, 1, BLOCK, 0, 0);
    key(JIM_MKEY_T3);
    CHECK_EQ_I(jim_engine_recorder.bulk_used(state), 5000u * 4u);
    key(JIM_MKEY_T1);
    run(CAPACITY + 500u, 1, BLOCK, 0, 0); /* the memory's end: it stops by itself */
    CHECK(jim_str_equal(note("recorder.state"), "stop"));
    CHECK(jim_str_equal(note("recorder.say"), "full"));
    CHECK_EQ_I(jim_engine_recorder.bulk_used(state), CAPACITY * 4u);

    start(0); /* no memory: says so, passes the master */
    key(JIM_MKEY_T1);
    CHECK(jim_str_equal(note("recorder.say"), "no memory"));
    CHECK_EQ_I(run(500, 1, BLOCK, 0, 0), 0);
}

static void test_trim_and_level(void)
{
    start(sizeof memory);
    event(JIM_EVENT_PARAM, 2, Q15_MAX / 2); /* trim: half, reached over its ramp */
    key(JIM_MKEY_T1);
    run(4000, 1, BLOCK, 0, 0);
    key(JIM_MKEY_T3);
    const int16_t want = stored(q31_mul_q15(master(3000, 0), Q15_MAX / 2), 3000, 0);
    CHECK_EQ_I(memory[2u * 3000u], want);
    event(JIM_EVENT_PARAM, 3, 0); /* level: none */
    key(JIM_MKEY_T3);
    key(JIM_MKEY_T2);
    run(2000, 0, BLOCK, 0, 0);
    CHECK_EQ_I(out_l[BLOCK - 1u], 0);
}

/* Issue #82: silence recorded is the dither alone: each sample -1, 0 or 1, 0 three times in four and either side one
 * in eight (TPDF of one step either way, rounded), and as many above as below. */
static void test_dither_on_silence(void)
{
    start(sizeof memory);
    key(JIM_MKEY_T1);
    for (uint32_t done = 0; done < 8000u; done += BLOCK) {
        for (uint32_t i = 0; i < BLOCK; i++) {
            in_l[i] = in_r[i] = 0;
        }
        jim_engine_recorder.process(state, in_l, in_r, out_l, out_r, BLOCK);
    }
    key(JIM_MKEY_T3);
    uint32_t count[3] = { 0, 0, 0 }, other = 0;
    for (uint32_t i = 0; i < 2u * 8000u; i++) {
        const int v = memory[i];
        if (v >= -1 && v <= 1) {
            count[v + 1]++;
        } else {
            other++;
        }
    }
    CHECK_EQ_I(other, 0);
    CHECK(count[1] > 11400u && count[1] < 12600u); /* 12,000 expected of 16,000 */
    CHECK(count[0] > 1700u && count[0] < 2300u);  /* 2,000 each */
    CHECK(count[2] > 1700u && count[2] < 2300u);
}

static uint32_t render(uint32_t block)
{
    start(sizeof memory);
    uint32_t hash = TEST_HASH_START;
    key(JIM_MKEY_T1);
    run(3000, 1, block, 0, 0);
    key(JIM_MKEY_T2);
    for (uint32_t done = 0; done < 4000u;) {
        const uint32_t n = 4000u - done < block ? 4000u - done : block;
        run(n, 1, n, 0, 0); /* compares against nothing useful: only the hash counts here */
        hash = test_hash_stereo(hash, out_l, out_r, n);
        done += n;
    }
    return hash;
}

static void test_block_size_invariance(void)
{
    const uint32_t h = render(BLOCK);
    CHECK_EQ_I(render(7), h);
    CHECK_EQ_I(render(1), h);
    test_print("    hash ");
    test_print_hex(h);
    test_print("\n");
    CHECK_EQ_I(h, 0xe594619fu); /* the golden: 3000 frames recorded (dithered, issue #82), played back over the master (test_records_and_plays_back checks the same sample for sample) */
}

/* The album service as the core gives it: T4's ask counted, the name told kept. */
static unsigned asked;
static int ask_name(const jim_album_service *a)
{
    (void)a;
    asked++;
    return 0;
}

static char told[JIM_ALBUM_NAME_MAX + 8u];
static unsigned tells;
static int tell_works;
static int tell_name(const jim_album_service *a, const char *name)
{
    (void)a;
    if (!tell_works) {
        return -1;
    }
    jim_str_copy(told, (int)sizeof told, name);
    tells++;
    return 0;
}

/* The recorder put again with the album service, as at a start: a fresh state. */
static void named_start(const jim_album_service *service)
{
    for (unsigned i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    const jim_module_config config = { .max_frames = BLOCK, .bulk = memory, .bulk_bytes = sizeof memory,
                                       .album = service };
    jim_engine_recorder.init(state, &config);
    frame = 0;
}

#define SAVED 260u /* what save() writes: the overview's 256 columns, then its zoom */

static uint32_t zoom_of(const uint8_t *saved)
{
    return (uint32_t)saved[256] | (uint32_t)saved[257] << 8 | (uint32_t)saved[258] << 16 | (uint32_t)saved[259] << 24;
}

/* A recording is its WAV: save() gives the overview and its zoom alone (the host keeps them in the file); read back,
 * load() takes them, and the length comes through the album service (frames, given), taken in background(). Only its
 * own version, whole; nothing while recording. */
static void test_save_and_load(void)
{
    static jim_album_status album;
    static const jim_album_service service = { &album, ask_name, tell_name };
    static uint8_t saved[400], again[400];
    album.saved = 0xFFFFFFFFu; /* the core keeps up: nothing unsaved */
    album.given = 7;           /* a length given before this recorder was put: not its */
    album.frames = 123;
    named_start(&service);
    jim_engine_recorder.background(state);
    CHECK_EQ_I(jim_engine_recorder.bulk_used(state), 0);
    rec_len = 2500;
    key(JIM_MKEY_T1);
    run(2500, 1, BLOCK, 0, 0);
    CHECK_EQ_I(jim_engine_recorder.save(state, saved, sizeof saved), 0); /* recording: nothing */
    key(JIM_MKEY_T3);
    CHECK_EQ_I(jim_engine_recorder.save(state, saved, 16u), 0); /* no room for it whole: nothing */
    const uint32_t n = jim_engine_recorder.save(state, saved, sizeof saved);
    CHECK_EQ_I(n, SAVED);
    CHECK_EQ_I(zoom_of(saved), 10u * 44100u / 256u);
    CHECK(saved[0] != 0u && saved[1] != 0u && saved[2] == 0u); /* 2500 frames: a column whole, the second begun */
    /* as the host does at start: the ring filled from the file, load() with what the file held, then the length */
    named_start(&service);
    CHECK_EQ_I(jim_engine_recorder.load(state, saved, n, JIM_RECORDER_STATE_SAVE + 1u), -1);
    CHECK_EQ_I(jim_engine_recorder.load(state, saved, n, JIM_RECORDER_STATE_SAVE - 1u), -1); /* only its own number */
    CHECK_EQ_I(jim_engine_recorder.load(state, saved, n - 1u, JIM_RECORDER_STATE_SAVE), -1); /* and whole */
    CHECK_EQ_I(jim_engine_recorder.load(state, saved, n, JIM_RECORDER_STATE_SAVE), 0);
    CHECK_EQ_I(jim_engine_recorder.bulk_used(state), 0); /* the length isn't the state's */
    album.frames = 2500;
    album.given++;
    jim_engine_recorder.background(state);
    CHECK_EQ_I(jim_engine_recorder.bulk_used(state), 2500u * 4u);
    CHECK(jim_str_equal(note("recorder.length"), "0:00.0"));
    CHECK_EQ_I(jim_engine_recorder.save(state, again, sizeof again), n); /* as it was saved */
    int differ = 0;
    for (uint32_t i = 0; i < n; i++) {
        differ += saved[i] != again[i];
    }
    CHECK_EQ_I(differ, 0);
    album.first = 0;
    album.end = 2500; /* the core has brought it into the ring */
    key(JIM_MKEY_T2);
    frame = 0;
    CHECK_EQ_I(run(2500, 0, BLOCK, recorded, 0), 0);
    /* a state with no zoom isn't one; a new recording isn't loaded over, nor given another's length */
    saved[256] = saved[257] = saved[258] = saved[259] = 0;
    CHECK_EQ_I(jim_engine_recorder.load(state, saved, n, JIM_RECORDER_STATE_SAVE), -1);
    key(JIM_MKEY_T1);
    run(500, 1, BLOCK, 0, 0);
    CHECK_EQ_I(jim_engine_recorder.load(state, again, n, JIM_RECORDER_STATE_SAVE), -1);
    album.frames = 2500;
    album.given++;
    jim_engine_recorder.background(state);
    key(JIM_MKEY_T3);
    CHECK_EQ_I(jim_engine_recorder.bulk_used(state), 500u * 4u);
}

/* A WAV with no saved state in it (one copied in): load() is never called, the length alone is given. The overview is
 * empty and its columns span the recording (the head stays inside the frame); a recording the storage cut short is
 * given its length the same way, its overview kept. */
static void test_length_without_a_state(void)
{
    static jim_album_status album;
    static const jim_album_service service = { &album, ask_name, tell_name };
    static uint8_t saved[400];
    album.saved = 0xFFFFFFFFu;
    named_start(&service);
    album.frames = 60u * 44100u; /* a minute: past the 10 s the columns start at */
    album.given++;
    jim_engine_recorder.background(state);
    CHECK_EQ_I(jim_engine_recorder.bulk_used(state), 60u * 44100u * 4u);
    CHECK(jim_str_equal(note("recorder.length"), "1:00.0"));
    CHECK(jim_str_equal(note("recorder.state"), "stop"));
    CHECK_EQ_I(jim_engine_recorder.save(state, saved, sizeof saved), SAVED);
    CHECK_EQ_I(zoom_of(saved), 8u * (10u * 44100u / 256u)); /* 80 s across: the first span that holds a minute */
    int filled = 0;
    for (uint32_t c = 0; c < 256u; c++) {
        filled += saved[c] != 0u;
    }
    CHECK_EQ_I(filled, 0);
    album.frames = 0xFFFFFFFFu; /* longer than a side: a side */
    album.given++;
    jim_engine_recorder.background(state);
    CHECK_EQ_I(jim_engine_recorder.bulk_used(state), JIM_RECORDER_MAX_FRAMES * 4u);

    /* cut short: 25 s recorded, 12 s of it in storage */
    named_start(&service);
    key(JIM_MKEY_T1);
    run(25u * 44100u, 1, BLOCK, 0, 0);
    key(JIM_MKEY_T3);
    CHECK_EQ_I(jim_engine_recorder.save(state, saved, sizeof saved), SAVED);
    album.frames = 12u * 44100u;
    album.given++;
    jim_engine_recorder.background(state);
    CHECK_EQ_I(jim_engine_recorder.bulk_used(state), 12u * 44100u * 4u);
    static uint8_t again[400];
    CHECK_EQ_I(jim_engine_recorder.save(state, again, sizeof again), SAVED);
    int differ = 0;
    for (uint32_t i = 0; i < SAVED; i++) {
        differ += saved[i] != again[i];
    }
    CHECK_EQ_I(differ, 0); /* the overview and its zoom as they were */
}

/* E360: T4 asks the album service to name the album, once, from background() (the main loop), never from the event
 * itself; without the service T4 does nothing. */
static void test_t4_asks_for_the_name(void)
{
    static jim_album_status album;
    static const jim_album_service service = { &album, ask_name, 0 };
    asked = 0;
    start(sizeof memory);
    key(JIM_MKEY_T4); /* no album service: nothing */
    jim_engine_recorder.background(state);
    CHECK_EQ_I(asked, 0);
    named_start(&service);
    key(JIM_MKEY_T4);
    CHECK_EQ_I(asked, 0); /* not from the event */
    jim_engine_recorder.background(state);
    CHECK_EQ_I(asked, 1);
    jim_engine_recorder.background(state);
    CHECK_EQ_I(asked, 1); /* once a press */
}

/* E362: the name is the recorder's. A name typed in the core's entry (the album service's `name`, `named` counted) is
 * taken from background(), shown, and told to the core for the WAV (until the core takes it). It isn't in the saved
 * state: read back, the core gives the WAV's name the same way. A new recording starts unnamed. */
static void test_the_name_is_the_recorders(void)
{
    static jim_album_status album;
    static const jim_album_service service = { &album, ask_name, tell_name };
    static uint8_t saved[400];
    jim_str_copy(album.name, (int)sizeof album.name, "BEFORE");
    album.named = 3; /* typed before this recorder was put: not its */
    album.saved = 0xFFFFFFFFu;
    tell_works = 1;
    tells = 0;
    named_start(&service);
    jim_engine_recorder.background(state);
    CHECK_EQ_I(tells, 0); /* nothing to tell yet */
    CHECK(note("recorder.name")[0] == 0);

    rec_len = 3000;
    key(JIM_MKEY_T1);
    run(3000, 1, BLOCK, 0, 0);
    key(JIM_MKEY_T3);
    jim_engine_recorder.background(state);
    CHECK_EQ_I(tells, 1); /* the new recording: unnamed, told */
    CHECK(jim_str_equal(told, ""));

    jim_str_copy(album.name, (int)sizeof album.name, "LIVE 1");
    tell_works = 0;
    album.named = 4; /* the entry gave a name back */
    jim_engine_recorder.background(state);
    CHECK(jim_str_equal(note("recorder.name"), "LIVE 1"));
    CHECK_EQ_I(tells, 1); /* the core didn't take it ... */
    tell_works = 1;
    jim_engine_recorder.background(state);
    CHECK_EQ_I(tells, 2); /* ... so told again */
    CHECK(jim_str_equal(told, "LIVE 1"));
    jim_engine_recorder.background(state);
    CHECK_EQ_I(tells, 2); /* once */

    const uint32_t n = jim_engine_recorder.save(state, saved, sizeof saved);
    CHECK_EQ_I(n, SAVED);
    /* read back: the saved state has no name; the WAV's comes as a typed one does, and is told back */
    named_start(&service);
    CHECK_EQ_I(jim_engine_recorder.load(state, saved, n, JIM_RECORDER_STATE_SAVE), 0);
    jim_engine_recorder.background(state);
    CHECK(note("recorder.name")[0] == 0);
    CHECK_EQ_I(tells, 2);
    album.frames = 3000;
    album.given++;
    album.named = 5; /* the core read "LIVE 1" from the WAV */
    jim_engine_recorder.background(state);
    CHECK(jim_str_equal(note("recorder.name"), "LIVE 1"));
    CHECK_EQ_I(jim_engine_recorder.bulk_used(state), 3000u * 4u);
    CHECK_EQ_I(tells, 3);
    CHECK(jim_str_equal(told, "LIVE 1"));

    /* a new recording starts unnamed */
    key(JIM_MKEY_T1);
    run(500, 1, BLOCK, 0, 0);
    key(JIM_MKEY_T3);
    jim_engine_recorder.background(state);
    CHECK(note("recorder.name")[0] == 0);
    CHECK(jim_str_equal(told, ""));
}

/* E364: the overview zooms to fit. With the album's ring (a side, 6 minutes, over 20,000 frames of memory) a 25 s
 * recording starts at 10 s across the 256 columns, merges at 10 s and 20 s: 40 s across, 6,888 frames a column, the
 * columns past 25 s empty. Saved and read back the same. */
static void test_overview_zooms_to_fit(void)
{
    static jim_album_status album;
    static const jim_album_service service = { &album, ask_name, tell_name };
    static uint8_t saved[400];
    album.saved = 0xFFFFFFFFu; /* the core keeps up: nothing unsaved */
    named_start(&service);
    key(JIM_MKEY_T1);
    run(25u * 44100u, 1, BLOCK, 0, 0);
    key(JIM_MKEY_T3);
    const uint32_t n = jim_engine_recorder.save(state, saved, sizeof saved);
    CHECK_EQ_I(n, SAVED);
    const uint32_t zoom = zoom_of(saved);
    CHECK_EQ_I(zoom, 4u * (10u * 44100u / 256u));
    const uint32_t full = 25u * 44100u / zoom; /* 160 columns whole, the 161st begun */
    int empty_inside = 0, filled_after = 0;
    for (uint32_t c = 0; c < 256u; c++) {
        empty_inside += c <= full && saved[c] == 0u;
        filled_after += c > full && saved[c] != 0u;
    }
    CHECK_EQ_I(empty_inside, 0);
    CHECK_EQ_I(filled_after, 0);
    named_start(&service); /* read back: the same */
    CHECK_EQ_I(jim_engine_recorder.load(state, saved, n, JIM_RECORDER_STATE_SAVE), 0);
    album.frames = 25u * 44100u;
    album.given++;
    jim_engine_recorder.background(state);
    static uint8_t again[400];
    CHECK_EQ_I(jim_engine_recorder.save(state, again, sizeof again), n);
    int differ = 0;
    for (uint32_t i = 0; i < n; i++) {
        differ += saved[i] != again[i];
    }
    CHECK_EQ_I(differ, 0);
}

int main(void)
{
    test_print("test_recorder\n");
    RUN(test_records_and_plays_back);
    RUN(test_stop_twice_and_position);
    RUN(test_overwrites_and_fills);
    RUN(test_trim_and_level);
    RUN(test_block_size_invariance);
    RUN(test_dither_on_silence);
    RUN(test_save_and_load);
    RUN(test_length_without_a_state);
    RUN(test_t4_asks_for_the_name);
    RUN(test_the_name_is_the_recorders);
    RUN(test_overview_zooms_to_fit);
    return test_summary();
}
