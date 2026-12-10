/*
 * The sampler (M5, docs/plans/m5-sampler.md): recording from a synthetic input through the sampling page, playing it
 * across the keyboard, the region, loops, reverse, tune, save and load, the screen, and a golden hash of a whole
 * session (recording included) the same at every block size.
 *
 * The golden hash is the same on the Mac and in the Blackfin simulator. If you change the sound on purpose, render
 * it and listen first, then update GOLDEN and say why in the commit message.
 */
#include "jim/expression_host.h"
#include "jim/engines/sampler.h"
#include "jim/dsp/osc_sine.h"
#include "jim/dsp/sample.h"
#include "jim/dsp/voice.h"
#include "jim/gfx.h"
#include "jim/ui.h"
#include "support/expression.h"
#include "support/test.h"

#define GOLDEN 0xc87c031du

static uint64_t state[256];
#define BUDGET 1792u /* the synth source's fast share (docs/memory.md; E326) */
static uint64_t bulk[(JIM_SAMPLER_CAPACITY * 2u + 8192u) / 8u];

#define LONG 44100u
static q31 out_l[LONG], out_r[LONG], in[LONG];

static jim_expression_host style; /* E283: the channel's expression (T2), as the core keeps it */

static void fresh_with(uint32_t bulk_bytes)
{
    jim_expression_host_init(&style, 0);
    for (uint32_t i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    for (uint32_t i = 0; i < sizeof bulk / sizeof bulk[0]; i++) {
        bulk[i] = 0;
    }
    jim_module_config config = { .max_frames = 64, .bulk = bulk_bytes ? bulk : 0, .bulk_bytes = bulk_bytes,
                                 .expression = &style.service };
    jim_engine_sampler.init(state, &config);
}

static void fresh(void)
{
    CHECK(jim_engine_sampler.bulk_size <= sizeof bulk);
    CHECK(jim_engine_sampler.state_size <= sizeof state);
    CHECK(jim_engine_sampler.state_size <= BUDGET);
    fresh_with(jim_engine_sampler.bulk_size);
}

static void send(uint8_t type, uint8_t note, uint8_t velocity, uint8_t param, q15 value)
{
    jim_event e = { .type = type, .note = note, .velocity = velocity, .param = param, .value = value };
    jim_engine_sampler.handle_event(state, &e);
}

/* The expression (T2), as the core sets it: setting `which` to `value`; the sampler reads it at its next event or
 * block. */
static void bank(unsigned which, q15 value)
{
    jim_expression_host_set(&style, which, value);
}

/* T2 set like an organ: 1 ms up, full sustain, 5 ms down (the shortest the bank has): what the tests below that are
 * about the region rather than the envelope play with. */
static void organ(void)
{
    bank(JIM_HOST_ATTACK, 0);
    bank(JIM_HOST_SUSTAIN, Q15_MAX);
    bank(JIM_HOST_RELEASE, 0);
}

/* `frames` frames from `from` in the output (and from `input`, if any), in blocks of 64. */
static void run_at(uint32_t from, uint32_t frames, const q31 *input)
{
    for (uint32_t done = 0; done < frames; done += 64u) {
        uint32_t n = frames - done < 64u ? frames - done : 64u;
        const q31 *i = input ? input + from + done : 0;
        jim_engine_sampler.process(state, i, i, out_l + from + done, out_r + from + done, n);
    }
}

static void run(uint32_t frames)
{
    run_at(0, frames, 0);
}

/* A sine at `hz` (an integer: whole cycles in a second), half scale, into `in`. */
static void sine_input(uint32_t hz)
{
    const uint32_t increment = (uint32_t)(((uint64_t)hz << 32) / 44100u);
    jim_phase phase = 0;
    for (uint32_t n = 0; n < LONG; n++) {
        in[n] = jim_sine_at(phase) >> 1;
        phase += increment;
    }
}

/* Records `frames` of `in` with a key held through the sampling page. */
static void record(uint32_t frames)
{
    send(JIM_EVENT_TAP, 0, 0, 3, 0); /* orange click: the sampling page */
    send(JIM_EVENT_NOTE_ON, 48, 100, 0, 0);
    run_at(0, frames, in);
    send(JIM_EVENT_NOTE_OFF, 48, 0, 0, 0);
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

static unsigned crossings(uint32_t from, uint32_t to)
{
    unsigned c = 0;
    for (uint32_t n = from + 1u; n < to; n++) {
        c += out_l[n - 1u] < 0 && out_l[n] >= 0;
    }
    return c;
}

static void test_descriptor(void)
{
    const jim_module *m = &jim_engine_sampler;
    CHECK_EQ_I(m->abi_version, JIM_MODULE_ABI_VERSION);
    CHECK_EQ_I(m->kind, JIM_MODULE_SYNTH);
    CHECK_EQ_I(m->keys, JIM_MKEY_BIT(JIM_MKEY_MIC));
    CHECK_EQ_I(m->endless, 0xFF);
    CHECK(m->bulk_size >= JIM_SAMPLER_CAPACITY * 2u);
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        CHECK(m->params[p].name != 0);
    }
    CHECK(m->save && m->load && m->bulk_used && m->controls && m->idle);
}

/* Nothing recorded: silence, whatever is played; no bulk at all: the same, and no recording. */
static void test_empty_and_no_memory(void)
{
    fresh();
    send(JIM_EVENT_NOTE_ON, 60, 100, 0, 0);
    run(4096);
    CHECK_EQ_I(peak(0, 4096), 0);
    CHECK_EQ_I(jim_sampler_voices_sounding(state), 0);
    fresh_with(0);
    sine_input(441);
    record(4096);
    CHECK_EQ_I(jim_sampler_length(state), 0);
    send(JIM_EVENT_KEY, 0, 1, JIM_MKEY_MIC, 0);
    send(JIM_EVENT_NOTE_ON, 60, 100, 0, 0);
    run(4096);
    CHECK_EQ_I(peak(0, 4096), 0);
}

/* The sampling page: the mic key opens it and goes back; a key held records the input, letting go ends it and closes
 * the page; C4 plays it at its own pitch, C5 an octave up, G3 a fifth down. */
static void test_record_and_play(void)
{
    fresh();
    CHECK_EQ_I(jim_sampler_page(state), JIM_SAMPLER_PAGE_SOUND);
    send(JIM_EVENT_KEY, 0, 1, JIM_MKEY_MIC, 0);
    CHECK_EQ_I(jim_sampler_page(state), JIM_SAMPLER_PAGE_SAMPLING);
    CHECK(jim_engine_sampler.controls(state)->params[JIM_SAMPLER_GAIN].name != 0);
    send(JIM_EVENT_KEY, 0, 1, JIM_MKEY_MIC, 0);
    CHECK_EQ_I(jim_sampler_page(state), JIM_SAMPLER_PAGE_SOUND);
    sine_input(441);
    record(LONG / 2u);
    CHECK_EQ_I(jim_sampler_length(state), LONG / 2u);
    CHECK_EQ_I(jim_sampler_page(state), JIM_SAMPLER_PAGE_SOUND);
    CHECK_EQ_I(jim_engine_sampler.bulk_used(state), LONG);
    int32_t start, end, loop;
    jim_sampler_region(state, &start, &end, &loop);
    CHECK_EQ_I(start, 0);
    CHECK_EQ_I(end, (int32_t)(LONG / 2u));

    organ();
    send(JIM_EVENT_NOTE_ON, 60, 127, 0, 0);
    run(LONG / 4u);
    CHECK(crossings(0, LONG / 4u) >= 109 && crossings(0, LONG / 4u) <= 111); /* 441 Hz: 110 in 1/4 s */
    /* half scale in, velocity 127: about half scale out (the knee is unity for one voice) */
    CHECK(peak(LONG / 8u, LONG / 4u) > 0x3C000000 && peak(LONG / 8u, LONG / 4u) < 0x41000000);
    send(JIM_EVENT_NOTE_OFF, 60, 0, 0, 0);
    run(LONG / 8u);
    CHECK_EQ_I(jim_sampler_voices_sounding(state), 0); /* 5 ms of release */
    CHECK_EQ_I(peak(LONG / 16u, LONG / 8u), 0);

    send(JIM_EVENT_NOTE_ON, 72, 127, 0, 0);
    run(LONG / 8u);
    CHECK(crossings(0, LONG / 8u) >= 109 && crossings(0, LONG / 8u) <= 111); /* 882 Hz */
    send(JIM_EVENT_NOTE_OFF, 72, 0, 0, 0);
    send(JIM_EVENT_NOTE_ON, 53, 127, 0, 0); /* F3: 7 semitones down, 294.3 Hz */
    run(LONG / 4u);
    CHECK(crossings(LONG / 16u, LONG / 4u) >= 54 && crossings(LONG / 16u, LONG / 4u) <= 56); /* 55 in 3/16 s */
}

/* Played once, a note ends with the region and fades over its last frames: no step at the end. */
static void test_once_ends_without_a_click(void)
{
    fresh();
    for (uint32_t n = 0; n < LONG; n++) {
        in[n] = 0x20000000; /* a constant: the worst case for an abrupt end */
    }
    record(8000);
    send(JIM_EVENT_NOTE_ON, 60, 127, 0, 0);
    run(10000);
    CHECK_EQ_I(jim_sampler_voices_sounding(state), 0);
    CHECK(peak(7999, 10000) == 0);
    for (uint32_t n = 7000; n < 8000; n++) { /* every step small: the fade takes its last 64 frames */
        int32_t step = out_l[n] - out_l[n - 1u];
        CHECK((step < 0 ? -step : step) < 0x02000000);
    }
}

/* Looping: a held note outlasts the region; ping-pong too; let go, it releases. */
static void test_loops(void)
{
    fresh();
    sine_input(441);
    record(4410);
    organ();
    send(JIM_EVENT_PARAM, 0, 0, JIM_SAMPLER_LOOP, Q15_MAX / 2); /* loop */
    send(JIM_EVENT_NOTE_ON, 60, 100, 0, 0);
    run(LONG);
    CHECK_EQ_I(jim_sampler_voices_sounding(state), 1);
    CHECK(peak(LONG - 4410, LONG) > 0x20000000);
    send(JIM_EVENT_NOTE_OFF, 60, 0, 0, 0);
    run(8192);
    CHECK_EQ_I(jim_sampler_voices_sounding(state), 0);
    send(JIM_EVENT_PARAM, 0, 0, JIM_SAMPLER_LOOP, Q15_MAX); /* ping-pong */
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_LOOP_START, 40); /* the loop from 40/128 of it */
    int32_t start, end, loop;
    jim_sampler_region(state, &start, &end, &loop);
    CHECK_EQ_I(loop, 40 * (4410 >> 7));
    send(JIM_EVENT_NOTE_ON, 60, 100, 0, 0);
    run(LONG);
    CHECK_EQ_I(jim_sampler_voices_sounding(state), 1);
    CHECK(peak(LONG - 4410, LONG) > 0x20000000);
}

