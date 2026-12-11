/*
 * The EQ effect: golden output, block-size invariance, and each band's measured gain.
 *
 * The golden input is the gears engine playing the chords scenario, as for the drive (test_drive.c). The hash is the
 * same on the Mac and in the Blackfin simulator. If you change the sound on purpose, render it and listen first,
 * then update GOLDEN_GEARS_CHORDS and say why in the commit message.
 */
#include "jim/engines/eq.h"
#include "jim/engines/gears.h"
#include "jim/dsp/osc_sine.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "jim/ui.h"
#include "support/test.h"

#define GOLDEN_GEARS_CHORDS 0xd0fe8065u

#define MAX_BLOCK 64u
#define BOOST Q15_MAX /* +12 dB (11.999) */
#define CUT 0         /* -12 dB */

static uint64_t synth_memory[2048];
static uint64_t eq_memory[256];
static q31 eq_bulk[3072]; /* the analyser's ring and FFT buffer (the module's bulk_size) */

/* The EQ's timeline over the chords: a few bands boosted and cut, the mix moved, at frames no block aligns to. */
static const jim_event eq_events[] = {
    { .frame = 0, .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_LOW, .value = 26000 },
    { .frame = 0, .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_700, .value = 4000 },
    { .frame = 0, .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_5K, .value = 30000 },
    { .frame = 30001, .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_HIGH, .value = 0 },
    { .frame = 55003, .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_250, .value = Q15_MAX },
    { .frame = 80007, .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_MIX, .value = 9000 },
    { .frame = 100011, .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_2K, .value = 2000 },
};
#define EQ_EVENTS (sizeof eq_events / sizeof eq_events[0])

static void eq_init(void)
{
    for (uint32_t i = 0; i < sizeof eq_memory / sizeof eq_memory[0]; i++) {
        eq_memory[i] = 0;
    }
    jim_module_config config = { .max_frames = MAX_BLOCK };
    jim_engine_eq.init(eq_memory, &config);
}

static void eq_param(uint8_t param, q15 value)
{
    jim_event e = { .type = JIM_EVENT_PARAM, .param = param, .value = value };
    jim_engine_eq.handle_event(eq_memory, &e);
}

/* Gears' chords through the EQ in place, in blocks of `block`, each EQ event on its exact frame. */
static uint32_t render_hash(uint32_t block)
{
    const jim_scenario *scenario = &jim_scenario_chords;
    jim_runner runner;
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_gears, synth_memory, sizeof synth_memory, block,
                               scenario->events, scenario->event_count),
               JIM_RUNNER_OK);
    eq_init();
    q31 left[MAX_BLOCK], right[MAX_BLOCK];
    uint32_t hash = TEST_HASH_START;
    uint32_t next = 0;
    for (uint32_t done = 0; done < scenario->frames;) {
        uint32_t frames = scenario->frames - done < block ? scenario->frames - done : block;
        jim_runner_render(&runner, left, right, frames);
        for (uint32_t at = 0; at < frames;) {
            while (next < EQ_EVENTS && eq_events[next].frame <= done + at) {
                jim_engine_eq.handle_event(eq_memory, &eq_events[next++]);
            }
            uint32_t run = frames - at;
            if (next < EQ_EVENTS && eq_events[next].frame < done + frames) {
                run = eq_events[next].frame - (done + at);
            }
            jim_engine_eq.process(eq_memory, left + at, right + at, left + at, right + at, run);
            at += run;
        }
        hash = test_hash_stereo(hash, left, right, frames);
        done += frames;
    }
    return hash;
}

/* Long enough for 30 Hz to settle; the peak is measured on the last 4096 frames (two 30 Hz cycles). */
#define LONG 16384u
#define SETTLED (LONG - 4096u)
static q31 in_l[LONG], in_r[LONG], out_l[LONG], out_r[LONG];

/* A sine of `hz`, peak `amplitude` (Q31), the same on both channels. */
static void sine(uint32_t hz, q31 amplitude)
{
    jim_phase phase = 0;
    uint32_t increment = (uint32_t)(((uint64_t)hz << 32) / JIM_SAMPLE_RATE);
    for (uint32_t n = 0; n < LONG; n++) {
        in_l[n] = in_r[n] = q31_mul_q31(jim_sine_at(phase), amplitude);
        phase += increment;
    }
}

