/*
 * The drumsynth (E98): golden output, block-size invariance, and what each control does, measured.
 *
 * The golden hash is the same on the Mac and in the Blackfin simulator. If you change the sound on purpose, render
 * it and listen first, then update GOLDEN_PATTERN and say why in the commit message.
 */
#include "jim/engines/drumsynth.h"
#include "jim/runtime/runner.h"
#include "jim/ui.h"
#include "support/test.h"

#define GOLDEN_PATTERN 0x1b32c955u
#define GOLDEN_LOFI 0xe8c0e79du /* the factory kit "lo-fi", loaded, playing a few keys (test_presets) */

#define MAX_BLOCK 64u
#define NOTE(k) ((uint8_t)(JIM_DRUMSYNTH_NOTE_BASE + (k)))
#define BEAT 11025u /* a sixteenth at 60 bpm... a quarter second */

static uint64_t state[512];

/* Two bars of a beat: kick, snare, hats (an open hat choked by a closed one), a retriggered hat, toms, a sweep;
 * the snare's pitch turned up mid-way (the encoders edit the key played last), velocities varied. */
static const jim_event pattern[] = {
    { .frame = 0, .type = JIM_EVENT_NOTE_ON, .note = NOTE(0), .velocity = 127 },
    { .frame = 0, .type = JIM_EVENT_NOTE_ON, .note = NOTE(6), .velocity = 90 },
    { .frame = BEAT, .type = JIM_EVENT_NOTE_ON, .note = NOTE(7), .velocity = 80 },
    { .frame = 2 * BEAT, .type = JIM_EVENT_NOTE_ON, .note = NOTE(2), .velocity = 110 },
    { .frame = 2 * BEAT + 3001, .type = JIM_EVENT_NOTE_ON, .note = NOTE(6), .velocity = 70 }, /* chokes the open hat */
    { .frame = 3 * BEAT, .type = JIM_EVENT_NOTE_ON, .note = NOTE(6), .velocity = 60 },
    { .frame = 3 * BEAT + 1503, .type = JIM_EVENT_NOTE_ON, .note = NOTE(6), .velocity = 50 }, /* retriggered */
    { .frame = 4 * BEAT, .type = JIM_EVENT_NOTE_ON, .note = NOTE(0), .velocity = 127 },
    { .frame = 5 * BEAT, .type = JIM_EVENT_NOTE_ON, .note = NOTE(16), .velocity = 100 },
    { .frame = 6 * BEAT, .type = JIM_EVENT_NOTE_ON, .note = NOTE(2), .velocity = 110 },
    { .frame = 6 * BEAT + 77, .type = JIM_EVENT_TURN, .param = JIM_DRUMSYNTH_PITCH, .value = 6 },   /* snare up */
    { .frame = 6 * BEAT + 77, .type = JIM_EVENT_TURN, .param = JIM_DRUMSYNTH_DRIVE, .value = 10 },
    { .frame = 7 * BEAT, .type = JIM_EVENT_NOTE_ON, .note = NOTE(8), .velocity = 100 },
    { .frame = 7 * BEAT + 5513, .type = JIM_EVENT_NOTE_ON, .note = NOTE(9), .velocity = 100 },
    { .frame = 7 * BEAT + 5513, .type = JIM_EVENT_NOTE_OFF, .note = NOTE(8) }, /* ignored: hits ring out */
    { .frame = 8 * BEAT, .type = JIM_EVENT_NOTE_ON, .note = NOTE(2), .velocity = 127 },      /* the edited snare */
    { .frame = 8 * BEAT, .type = JIM_EVENT_NOTE_ON, .note = NOTE(14), .velocity = 100 },
};
#define PATTERN_EVENTS (sizeof pattern / sizeof pattern[0])
#define PATTERN_FRAMES (10u * BEAT)

static uint32_t render_hash(uint32_t block)
{
    jim_runner runner;
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_drumsynth, state, sizeof state, block, pattern, PATTERN_EVENTS),
               JIM_RUNNER_OK);
    q31 left[MAX_BLOCK], right[MAX_BLOCK];
    uint32_t hash = TEST_HASH_START;
    for (uint32_t done = 0; done < PATTERN_FRAMES; done += block) {
        uint32_t frames = PATTERN_FRAMES - done < block ? PATTERN_FRAMES - done : block;
        jim_runner_render(&runner, left, right, frames);
        hash = test_hash_stereo(hash, left, right, frames);
    }
    return hash;
}

/* ---- direct use ---- */

#define LONG 44100u
static q31 out_l[LONG], out_r[LONG];