/* Reversed, a note starts from the recording's end: a recording loud then quiet plays quiet then loud. */
static void test_reverse(void)
{
    fresh();
    for (uint32_t n = 0; n < LONG; n++) {
        in[n] = n < 4000 ? 0x30000000 : 0x08000000;
    }
    record(8000);
    send(JIM_EVENT_TAP, 0, 0, 7, 0); /* shift + orange click: reverse */
    send(JIM_EVENT_NOTE_ON, 60, 127, 0, 0);
    run(8000);
    CHECK(out_l[2000] < out_l[6000]);
    CHECK(out_l[2000] > 0);
}

/* The region's controls: start and end move by 1/128 (shift: 1/4096) of the recording, never closer than 64 frames. */
static void test_region_controls(void)
{
    fresh();
    sine_input(441);
    record(LONG / 2u);
    const int32_t length = LONG / 2, coarse = length >> 7, fine = length >> 12;
    int32_t start, end, loop;
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_START, 3);
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_START_FINE, -2);
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_END, -10);
    jim_sampler_region(state, &start, &end, &loop);
    CHECK_EQ_I(start, 3 * coarse - 2 * fine);
    CHECK_EQ_I(end, length - 10 * coarse);
    CHECK_EQ_I(loop, 3 * coarse); /* the loop's start stays where it is, unless the start passes it */
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_START, 1000);
    jim_sampler_region(state, &start, &end, &loop);
    CHECK_EQ_I(start, end - 64);
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_END, -1000);
    jim_sampler_region(state, &start, &end, &loop);
    CHECK_EQ_I(end, start + 64);
    /* a later start plays later: the start point moved into the second half of a two-part recording */
    for (uint32_t n = 0; n < LONG; n++) {
        in[n] = n < 4000 ? 0x30000000 : -0x30000000;
    }
    record(8000);
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_START, 80); /* 80/128 of 8000: 5000 */
    send(JIM_EVENT_NOTE_ON, 60, 127, 0, 0);
    run(512);
    CHECK(out_l[300] < 0);
}