static void run(void)
{
    for (uint32_t done = 0; done < LONG; done += MAX_BLOCK) {
        jim_engine_eq.process(eq_memory, in_l + done, in_r + done, out_l + done, out_r + done, MAX_BLOCK);
    }
}

static int32_t peak(const q31 *x)
{
    int32_t most = 0;
    for (uint32_t n = SETTLED; n < LONG; n++) {
        int32_t a = x[n] < 0 ? -x[n] : x[n];
        most = a > most ? a : most;
    }
    return most;
}

/* Output peak over input peak, in thousandths, with only `param` moved to `value` (settled from the start). */
static uint32_t gain_at(uint32_t hz, uint8_t param, q15 value)
{
    sine(hz, 0x0CCCCCCC); /* 0.1: -20 dBFS, room for +12 dB */
    eq_init();
    eq_param(param, value);
    q31 scratch_l[MAX_BLOCK], scratch_r[MAX_BLOCK];
    for (int i = 0; i < 64; i++) { /* the glide settles on silence */
        jim_engine_eq.process(eq_memory, 0, 0, scratch_l, scratch_r, MAX_BLOCK);
    }
    run();
    return (uint32_t)((uint64_t)peak(out_l) * 1000u / (uint64_t)peak(in_l));
}

static void test_descriptor(void)
{
    const jim_module *m = &jim_engine_eq;
    CHECK_EQ_I(m->abi_version, JIM_MODULE_ABI_VERSION);
    CHECK_EQ_I(m->kind, JIM_MODULE_EFFECT);
    CHECK(m->state_size <= sizeof eq_memory);
    for (uint32_t i = 0; i < JIM_PARAM_COUNT; i++) {
        if (i == JIM_ENCODERS + 3u) {
            CHECK(m->params[i].name == 0); /* shift + orange: unused */
            continue;
        }
        CHECK(m->params[i].name != 0);
        uint32_t length = 0;
        while (m->params[i].name[length]) {
            length++;
        }
        CHECK(length <= JIM_NAME_MAX);
    }
    CHECK(m->params[JIM_EQ_PARAM_MIX].name != 0 && m->params[JIM_EQ_PARAM_MIX].name[0] == 'd'); /* orange: dry/wet */
}

/* Flat (every band in the middle), the EQ passes its input bit for bit. */
static void test_flat_is_exact(void)
{
    sine(440, Q31_MAX);
    for (uint32_t n = 0; n < LONG; n++) {
        in_r[n] = (q31)(n * 2654435761u); /* and noise on the right: every bit pattern */
    }
    eq_init();
    run();
    for (uint32_t n = 0; n < LONG; n++) {
        if (out_l[n] != in_l[n] || out_r[n] != in_r[n]) {
            CHECK_EQ_I(out_l[n], in_l[n]);
            CHECK_EQ_I(out_r[n], in_r[n]);
            return;
        }
    }
}

/* E145: the core sends what the screen shows (0..100), so a flat band comes back a step off JIM_EQ_FLAT (16383); it
 * must still be exactly flat, and cost nothing (every filter skipped). */
static void test_flat_through_the_screen(void)
{
    sine(440, Q31_MAX);
    for (uint32_t n = 0; n < LONG; n++) {
        in_r[n] = (q31)(n * 2654435761u);
    }
    eq_init();
    const uint8_t bands[] = { JIM_EQ_PARAM_LOW, JIM_EQ_PARAM_250, JIM_EQ_PARAM_700,
                              JIM_EQ_PARAM_2K,  JIM_EQ_PARAM_5K,  JIM_EQ_PARAM_HIGH };
    for (unsigned b = 0; b < sizeof bands; b++) {
        eq_param(bands[b], (q15)(50 * Q15_MAX / 100)); /* 50 of 100, as the core sends it (audio.c) */
    }
    run();
    for (uint32_t n = 0; n < LONG; n++) {
        if (out_l[n] != in_l[n] || out_r[n] != in_r[n]) {
            CHECK_EQ_I(out_l[n], in_l[n]);
            CHECK_EQ_I(out_r[n], in_r[n]);
            return;
        }
    }
}