static void fresh(void)
{
    for (uint32_t i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    jim_module_config config = { .max_frames = MAX_BLOCK };
    jim_engine_drumsynth.init(state, &config);
}

static void send(uint8_t type, uint8_t note, uint8_t velocity, uint8_t param, q15 value)
{
    jim_event e = { .type = type, .note = note, .velocity = velocity, .param = param, .value = value };
    jim_engine_drumsynth.handle_event(state, &e);
}

static void run(uint32_t frames)
{
    for (uint32_t done = 0; done < frames; done += MAX_BLOCK) {
        uint32_t n = frames - done < MAX_BLOCK ? frames - done : MAX_BLOCK;
        jim_engine_drumsynth.process(state, 0, 0, out_l + done, out_r + done, n);
    }
}

static int32_t peak(uint32_t from, uint32_t to)
{
    int32_t most = 0;
    for (uint32_t n = from; n < to; n++) {
        int32_t a = out_l[n] < 0 ? -out_l[n] : out_l[n];
        most = a > most ? a : most;
    }
    return most;
}

static void test_descriptor(void)
{
    const jim_module *m = &jim_engine_drumsynth;
    CHECK_EQ_I(m->abi_version, JIM_MODULE_ABI_VERSION);
    CHECK_EQ_I(m->kind, JIM_MODULE_DRUM);
    CHECK_EQ_I(m->endless, 0xFF);
    CHECK(m->state_size <= sizeof state);
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        CHECK(m->params[p].name != 0);
    }
}

/* Nothing played is exact silence; a hit rings out and its voice finishes at -90 dB (the 1.8 s crash: 2.7 s). */
static void test_silence_and_finish(void)
{
    fresh();
    run(4096);
    CHECK_EQ_I(peak(0, 4096), 0);
    send(JIM_EVENT_NOTE_ON, NOTE(14), 127, 0, 0);
    run(LONG);
    CHECK(peak(0, 4410) > 0x10000000); /* loud at first */
    CHECK_EQ_I(jim_drumsynth_voices_sounding(state), 1);
    run(LONG);
    run(LONG);
    CHECK_EQ_I(jim_drumsynth_voices_sounding(state), 0);
    CHECK_EQ_I(peak(3 * LONG / 4, LONG), 0); /* 2.75 s to 3 s: after the end */
}

/* Pitch: A2 (control 8192 is exactly MIDI 45), no sweep, noise, shape or drive: 110 Hz, 55 cycles in half a
 * second, counted by upward zero crossings. */
static void test_pitch(void)
{
    fresh();
    send(JIM_EVENT_NOTE_ON, NOTE(8), 1, 0, 0); /* select the low tom, quietly */
    send(JIM_EVENT_PARAM, 0, 0, JIM_DRUMSYNTH_PITCH, 8192);
    send(JIM_EVENT_PARAM, 0, 0, JIM_DRUMSYNTH_SWEEP, 0);
    send(JIM_EVENT_PARAM, 0, 0, JIM_DRUMSYNTH_NOISE, 0);
    send(JIM_EVENT_PARAM, 0, 0, JIM_DRUMSYNTH_DRIVE, 0);
    send(JIM_EVENT_PARAM, 0, 0, JIM_DRUMSYNTH_DECAY, Q15_MAX);
    run(LONG);
    send(JIM_EVENT_NOTE_ON, NOTE(8), 100, 0, 0);
    run(LONG / 2);
    unsigned crossings = 0;
    for (uint32_t n = 1; n < LONG / 2; n++) {
        crossings += out_l[n - 1] < 0 && out_l[n] >= 0;
    }
    CHECK(crossings >= 54 && crossings <= 56);
}

/* Decay: 10 ms x 200^v to -60 dB. Control 16384 is 141 ms: at 141 ms the level is 60 dB under the first peak
 * (within 3 dB), at half that 30 dB under. */
static void test_decay(void)
{
    fresh();
    send(JIM_EVENT_NOTE_ON, NOTE(8), 1, 0, 0);
    send(JIM_EVENT_PARAM, 0, 0, JIM_DRUMSYNTH_PITCH, 8192);
    send(JIM_EVENT_PARAM, 0, 0, JIM_DRUMSYNTH_SWEEP, 0);
    send(JIM_EVENT_PARAM, 0, 0, JIM_DRUMSYNTH_NOISE, 0);
    send(JIM_EVENT_PARAM, 0, 0, JIM_DRUMSYNTH_DRIVE, 0);
    send(JIM_EVENT_PARAM, 0, 0, JIM_DRUMSYNTH_DECAY, 16384);
    run(LONG);
    send(JIM_EVENT_NOTE_ON, NOTE(8), 127, 0, 0);
    run(LONG / 2);
    const uint32_t t60 = 6236; /* 141.4 ms */
    const int32_t first = peak(0, 401);             /* the first 110 Hz cycle */
    const int32_t at_half = peak(t60 / 2 - 200, t60 / 2 + 201);
    const int32_t at_end = peak(t60 - 200, t60 + 201);
    /* -30 dB: x0.0316 (within 3 dB: 0.0224..0.0447); -60 dB: x0.001 (0.0007..0.0014) */
    CHECK(at_half > first / 45 && at_half < first / 22);
    CHECK(at_end > first / 1413 && at_end < first / 707);
}