/* The threshold: recording waits for the input to reach it; the gain scales what is recorded. */
static void test_threshold_and_gain(void)
{
    fresh();
    for (uint32_t n = 0; n < LONG; n++) {
        in[n] = n < 10000 ? 0x00100000 : 0x10000000; /* -66 dB, then -18 dB */
    }
    send(JIM_EVENT_TAP, 0, 0, 3, 0);
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_THRESHOLD, 7); /* -42 dB */
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_GAIN, 6);      /* +6 dB */
    send(JIM_EVENT_NOTE_ON, 48, 100, 0, 0);
    run_at(0, 9000, in);
    CHECK_EQ_I(jim_sampler_recording(state), JIM_SAMPLE_REC_WAITING);
    run_at(9000, 11000, in);
    CHECK_EQ_I(jim_sampler_recording(state), JIM_SAMPLE_REC_ON);
    send(JIM_EVENT_NOTE_OFF, 48, 0, 0, 0);
    CHECK_EQ_I(jim_sampler_length(state), 10000);
    const int16_t *data = (const int16_t *)bulk;
    CHECK_EQ_I(data[0], 8173); /* 4096 (1/8 full scale) x 1.99526 (+6 dB), rounded */
}

/* Recording stops by itself when the memory is full (a short bulk: a shorter maximum), and the page closes. */
static void test_full(void)
{
    fresh_with(16384);
    sine_input(441);
    send(JIM_EVENT_TAP, 0, 0, 3, 0);
    send(JIM_EVENT_NOTE_ON, 48, 100, 0, 0);
    run_at(0, 20000, in);
    CHECK_EQ_I(jim_sampler_recording(state), JIM_SAMPLE_REC_OFF);
    CHECK_EQ_I(jim_sampler_page(state), JIM_SAMPLER_PAGE_SOUND);
    CHECK(jim_sampler_length(state) > 7000 && jim_sampler_length(state) < 8192);
    send(JIM_EVENT_NOTE_OFF, 48, 0, 0, 0); /* the key let go later: nothing more */
    CHECK(jim_sampler_length(state) > 7000);
}