/* Within 0.3 dB of the analog value (thousandths): x0.966..1.035. */
static int near_analog(uint32_t got, uint32_t want)
{
    return got * 1000u >= want * 966u && got * 1000u <= want * 1035u;
}

/*
 * Each band at +12 and -12 dB against its analog prototype (E97: analog-matched), at its centre and, for the top
 * bands, above it, where a plain digital design cramps (E96's 5 kHz bell was 1.1 dB off at 14 kHz, its 10 kHz shelf
 * 1.6 dB). The analog values are gen_coefs.py's analog() at these frequencies, in thousandths.
 */
static void test_band_gains(void)
{
    static const struct { uint8_t param; uint32_t hz, up, down; } checks[] = {
        { JIM_EQ_PARAM_LOW, 30, 3922, 255 },     { JIM_EQ_PARAM_250, 250, 3981, 251 },
        { JIM_EQ_PARAM_700, 700, 3981, 251 },    { JIM_EQ_PARAM_2K, 2000, 3981, 251 },
        { JIM_EQ_PARAM_5K, 5000, 3981, 251 },    { JIM_EQ_PARAM_5K, 10000, 1578, 634 },
        { JIM_EQ_PARAM_5K, 15000, 1227, 815 },   { JIM_EQ_PARAM_HIGH, 5000, 1109, 902 },
        { JIM_EQ_PARAM_HIGH, 16000, 3200, 313 }, { JIM_EQ_PARAM_HIGH, 20000, 3590, 279 },
    };
    for (uint32_t i = 0; i < sizeof checks / sizeof checks[0]; i++) {
        uint32_t up = gain_at(checks[i].hz, checks[i].param, BOOST);
        uint32_t down = gain_at(checks[i].hz, checks[i].param, CUT);
        if (!near_analog(up, checks[i].up) || !near_analog(down, checks[i].down)) {
            test_print("     at ");
            test_print_int(checks[i].hz);
            test_print(" Hz: +12 dB x");
            test_print_int(up);
            test_print("/1000 (analog ");
            test_print_int(checks[i].up);
            test_print("), -12 dB x");
            test_print_int(down);
            test_print("/1000 (analog ");
            test_print_int(checks[i].down);
            test_print(")\n");
        }
        CHECK(near_analog(up, checks[i].up));
        CHECK(near_analog(down, checks[i].down));
    }
}

/* A boosted band leaves a frequency far from it nearly alone: 250 Hz at +12 dB, measured at 5 kHz (within 0.5 dB). */
static void test_band_is_local(void)
{
    uint32_t far = gain_at(5000, JIM_EQ_PARAM_250, BOOST);
    CHECK(far >= 944 && far <= 1059);
}

/* Orange at dry: the input, whatever the bands (within the glide's last few LSBs). */
static void test_dry(void)
{
    sine(700, 0x40000000);
    eq_init();
    eq_param(JIM_EQ_PARAM_700, BOOST);
    eq_param(JIM_EQ_PARAM_MIX, 0);
    run();
    for (uint32_t n = SETTLED; n < LONG; n++) {
        int32_t d = out_l[n] - in_l[n];
        CHECK(d < (1 << 17) && d > -(1 << 17));
        if (d >= (1 << 17) || d <= -(1 << 17)) {
            return;
        }
    }
}

/* No input is silence. */
static void test_no_input_is_silence(void)
{
    eq_init();
    eq_param(JIM_EQ_PARAM_LOW, BOOST);
    for (uint32_t n = 0; n < MAX_BLOCK; n++) {
        out_l[n] = out_r[n] = 12345;
    }
    jim_engine_eq.process(eq_memory, 0, 0, out_l, out_r, MAX_BLOCK);
    for (uint32_t n = 0; n < MAX_BLOCK; n++) {
        CHECK_EQ_I(out_l[n], 0);
        CHECK_EQ_I(out_r[n], 0);
    }
}

/* A fresh EQ with the analyser's memory. */
static void eq_init_analyser(void)
{
    for (uint32_t i = 0; i < sizeof eq_memory / sizeof eq_memory[0]; i++) {
        eq_memory[i] = 0;
    }
    jim_module_config config = { .max_frames = MAX_BLOCK, .bulk = eq_bulk, .bulk_bytes = sizeof eq_bulk };
    CHECK(jim_engine_eq.bulk_size <= sizeof eq_bulk);
    jim_engine_eq.init(eq_memory, &config);
}