/* A closed hat cuts the open hat (choke group 1) within 10 ms; a key in no group doesn't. */
static void test_choke(void)
{
    fresh();
    send(JIM_EVENT_NOTE_ON, NOTE(7), 127, 0, 0); /* open hat, 600 ms */
    send(JIM_EVENT_NOTE_ON, NOTE(0), 127, 0, 0); /* kick: no group */
    run(4410);
    CHECK_EQ_I(jim_drumsynth_voices_sounding(state), 2);
    send(JIM_EVENT_NOTE_ON, NOTE(6), 127, 0, 0); /* closed hat */
    run(441);                                     /* 10 ms */
    CHECK_EQ_I(jim_drumsynth_voices_sounding(state), 2); /* kick and closed hat: the open hat is gone */
}

/* A key played again takes its own voice back; nine different keys steal the oldest of eight voices. */
static void test_voices(void)
{
    fresh();
    for (int i = 0; i < 5; i++) {
        send(JIM_EVENT_NOTE_ON, NOTE(14), 100, 0, 0);
        run(441);
    }
    CHECK_EQ_I(jim_drumsynth_voices_sounding(state), 1);
    fresh();
    static const uint8_t long_keys[] = { 14, 15, 18, 7, 8, 9, 10, 21, 11 };
    for (unsigned i = 0; i < sizeof long_keys; i++) {
        send(JIM_EVENT_NOTE_ON, NOTE(long_keys[i]), 100, 0, 0);
        run(64);
    }
    CHECK_EQ_I(jim_drumsynth_voices_sounding(state), 8);
}

/* The encoders edit the key played last, 683 a detent, clamped; a note outside the kit's octaves wraps. */
static void test_editing(void)
{
    fresh();
    send(JIM_EVENT_NOTE_ON, NOTE(2), 100, 0, 0);
    CHECK_EQ_I(jim_drumsynth_current_key(state), 2);
    const int32_t before = jim_drumsynth_control(state, 2, JIM_DRUMSYNTH_PITCH);
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSYNTH_PITCH, 3);
    CHECK_EQ_I(jim_drumsynth_control(state, 2, JIM_DRUMSYNTH_PITCH), before + 3 * 683);
    CHECK_EQ_I(jim_drumsynth_control(state, 3, JIM_DRUMSYNTH_PITCH), 13173); /* another key: untouched */
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSYNTH_DECAY, -100);
    CHECK_EQ_I(jim_drumsynth_control(state, 2, JIM_DRUMSYNTH_DECAY), 0);
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSYNTH_DECAY, 127);
    CHECK_EQ_I(jim_drumsynth_control(state, 2, JIM_DRUMSYNTH_DECAY), Q15_MAX);
    send(JIM_EVENT_NOTE_ON, 36 + 24 + 5, 100, 0, 0); /* note 65: 65 mod 24 = key 17 */
    CHECK_EQ_I(jim_drumsynth_current_key(state), 17);
}

static jim_rgb565 pixels[320 * 160];