/* Save and load: what the host keeps of a sound (the region, tune, reverse, the input's settings); the host fills
 * bulk from the library first (here: it is still there). */
static void test_save_and_load(void)
{
    fresh();
    sine_input(441);
    record(20000);
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_START, 5);
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_TUNE, -3);
    send(JIM_EVENT_TAP, 0, 0, 7, 0);
    uint8_t blob[64];
    const uint32_t bytes = jim_engine_sampler.save(state, blob, sizeof blob);
    CHECK(bytes > 0u && bytes <= sizeof blob);
    CHECK_EQ_I(jim_engine_sampler.save(state, blob, 4), 0);
    int32_t start, end, loop;
    jim_sampler_region(state, &start, &end, &loop);
    for (uint32_t i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    jim_module_config config = { .max_frames = 64, .bulk = bulk, .bulk_bytes = jim_engine_sampler.bulk_size };
    jim_engine_sampler.init(state, &config);
    CHECK_EQ_I(jim_engine_sampler.load(state, blob, bytes, 2), -1);
    CHECK_EQ_I(jim_engine_sampler.load(state, blob, bytes - 1u, 1), -1);
    CHECK_EQ_I(jim_engine_sampler.load(state, blob, bytes, 1), 0);
    CHECK_EQ_I(jim_sampler_length(state), 20000);
    int32_t s2, e2, l2;
    jim_sampler_region(state, &s2, &e2, &l2);
    CHECK_EQ_I(s2, start);
    CHECK_EQ_I(e2, end);
    /* the peaks are worked out again in idle(), a stretch a call */
    for (int i = 0; i < 4; i++) {
        jim_engine_sampler.idle(state);
    }
    send(JIM_EVENT_NOTE_ON, 63, 127, 0, 0); /* tuned down 3: plays at the recording's pitch */
    run(LONG / 4u);
    CHECK(crossings(0, LONG / 4u) >= 109 && crossings(0, LONG / 4u) <= 111);
}

/* A sample on its own (the library's, the host's proposal: load with no state, `bytes` filled): played whole. */
static void test_load_a_bare_sample(void)
{
    fresh();
    int16_t *data = (int16_t *)bulk;
    for (uint32_t n = 0; n < 10000u; n++) {
        data[n] = (int16_t)((jim_sine_at(n * 42852281u) >> 17)); /* 440 Hz, quarter scale */
    }
    CHECK_EQ_I(jim_engine_sampler.load(state, 0, 20000, 0), 0);
    CHECK_EQ_I(jim_sampler_length(state), 10000);
    CHECK_EQ_I(jim_engine_sampler.bulk_used(state), 20000);
    send(JIM_EVENT_NOTE_ON, 60, 127, 0, 0);
    run(8000);
    CHECK(crossings(0, 8000) >= 78 && crossings(0, 8000) <= 81);
}

/* STOP releases every voice (the shared voice's STOP: with T2's release), the held notes forgotten. */
static void test_stop(void)
{
    fresh();
    sine_input(441);
    record(20000);
    organ();
    send(JIM_EVENT_NOTE_ON, 60, 127, 0, 0);
    send(JIM_EVENT_NOTE_ON, 64, 127, 0, 0);
    run(1000);
    CHECK_EQ_I(jim_sampler_voices_sounding(state), 2);
    send(JIM_EVENT_STOP, 0, 0, 0, 0);
    run(1024);
    CHECK_EQ_I(peak(512, 1024), 0);
    CHECK_EQ_I(jim_sampler_voices_sounding(state), 0);
}

/* ---- the screen ---- */

static jim_rgb565 pixels[320 * 160];