/* E101: the same, its FFTs in the host's idle scratch (fast memory on the unit) rather than in bulk. */
static q31 idle_scratch[2048];
static void eq_init_analyser_scratch(void)
{
    for (uint32_t i = 0; i < sizeof eq_memory / sizeof eq_memory[0]; i++) {
        eq_memory[i] = 0;
    }
    jim_module_config config = { .max_frames = MAX_BLOCK, .bulk = eq_bulk, .bulk_bytes = sizeof eq_bulk,
                                 .idle_scratch = idle_scratch, .idle_scratch_bytes = sizeof idle_scratch };
    jim_engine_eq.init(eq_memory, &config);
}

static jim_rgb565 pixels[320 * 160];

/* Draw the EQ's screen and return a recorded value ("" if none). */
static const char *drawn(const char *name)
{
    const jim_canvas c = { pixels, 320, 160, 320, 0, 0, 0 };
    jim_ui_begin();
    jim_engine_eq.visual(eq_memory, &c, 6, 2, 314, 66);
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

/*
 * The analyser: a 1 kHz sine at -6 dBFS shows as a peak of about -6 dB in the column holding 1 kHz (within 1.5 dB:
 * Hann scalloping), and the spectrum is low away from it. The curve of a 2 kHz bell at +12 dB peaks at +12 (within
 * 0.5 dB: the columns' centres miss 2 kHz a little) and is flat far from it; flat, it is 0 everywhere.
 */
static void test_analyser(void);

/* E101: the analyser gives the same spectrum and curve with its FFTs in the idle scratch as in bulk memory. */
static void test_analyser_in_scratch(void)
{
    int16_t spectrum[JIM_EQ_COLUMNS], response[JIM_EQ_COLUMNS];
    eq_init_analyser();
    eq_param(JIM_EQ_PARAM_2K, BOOST);
    sine(1000, 0x40000000);
    run();
    jim_engine_eq.idle(eq_memory);
    for (unsigned c = 0; c < JIM_EQ_COLUMNS; c++) {
        spectrum[c] = (int16_t)jim_eq_spectrum(eq_memory, c);
        response[c] = (int16_t)jim_eq_response(eq_memory, c);
    }
    eq_init_analyser_scratch();
    eq_param(JIM_EQ_PARAM_2K, BOOST);
    sine(1000, 0x40000000);
    run();
    jim_engine_eq.idle(eq_memory);
    for (unsigned c = 0; c < JIM_EQ_COLUMNS; c++) {
        CHECK_EQ_I(jim_eq_spectrum(eq_memory, c), spectrum[c]);
        CHECK_EQ_I(jim_eq_response(eq_memory, c), response[c]);
    }
}

static void test_analyser(void)
{
    eq_init_analyser();
    CHECK(jim_engine_eq.animating(eq_memory) == 1); /* no curve yet */
    sine(1000, 0x40000000);
    run();
    jim_engine_eq.idle(eq_memory);
    /* The column of 1 kHz is 36 (gen_coefs.py: 64 log10(50) / 3 = 36.2). */
    unsigned best = 0;
    for (unsigned c = 0; c < JIM_EQ_COLUMNS; c++) {
        best = jim_eq_spectrum(eq_memory, c) > jim_eq_spectrum(eq_memory, best) ? c : best;
    }
    CHECK_EQ_I(best, 36);
    CHECK(jim_eq_spectrum(eq_memory, 36) > -6 * 16 - 24 && jim_eq_spectrum(eq_memory, 36) < -6 * 16 + 24);
    CHECK(jim_eq_spectrum(eq_memory, 10) < -60 * 16); /* about 50 Hz */
    CHECK(jim_eq_spectrum(eq_memory, 60) < -60 * 16); /* about 15 kHz */
    for (unsigned c = 0; c < JIM_EQ_COLUMNS; c++) {
        CHECK(jim_eq_response(eq_memory, c) >= -1 && jim_eq_response(eq_memory, c) <= 1); /* flat: 0 within 1/16 dB */
    }
    CHECK(text_is(drawn("eq.2k"), "+0.0 dB"));
    CHECK(text_is(drawn("eq.mix"), "wet 100%"));

    eq_param(JIM_EQ_PARAM_2K, BOOST);
    run(); /* the glide settles */
    CHECK(jim_engine_eq.animating(eq_memory) == 1); /* sound, and a stale curve */
    jim_engine_eq.idle(eq_memory);
    unsigned top = 0;
    for (unsigned c = 0; c < JIM_EQ_COLUMNS; c++) {
        top = jim_eq_response(eq_memory, c) > jim_eq_response(eq_memory, top) ? c : top;
    }
    CHECK(jim_eq_response(eq_memory, top) > 12 * 16 - 8 && jim_eq_response(eq_memory, top) < 12 * 16 + 8);
    CHECK(top == 42 || top == 43); /* 2 kHz is column 42.7 */
    CHECK(jim_eq_response(eq_memory, 10) >= -2 && jim_eq_response(eq_memory, 10) <= 2); /* 50 Hz: untouched */
    CHECK(text_is(drawn("eq.2k"), "+12.0 dB"));
}

/* E104 (the owner): the analyser shows what comes out of the EQ, not what goes in. A 2 kHz sine at -24 dBFS through the
 * 2 kHz band boosted 12 dB shows about 12 dB higher in its column than without the boost. */
static void test_analyser_after_the_eq(void)
{
    eq_init_analyser();
    sine(2000, 0x08000000); /* -24 dBFS: room for +12 without clipping */
    run();
    jim_engine_eq.idle(eq_memory);
    const int32_t flat = jim_eq_spectrum(eq_memory, 42) > jim_eq_spectrum(eq_memory, 43) ? jim_eq_spectrum(eq_memory, 42)
                                                                                        : jim_eq_spectrum(eq_memory, 43);
    eq_init_analyser();
    eq_param(JIM_EQ_PARAM_2K, BOOST);
    sine(2000, 0x08000000); /* -24 dBFS: room for +12 without clipping */
    run();
    run(); /* the glide settles, and the ring holds only boosted sound */
    for (int i = 0; i < 40; i++) {
        jim_engine_eq.idle(eq_memory); /* the display's fall: a frame at a time */
    }
    const int32_t boosted = jim_eq_spectrum(eq_memory, 42) > jim_eq_spectrum(eq_memory, 43)
                                ? jim_eq_spectrum(eq_memory, 42) : jim_eq_spectrum(eq_memory, 43);
    CHECK(boosted - flat > 10 * 16 && boosted - flat < 14 * 16); /* about 12 dB louder: the spectrum is the output's */
}

/* Without bulk memory there is no analyser: idle() does nothing, the screen says so, the audio is unchanged. */
static void test_no_analyser_memory(void)
{
    eq_init();
    jim_engine_eq.idle(eq_memory);
    CHECK(jim_engine_eq.animating(eq_memory) == 0);
    CHECK(text_is(drawn("eq.mix"), "wet 100%"));
}

static void test_golden(void)
{
    uint32_t reference = render_hash(32);
    if (reference != GOLDEN_GEARS_CHORDS) {
        test_print("     gears chords through the eq: hash ");
        test_print_hex(reference);
        test_print("\n");
    }
    CHECK(reference == GOLDEN_GEARS_CHORDS);
}

/* Events and blocks: any block size gives the golden's bits (a run of its own: each render is long in the
 * Blackfin simulator, so the golden and this run side by side). */
static void test_block_size_invariance(void)
{
    CHECK(render_hash(7) == GOLDEN_GEARS_CHORDS);
#ifdef JIM_TEST_HOST
    CHECK(render_hash(64) == GOLDEN_GEARS_CHORDS);
    CHECK(render_hash(1) == GOLDEN_GEARS_CHORDS);
#endif
}

int main(void)
{
    test_print("test_eq\n");
    RUN(test_descriptor);
    RUN(test_flat_is_exact);
    RUN(test_flat_through_the_screen);
    RUN(test_no_input_is_silence);
    RUN(test_band_gains);
    RUN(test_band_is_local);
    RUN(test_dry);
    RUN(test_analyser);
    RUN(test_analyser_in_scratch);
    RUN(test_analyser_after_the_eq);
    RUN(test_no_analyser_memory);
    RUN(test_golden);
    RUN(test_block_size_invariance);
    return test_summary();
}