static const char *drawn(const char *name)
{
    const jim_canvas c = { pixels, 320, 160, 320, 0, 0, 0 };
    jim_ui_begin();
    jim_engine_drumsynth.visual(state, &c, 6, 2, 314, 66);
    const jim_ui_item *item = jim_ui_find(name);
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

/* The screen shows the key played last and its controls in their units. */
static void test_screen(void)
{
    fresh();
    send(JIM_EVENT_NOTE_ON, NOTE(0), 100, 0, 0);
    CHECK(text_is(drawn("drumsynth.key"), "kick"));
    CHECK(text_is(drawn("drumsynth.pitch"), "50 hz"));
    CHECK(text_is(drawn("drumsynth.decay"), "450 ms"));
    CHECK(text_is(drawn("drumsynth.sweep"), "2.5 oct"));
    CHECK(text_is(drawn("drumsynth.noise"), "5%"));
    CHECK(text_is(drawn("drumsynth.choke"), "off"));
    send(JIM_EVENT_NOTE_ON, NOTE(7), 100, 0, 0);
    CHECK(text_is(drawn("drumsynth.key"), "open hat"));
    CHECK(text_is(drawn("drumsynth.choke"), "group 1"));
    CHECK(jim_engine_drumsynth.animating(state) == 1);
    char block[16]; /* the blocks' words: the same as recorded, with a gauge */
    CHECK(jim_engine_drumsynth.show(state, JIM_DRUMSYNTH_CHOKE, block, sizeof block) >= 0);
    CHECK(text_is(block, "group 1"));
    CHECK(jim_engine_drumsynth.show(state, 8, block, sizeof block) == -2);
}


/* ---- presets (ADR 0009): the kit saved and loaded ---- */

/* Hits on a few keys, the audio's hash. */
static uint32_t play_hash(void)
{
    static const uint8_t keys[] = { 0, 2, 6, 5, 8, 21 };
    uint32_t hash = TEST_HASH_START;
    for (unsigned i = 0; i < sizeof keys; i++) {
        send(JIM_EVENT_NOTE_ON, NOTE(keys[i]), 100, 0, 0);
        run(4410u);
        hash = test_hash_stereo(hash, out_l, out_r, 4410u);
    }
    return hash;
}

static void test_presets(void)
{
    const jim_module *m = &jim_engine_drumsynth;
    CHECK(m->save && m->load);
    CHECK_EQ_I(m->state_version, 1);
    CHECK(m->preset_count == 4);
    /* an edited kit, saved, then loaded into a fresh state, plays the same */
    static uint8_t blob[512], again[512];
    fresh();
    send(JIM_EVENT_NOTE_ON, NOTE(2), 100, 0, 0);
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSYNTH_PITCH, 7);
    send(JIM_EVENT_TURN, 0, 0, JIM_DRUMSYNTH_SHAPE, 20);
    run(LONG); /* let the snare ring out */
    CHECK_EQ_I(m->save(state, blob, 383), 0); /* too small: nothing */
    const uint32_t n = m->save(state, blob, sizeof blob);
    CHECK_EQ_I(n, 384);
    const uint32_t edited = play_hash();
    fresh();
    CHECK_EQ_I(m->load(state, blob, n, 1), 0);
    CHECK_EQ_I(jim_drumsynth_control(state, 2, JIM_DRUMSYNTH_PITCH), 11883 + 7 * 683);
    send(JIM_EVENT_NOTE_ON, NOTE(2), 100, 0, 0); /* the same hit as before saving: noise seeds follow the hits */
    run(LONG);
    CHECK(play_hash() == edited);
    CHECK_EQ_I(m->save(state, again, sizeof again), n);
    int same = 1;
    for (uint32_t i = 0; i < n; i++) {
        same &= blob[i] == again[i];
    }
    CHECK(same);
    /* refused: another version, another size; the kit is untouched */
    fresh();
    CHECK_EQ_I(m->load(state, blob, n, 2), -1);
    CHECK_EQ_I(m->load(state, blob, n - 2u, 1), -1);
    CHECK_EQ_I(jim_drumsynth_control(state, 2, JIM_DRUMSYNTH_PITCH), 11883);
    /* every factory kit loads; "standard" is the kit a fresh state starts with */
    for (unsigned k = 0; k < m->preset_count; k++) {
        fresh();
        CHECK_EQ_I(m->load(state, m->presets[k].state, m->presets[k].state_bytes, m->state_version), 0);
    }
    fresh();
    const uint32_t start = play_hash();
    fresh();
    m->load(state, m->presets[0].state, m->presets[0].state_bytes, 1);
    CHECK(play_hash() == start);
    fresh();
    m->load(state, m->presets[3].state, m->presets[3].state_bytes, 1);
    const uint32_t lofi = play_hash();
    if (lofi != GOLDEN_LOFI) {
        test_print("     lo-fi hash ");
        test_print_hex(lofi);
        test_print("\n");
    }
    CHECK(lofi == GOLDEN_LOFI);
    CHECK(lofi != start);
}

static void test_golden_and_block_size_invariance(void)
{
    uint32_t reference = render_hash(32);
    if (reference != GOLDEN_PATTERN) {
        test_print("     pattern hash ");
        test_print_hex(reference);
        test_print("\n");
    }
    CHECK(reference == GOLDEN_PATTERN);
    CHECK(render_hash(7) == reference);
#ifdef JIM_TEST_HOST
    CHECK(render_hash(64) == reference);
    CHECK(render_hash(1) == reference);
#endif
}

int main(void)
{
    test_print("test_drumsynth\n");
    RUN(test_descriptor);
    RUN(test_silence_and_finish);
    RUN(test_pitch);
    RUN(test_decay);
    RUN(test_choke);
    RUN(test_voices);
    RUN(test_editing);
    RUN(test_screen);
    RUN(test_presets);
    RUN(test_golden_and_block_size_invariance);
    return test_summary();
}