static const char *drawn(const char *name)
{
    const jim_canvas c = { pixels, 320, 160, 320, 0, 0, 0 };
    jim_engine_sampler.idle(state);
    jim_ui_begin();
    jim_engine_sampler.visual(state, &c, 6, 6, 314, 70); /* the page area's top half */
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

static void test_screen(void)
{
    fresh();
    CHECK(text_is(drawn("empty"), "no sample"));
    send(JIM_EVENT_KEY, 0, 1, JIM_MKEY_MIC, 0);
    CHECK(text_is(drawn("sampler.status"), "hold a key to sample"));
    CHECK(text_is(drawn("sampler.time"), "0.00 s / 12.00 s"));
    CHECK(text_is(drawn("sampler.threshold"), "off"));
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_THRESHOLD, 3);
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_GAIN, 12);
    CHECK(text_is(drawn("sampler.threshold"), "-54 db"));
    CHECK(text_is(drawn("sampler.gain"), "+12 db"));
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_THRESHOLD, -3); /* off again: the recording starts at once */
    sine_input(441);
    send(JIM_EVENT_NOTE_ON, 48, 100, 0, 0);
    run_at(0, 22050, in);
    CHECK(text_is(drawn("sampler.status"), "recording"));
    CHECK(text_is(drawn("sampler.time"), "0.50 s / 12.00 s"));
    send(JIM_EVENT_NOTE_OFF, 48, 0, 0, 0);
    CHECK(text_is(drawn("sampler.page"), "sound"));
    CHECK(text_is(drawn("sampler.length"), "0.50 s"));
    CHECK(text_is(drawn("sampler.start"), "0.00 s"));
    CHECK(text_is(drawn("sampler.end"), "0.50 s"));
    CHECK(text_is(drawn("sampler.loop"), "off"));
    CHECK(text_is(drawn("sampler.tune"), "0"));
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_TUNE, 7);
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_CENTS, -12);
    CHECK(text_is(drawn("sampler.tune"), "+7 -12 ct"));
    char block[16]; /* the blocks: shift's layer too, each its own words */
    CHECK(jim_engine_sampler.show(state, JIM_SAMPLER_CENTS, block, sizeof block) == 380);
    CHECK(text_is(block, "-12 ct"));
    CHECK(jim_engine_sampler.show(state, JIM_SAMPLER_END_FINE, block, sizeof block) == 1000);
    CHECK(text_is(block, "0.50 s"));
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_LOOP, 5);
    CHECK(text_is(drawn("sampler.loop"), "ping-pong"));
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_LOOP, -1);
    CHECK(text_is(drawn("sampler.loop"), "loop"));
    CHECK(jim_engine_sampler.animating(state) == 0);
    send(JIM_EVENT_NOTE_ON, 60, 100, 0, 0);
    CHECK(jim_engine_sampler.animating(state) != 0);
}


/* ---- the shared voice (T2) ---- */

/* The bank as the host starts it (jim_voice_initial): 4.8 ms up, 2.4 s down to 70 %, 1.7 s release. A held note
 * decays; let go, it rings on for the release, then ends. */
static void test_voice_envelope(void)
{
    fresh();
    sine_input(441);
    record(4410);
    send(JIM_EVENT_PARAM, 0, 0, JIM_SAMPLER_LOOP, Q15_MAX / 2); /* loop: the region outlasts the envelope */
    send(JIM_EVENT_NOTE_ON, 60, 127, 0, 0);
    run(LONG);
    const int32_t early = peak(0, 4410), late = peak(LONG - 4410, LONG);
    CHECK(early > 0x38000000);
    CHECK(late < early - early / 8 && late > early / 2); /* on its way to 70 % */
    send(JIM_EVENT_NOTE_OFF, 60, 0, 0, 0);
    run(LONG / 2u);
    CHECK_EQ_I(jim_sampler_voices_sounding(state), 1); /* 0.5 s into a 1.7 s release */
    CHECK(peak(LONG / 2u - 4410, LONG / 2u) < late / 2);
    run(LONG);
    run(LONG);
    CHECK_EQ_I(jim_sampler_voices_sounding(state), 0);
    /* a slow attack: the first 10 ms quiet */
    bank(JIM_HOST_ATTACK, Q15_MAX / 2);
    send(JIM_EVENT_NOTE_ON, 60, 127, 0, 0);
    run(4410);
    CHECK(peak(0, 441) < 0x0C000000 && peak(4000, 4410) > 0x0C000000);
}

/* A recording loud and positive for its first 2000 frames, then negative: where the region restarts shows. */
static void two_halves(void)
{
    for (uint32_t n = 0; n < LONG; n++) {
        in[n] = n < 2000 ? 0x30000000 : -0x30000000;
    }
    record(8000);
    organ();
}

static int32_t biggest_step(uint32_t from, uint32_t to)
{
    int32_t most = 0;
    for (uint32_t n = from + 1u; n < to; n++) {
        const int32_t d = out_l[n] - out_l[n - 1u], a = d < 0 ? -d : d;
        most = a > most ? a : most;
    }
    return most;
}

/* Mono: a new note retriggers, and the region plays again from its start, after a 16-frame fade so the jump never
 * clicks. Legato: a note while another is held only changes the pitch; the region plays on. */
static void test_voice_modes(void)
{
    fresh();
    two_halves();
    bank(JIM_VOICE_MODE, Q15_MAX / 3); /* mono */
    send(JIM_EVENT_NOTE_ON, 60, 127, 0, 0);
    run(4000);
    CHECK(out_l[3999] < -0x10000000); /* the second half */
    send(JIM_EVENT_NOTE_ON, 62, 127, 0, 0);
    run_at(4000, 400, 0);
    CHECK(out_l[4300] > 0x10000000); /* the start again */
    CHECK(biggest_step(3990, 4400) < 0x05000000); /* no click: a jump would be 0x60000000 */
    CHECK_EQ_I(jim_sampler_voices_sounding(state), 1);

    fresh();
    two_halves();
    bank(JIM_VOICE_MODE, Q15_MAX * 2 / 3); /* legato */
    send(JIM_EVENT_NOTE_ON, 60, 127, 0, 0);
    run(3000);
    send(JIM_EVENT_NOTE_ON, 62, 127, 0, 0);
    run_at(3000, 400, 0);
    CHECK(out_l[3300] < -0x10000000); /* still the second half */

    fresh();
    sine_input(441);
    record(4410);
    organ();
    bank(JIM_VOICE_MODE, Q15_MAX); /* unison: four voices on one note */
    send(JIM_EVENT_PARAM, 0, 0, JIM_SAMPLER_LOOP, Q15_MAX / 2);
    send(JIM_EVENT_NOTE_ON, 60, 127, 0, 0);
    run(4410);
    CHECK_EQ_I(jim_sampler_voices_sounding(state), 4);
}

/* Poly: a ninth note takes the oldest voice, fading it out first (no click). */
static void test_voice_steal(void)
{
    fresh();
    for (uint32_t n = 0; n < LONG; n++) {
        in[n] = 0x08000000; /* a constant: a cut voice would be a step */
    }
    record(8000);
    organ();
    send(JIM_EVENT_PARAM, 0, 0, JIM_SAMPLER_LOOP, Q15_MAX / 2);
    for (uint8_t k = 0; k < 8u; k++) {
        send(JIM_EVENT_NOTE_ON, (uint8_t)(60 + k), 127, 0, 0);
    }
    run(2000);
    CHECK_EQ_I(jim_sampler_voices_sounding(state), 8);
    send(JIM_EVENT_NOTE_ON, 72, 127, 0, 0);
    run_at(2000, 2000, 0);
    CHECK(biggest_step(1990, 4000) < 0x01000000);
    CHECK_EQ_I(jim_sampler_voices_sounding(state), 8);
}

/* Bend: the bank's range (12 semitones here) at full bend plays an octave up; glide and pitch reach the reader. */
static void test_voice_bend(void)
{
    fresh();
    sine_input(441);
    record(4410);
    organ();
    bank(JIM_VOICE_BEND_RANGE, Q15_MAX / 2); /* 12 semitones */
    send(JIM_EVENT_PARAM, 0, 0, JIM_SAMPLER_LOOP, Q15_MAX / 2);
    send(JIM_EVENT_NOTE_ON, 60, 127, 0, 0);
    send(JIM_EVENT_BEND, 0, 0, 0, Q15_MAX);
    run(LONG / 2u);
    CHECK(crossings(LONG / 4u, LONG / 2u) >= 219 && crossings(LONG / 4u, LONG / 2u) <= 222); /* 882 Hz */
}

/* ---- the auto-zoom ---- */

static void view(int32_t *lo, int32_t *hi)
{
    (void)drawn("sampler.view");
    jim_sampler_view(state, lo, hi);
}

/* Turning start or end zooms in: coarse, the region at 70 % of the width; fine, a 10 ms window on the point. It eases
 * there (half the way every 33 ms), stays while turns come, and 1.5 s after the last, or at once on another control,
 * eases back to the whole recording. */
static void test_zoom(void)
{
    fresh();
    sine_input(441);
    record(LONG / 2u); /* 22050 frames */
    int32_t lo, hi;
    view(&lo, &hi);
    CHECK(lo == 0 && hi == 22050);
    CHECK(text_is(drawn("sampler.zoom"), "off"));
    CHECK(text_is(drawn("sampler.view"), "whole"));
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_END, -80);  /* end 22050 - 80 x 172 = 8290 */
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_START, 10); /* start 1720: the region 6570 */
    CHECK(text_is(drawn("sampler.zoom"), "coarse"));
    CHECK(jim_engine_sampler.animating(state) != 0);
    jim_sampler_view(state, &lo, &hi);
    CHECK(lo > 0 && hi < 22050 && hi > 9698); /* a step on the way */
    for (int i = 0; i < 20; i++) {
        run(1470);
        view(&lo, &hi);
    }
    CHECK_EQ_I(lo, 5005 - 4692); /* 9385 wide (6570 / 0.7) about the region's middle */
    CHECK_EQ_I(hi, 5005 - 4692 + 9385);
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_START_FINE, 1); /* start 1725 */
    for (int i = 0; i < 20; i++) {
        run(1470);
        view(&lo, &hi);
    }
    CHECK(text_is(drawn("sampler.zoom"), "fine"));
    CHECK_EQ_I(lo, 1725 - 220); /* 441 frames about the start */
    CHECK_EQ_I(hi, 1725 - 220 + 441);
    run(66150 - 20 * 1470 - 64); /* not yet 1.5 s since the turn */
    CHECK(text_is(drawn("sampler.zoom"), "fine"));
    run(128);
    CHECK(text_is(drawn("sampler.zoom"), "off"));
    CHECK(jim_engine_sampler.animating(state) != 0); /* easing back */
    for (int i = 0; i < 24; i++) {
        run(1470);
        view(&lo, &hi);
    }
    CHECK(lo == 0 && hi == 22050);
    CHECK(jim_engine_sampler.animating(state) == 0);
    /* another control ends it at once */
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_END_FINE, -1);
    CHECK(text_is(drawn("sampler.zoom"), "fine"));
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_TUNE, 1);
    CHECK(text_is(drawn("sampler.zoom"), "off"));
    /* at the fine zoom the columns come from the samples: the sine's shape, not a block of peaks */
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_START_FINE, 1);
    for (int i = 0; i < 20; i++) {
        run(1470);
        view(&lo, &hi);
    }
    CHECK(hi - lo == 441);
}

/* ---- golden ---- */

/* A session: recorded at one block size, played with turns between: the same output at every block size, as the host
 * splits blocks at events. */
static const jim_event session[] = {
    { .frame = 0, .type = JIM_EVENT_TAP, .param = 3 },
    { .frame = 100, .type = JIM_EVENT_NOTE_ON, .note = 50, .velocity = 90 },
    { .frame = 9001, .type = JIM_EVENT_NOTE_OFF, .note = 50 },
    { .frame = 9500, .type = JIM_EVENT_NOTE_ON, .note = 60, .velocity = 127 },
    { .frame = 9777, .type = JIM_EVENT_NOTE_ON, .note = 67, .velocity = 64 },
    { .frame = 11003, .type = JIM_EVENT_NOTE_OFF, .note = 60 },
    { .frame = 12000, .type = JIM_EVENT_PARAM, .param = JIM_SAMPLER_LOOP, .value = Q15_MAX / 2 },
    { .frame = 12000, .type = JIM_EVENT_TURN, .param = JIM_SAMPLER_START, .value = 9 },
    { .frame = 12000, .type = JIM_EVENT_TURN, .param = JIM_SAMPLER_LOOP_START, .value = 50 },
    { .frame = 12013, .type = JIM_EVENT_NOTE_ON, .note = 55, .velocity = 100 },
    { .frame = 12500, .type = JIM_EVENT_TAP, .param = 7 },
    { .frame = 12500, .type = JIM_EVENT_NOTE_ON, .note = 79, .velocity = 110 },
    { .frame = 16000, .type = JIM_EVENT_NOTE_OFF, .note = 55 },
    { .frame = 16000, .type = JIM_EVENT_PARAM, .param = JIM_SAMPLER_LOOP, .value = Q15_MAX },
    { .frame = 16000, .type = JIM_HOST_EVENT_EXPRESSION, .param = JIM_HOST_RELEASE, .value = Q15_MAX / 4 },
    { .frame = 16001, .type = JIM_EVENT_NOTE_ON, .note = 36, .velocity = 127 },
    { .frame = 17000, .type = JIM_HOST_EVENT_EXPRESSION, .param = JIM_VOICE_MODE, .value = Q15_MAX / 3 }, /* mono */
    { .frame = 17000, .type = JIM_HOST_EVENT_EXPRESSION, .param = JIM_VOICE_GLIDE, .value = Q15_MAX / 3 },
    { .frame = 17010, .type = JIM_EVENT_NOTE_ON, .note = 48, .velocity = 100 },
    { .frame = 18333, .type = JIM_EVENT_NOTE_ON, .note = 55, .velocity = 120 }, /* a retrigger, gliding */
    { .frame = 19005, .type = JIM_EVENT_BEND, .value = -Q15_MAX / 2 },
    { .frame = 20000, .type = JIM_EVENT_NOTE_OFF, .note = 55 },
    { .frame = 20500, .type = JIM_EVENT_NOTE_OFF, .note = 48 },
    { .frame = 21000, .type = JIM_EVENT_NOTE_OFF, .note = 36 },
    { .frame = 21000, .type = JIM_EVENT_NOTE_OFF, .note = 67 },
    { .frame = 21000, .type = JIM_EVENT_NOTE_OFF, .note = 79 },
};
#define SESSION_EVENTS (sizeof session / sizeof session[0])
#define SESSION_FRAMES 26000u

static uint32_t session_hash(uint32_t block)
{
    fresh();
    /* the input: two sines and a click every 1000 frames */
    const uint32_t a = (uint32_t)((220ull << 32) / 44100u), b = (uint32_t)((331ull << 32) / 44100u);
    for (uint32_t n = 0; n < SESSION_FRAMES; n++) {
        in[n] = (jim_sine_at(a * n) >> 2) + (jim_sine_at(b * n) >> 3) + (n % 1000u < 3u ? 0x20000000 : 0);
    }
    uint32_t hash = TEST_HASH_START, at = 0;
    unsigned next = 0;
    while (at < SESSION_FRAMES) {
        while (next < SESSION_EVENTS && session[next].frame <= at) {
            const jim_event *e = &session[next++];
            if (e->type == JIM_HOST_EVENT_EXPRESSION) {
                jim_expression_host_set(&style, e->param, e->value);
            } else {
                jim_engine_sampler.handle_event(state, e);
            }
        }
        uint32_t n = SESSION_FRAMES - at < block ? SESSION_FRAMES - at : block;
        if (next < SESSION_EVENTS && session[next].frame - at < n) {
            n = session[next].frame - at; /* split at the event, as the host does */
        }
        jim_engine_sampler.process(state, in + at, in + at, out_l, out_r, n);
        hash = test_hash_stereo(hash, out_l, out_r, n);
        at += n;
    }
    return hash;
}

static void test_golden_and_block_size_invariance(void)
{
    const uint32_t h64 = session_hash(64);
    test_print("     session hash ");
    test_print_hex(h64);
    test_print("\n");
    if (GOLDEN != 0u) {
        CHECK_EQ_I(h64, GOLDEN);
    }
    CHECK_EQ_I(session_hash(1), h64);
    CHECK_EQ_I(session_hash(7), h64);
    CHECK_EQ_I(session_hash(32), h64);
    CHECK_EQ_I(session_hash(128), h64);
}

/* M7, E246: with a host the gain is asked of it (the input service's set_gain), the codec's analog stage first (the
 * host's part); what is recorded is the input as it comes, at unity. */
static int32_t asked_gain = -99;
static int gain_ask(const jim_input_service *input, int32_t half_db)
{
    (void)input;
    asked_gain = half_db;
    return 0;
}
static const jim_input_status mic_status = { .route = JIM_ROUTE_MIC };
static const jim_input_service gain_input = { &mic_status, 0, gain_ask, 0, 0 };
static void test_host_gain(void)
{
    for (uint32_t i = 0; i < sizeof state / sizeof state[0]; i++) {
        state[i] = 0;
    }
    jim_module_config config = { .max_frames = 64, .bulk = bulk, .bulk_bytes = jim_engine_sampler.bulk_size,
                                 .input = &gain_input };
    jim_engine_sampler.init(state, &config);
    for (uint32_t n = 0; n < LONG; n++) {
        in[n] = 0x10000000; /* 1/8 full scale */
    }
    send(JIM_EVENT_TAP, 0, 0, 3, 0);
    send(JIM_EVENT_TURN, 0, 0, JIM_SAMPLER_GAIN, 12);
    CHECK_EQ_I(asked_gain, 24); /* +12 dB: the host's to apply */
    send(JIM_EVENT_NOTE_ON, 48, 100, 0, 0);
    run_at(0, 4000, in);
    send(JIM_EVENT_NOTE_OFF, 48, 0, 0, 0);
    const int16_t *data = (const int16_t *)bulk;
    CHECK_EQ_I(data[0], 4096); /* recorded at unity: the host's gain comes before the input reaches it */
}

/* E326: per-note expression (docs/modules.md): a note with an id, pressed, swells (tests/support/expression.h). */
static void test_pressure(void)
{
    fresh();
    sine_input(441);
    record(4410);
    organ();
    send(JIM_EVENT_PARAM, 0, 0, JIM_SAMPLER_LOOP, Q15_MAX / 2); /* looped: a note held sounds on */
    q31 peaks[3];
    CHECK(jim_test_pressure_swells(&jim_engine_sampler, state, 60, peaks));
}

int main(void)
{
    RUN(test_descriptor);
    RUN(test_empty_and_no_memory);
    RUN(test_record_and_play);
    RUN(test_once_ends_without_a_click);
    RUN(test_loops);
    RUN(test_reverse);
    RUN(test_region_controls);
    RUN(test_threshold_and_gain);
    RUN(test_host_gain);
    RUN(test_full);
    RUN(test_save_and_load);
    RUN(test_load_a_bare_sample);
    RUN(test_stop);
    RUN(test_screen);
    RUN(test_voice_envelope);
    RUN(test_voice_modes);
    RUN(test_voice_steal);
    RUN(test_voice_bend);
    RUN(test_zoom);
    RUN(test_golden_and_block_size_invariance);
    RUN(test_pressure);
    return test_summary();
}
