/*
 * Filter, the multimode filter (E19x-optofilter): golden output, block-size invariance and what each control does:
 * each mode's pass and stop bands, the resonance's peak and its bound, the envelope, the drive, the mix.
 *
 * The golden is Gears' chords through it. If you change the sound on purpose, render it and listen first, then update
 * GOLDEN_GEARS_CHORDS and say why in the commit message.
 */
#include "jim/engines/filter.h"
#include "jim/engines/gears.h"
#include "jim/dsp/osc_sine.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "support/test.h"

#define GOLDEN_GEARS_CHORDS 0x2e05dc4du

#define MAX_BLOCK 64u
#define STATE_WORDS 2048u

static uint64_t synth_memory[STATE_WORDS];
static uint64_t filter_memory[64];

/* Its own timeline over the chords: each control moved, at frames no block size aligns to. */
static const jim_event filter_events[] = {
    { .frame = 15000, .type = JIM_EVENT_PARAM, .param = JIM_FILTER_PARAM_ENVELOPE, .value = 20000 },
    { .frame = 20000, .type = JIM_EVENT_PARAM, .param = JIM_FILTER_PARAM_CUTOFF, .value = 12000 },
    { .frame = 30005, .type = JIM_EVENT_PARAM, .param = JIM_FILTER_PARAM_RESONANCE, .value = 30000 },
    { .frame = 45001, .type = JIM_EVENT_PARAM, .param = JIM_FILTER_PARAM_MODE, .value = 16000 },
    { .frame = 60011, .type = JIM_EVENT_PARAM, .param = JIM_FILTER_PARAM_DRIVE, .value = 25000 },
    { .frame = 70003, .type = JIM_EVENT_PARAM, .param = JIM_FILTER_PARAM_MIX, .value = 20000 },
    { .frame = 90007, .type = JIM_EVENT_PARAM, .param = JIM_FILTER_PARAM_MODE, .value = Q15_MAX },
};
#define FILTER_EVENTS (sizeof filter_events / sizeof filter_events[0])

static void filter_init(void)
{
    for (uint32_t i = 0; i < sizeof filter_memory / sizeof filter_memory[0]; i++) {
        filter_memory[i] = 0;
    }
    jim_module_config config = { .max_frames = MAX_BLOCK };
    jim_engine_filter.init(filter_memory, &config);
}

static void filter_param(uint8_t param, q15 value)
{
    jim_event e = { .type = JIM_EVENT_PARAM, .param = param, .value = value };
    jim_engine_filter.handle_event(filter_memory, &e);
}

/* Gears' chords through it in place, in host blocks of `block` frames, its events on their exact frames. */
static uint32_t render_hash(uint32_t block)
{
    const jim_scenario *scenario = &jim_scenario_chords;
    jim_runner runner;
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_gears, synth_memory, sizeof synth_memory, block,
                               scenario->events, scenario->event_count),
               JIM_RUNNER_OK);
    filter_init();
    q31 left[MAX_BLOCK], right[MAX_BLOCK];
    uint32_t hash = TEST_HASH_START;
    uint32_t next = 0;
    for (uint32_t done = 0; done < scenario->frames;) {
        uint32_t frames = scenario->frames - done < block ? scenario->frames - done : block;
        jim_runner_render(&runner, left, right, frames);
        for (uint32_t at = 0; at < frames;) {
            while (next < FILTER_EVENTS && filter_events[next].frame <= done + at) {
                jim_engine_filter.handle_event(filter_memory, &filter_events[next++]);
            }
            uint32_t run = frames - at;
            if (next < FILTER_EVENTS && filter_events[next].frame < done + frames) {
                run = filter_events[next].frame - (done + at);
            }
            jim_engine_filter.process(filter_memory, left + at, right + at, left + at, right + at, run);
            at += run;
        }
        hash = test_hash_stereo(hash, left, right, frames);
        done += frames;
    }
    return hash;
}

#define LONG 8192u
#define SETTLED (LONG - 2048u)
static q31 in_l[LONG], in_r[LONG], out_l[LONG], out_r[LONG];

static void sine(uint8_t note, q15 amplitude)
{
    jim_phase phase = 0;
    const uint32_t increment = jim_note_to_increment(note);
    for (uint32_t n = 0; n < LONG; n++) {
        in_l[n] = in_r[n] = q15_mul_q31(jim_sine_q15_at(phase), amplitude);
        phase += increment;
    }
}

/* The cutoff control for a MIDI note: 16 + 112 v semitones. */
static q15 cutoff_at(int note)
{
    return (q15)((note - 16) * 32768 / 112);
}

static void controls(q15 cutoff, q15 resonance, q15 mode, q15 envelope, q15 drive, q15 mix)
{
    filter_init();
    filter_param(JIM_FILTER_PARAM_CUTOFF, cutoff);
    filter_param(JIM_FILTER_PARAM_RESONANCE, resonance);
    filter_param(JIM_FILTER_PARAM_MODE, mode);
    filter_param(JIM_FILTER_PARAM_ENVELOPE, envelope);
    filter_param(JIM_FILTER_PARAM_DRIVE, drive);
    filter_param(JIM_FILTER_PARAM_MIX, mix);
    q31 scratch_l[MAX_BLOCK], scratch_r[MAX_BLOCK];
    for (int i = 0; i < 32; i++) { /* 2048 frames of silence: the glides settle */
        jim_engine_filter.process(filter_memory, 0, 0, scratch_l, scratch_r, MAX_BLOCK);
    }
}

static void run(void)
{
    for (uint32_t done = 0; done < LONG; done += MAX_BLOCK) {
        jim_engine_filter.process(filter_memory, in_l + done, in_r + done, out_l + done, out_r + done, MAX_BLOCK);
    }
}

static int32_t absolute(q31 x)
{
    return x < 0 ? (x == Q31_MIN ? Q31_MAX : -x) : x;
}

static int32_t peak(const q31 *x)
{
    int32_t most = 0;
    for (uint32_t n = SETTLED; n < LONG; n++) {
        int32_t a = absolute(x[n]);
        most = a > most ? a : most;
    }
    return most;
}

/* A sine's settled peak out, as a fraction of its peak in, x1000. */
static int32_t gain_x1000(uint8_t note, q15 amplitude)
{
    sine(note, amplitude);
    run();
    return (int32_t)((int64_t)peak(out_l) * 1000 / q15_to_q31(amplitude));
}

static void test_descriptor(void)
{
    const jim_module *m = &jim_engine_filter;
    CHECK_EQ_I(m->abi_version, JIM_MODULE_ABI_VERSION);
    CHECK_EQ_I(m->kind, JIM_MODULE_EFFECT);
    CHECK(m->state_size <= sizeof filter_memory);
    for (uint32_t i = 0; i < JIM_PARAM_COUNT; i++) {
        if (m->params[i].name == 0) {
            CHECK(i >= JIM_ENCODERS);
            continue;
        }
        uint32_t length = 0;
        while (m->params[i].name[length]) {
            length++;
        }
        CHECK(length <= JIM_NAME_MAX);
    }
}

static void test_golden(void)
{
    uint32_t reference = render_hash(32);
    if (reference != GOLDEN_GEARS_CHORDS) {
        test_print("     gears chords through the filter: hash ");
        test_print_hex(reference);
        test_print("\n");
    }
    CHECK(reference == GOLDEN_GEARS_CHORDS);
}

static void test_block_size_invariance(void)
{
    CHECK(render_hash(7) == GOLDEN_GEARS_CHORDS);
#ifdef JIM_TEST_HOST
    CHECK(render_hash(64) == GOLDEN_GEARS_CHORDS);
    CHECK(render_hash(1) == GOLDEN_GEARS_CHORDS);
#endif
}

static void test_no_input_is_silence(void)
{
    controls(cutoff_at(60), Q15_MAX, 16384, Q15_MAX, Q15_MAX, Q15_MAX);
    for (uint32_t n = 0; n < MAX_BLOCK; n++) {
        out_l[n] = out_r[n] = 12345;
    }
    jim_engine_filter.process(filter_memory, 0, 0, out_l, out_r, MAX_BLOCK);
    for (uint32_t n = 0; n < MAX_BLOCK; n++) {
        CHECK_EQ_I(out_l[n], 0);
        CHECK_EQ_I(out_r[n], 0);
    }
}

static void test_in_place(void)
{
    sine(57, 20000);
    for (uint32_t n = 0; n < LONG; n++) {
        in_r[n] = -in_r[n] >> 1;
    }
    controls(cutoff_at(70), 25000, 9000, 20000, 15000, 25000);
    run();
    static q31 keep_l[LONG], keep_r[LONG];
    for (uint32_t n = 0; n < LONG; n++) {
        keep_l[n] = out_l[n], keep_r[n] = out_r[n];
        out_l[n] = in_l[n], out_r[n] = in_r[n];
    }
    controls(cutoff_at(70), 25000, 9000, 20000, 15000, 25000);
    for (uint32_t done = 0; done < LONG; done += MAX_BLOCK) {
        jim_engine_filter.process(filter_memory, out_l + done, out_r + done, out_l + done, out_r + done, MAX_BLOCK);
    }
    for (uint32_t n = 0; n < LONG; n++) {
        CHECK_EQ_I(out_l[n], keep_l[n]);
        CHECK_EQ_I(out_r[n], keep_r[n]);
    }
}

/* Low-pass at about 200 Hz (note 55), no resonance: 50 Hz passes (-0.5 dB in theory), 5 kHz is 50 dB down. */
static void test_low_pass(void)
{
    controls(cutoff_at(55), 0, 0, 0, 0, Q15_MAX);
    const int32_t low = gain_x1000(31, 8000);
    CHECK(low > 850 && low < 1050);
    const int32_t high = gain_x1000(111, 8000);
    CHECK(high < 10);
}

/* High-pass at about 2 kHz (note 95): the reverse. */
static void test_high_pass(void)
{
    controls(cutoff_at(95), 0, Q15_MAX, 0, 0, Q15_MAX);
    const int32_t high = gain_x1000(119, 8000); /* 8 kHz */
    CHECK(high > 850 && high < 1050);
    const int32_t low = gain_x1000(55, 8000); /* 200 Hz */
    CHECK(low < 15);
}

/* Band-pass at about 1 kHz (note 83): unity at its centre without resonance, down either side. */
static void test_band_pass(void)
{
    controls(cutoff_at(83), 0, 16384, 0, 0, Q15_MAX);
    const int32_t centre = gain_x1000(83, 8000);
    CHECK(centre > 850 && centre < 1100);
    CHECK(gain_x1000(47, 8000) < 300);  /* three octaves below: 0.25 at Q 0.5, 6 dB an octave */
    CHECK(gain_x1000(119, 8000) < 300); /* three above */
}

/* Resonance at its top: a quiet sine at the cutoff comes out over 15x louder (Q 25). Loud, it rounds off at full
 * scale: never wraps, so it crosses zero as often as the input does. */
static void test_resonance(void)
{
    controls(cutoff_at(69), Q15_MAX, 0, 0, 0, Q15_MAX);
    CHECK(gain_x1000(69, 300) > 15000);
    controls(cutoff_at(69), Q15_MAX, 0, 0, 0, Q15_MAX);
    sine(69, Q15_MAX);
    run();
    CHECK(peak(out_l) > Q31_MAX / 10 * 8);
    int crossings_in = 0, crossings_out = 0;
    for (uint32_t n = SETTLED + 1; n < LONG; n++) {
        crossings_in += (in_l[n] < 0) != (in_l[n - 1] < 0);
        crossings_out += (out_l[n] < 0) != (out_l[n - 1] < 0);
    }
    CHECK(crossings_out >= crossings_in - 2 && crossings_out <= crossings_in + 2);
}

/* The envelope opens it: a loud 2 kHz sine through a 200 Hz low-pass is much louder with the envelope on. */
static void test_envelope(void)
{
    controls(cutoff_at(55), 0, 0, 0, 0, Q15_MAX);
    const int32_t closed = gain_x1000(95, 24000);
    controls(cutoff_at(55), 0, 0, Q15_MAX, 0, Q15_MAX);
    const int32_t open = gain_x1000(95, 24000);
    CHECK(open > closed * 8);
}

/* Drive at its top: 16x in, a quarter out: a quiet sine in the pass band 4x louder. */
static void test_drive(void)
{
    controls(cutoff_at(100), 0, 0, 0, Q15_MAX, Q15_MAX);
    const int32_t g = gain_x1000(57, 200);
    CHECK(g > 3500 && g < 4500);
}

static void test_mix_dry(void)
{
    controls(cutoff_at(40), Q15_MAX, 0, Q15_MAX, Q15_MAX, 0);
    sine(57, 20000);
    run();
    for (uint32_t n = SETTLED; n < LONG; n++) {
        CHECK(absolute(out_l[n] - in_l[n]) < (1 << 17));
    }
}

int main(void)
{
    test_print("test_filter\n");
    RUN(test_descriptor);
    RUN(test_no_input_is_silence);
    RUN(test_in_place);
    RUN(test_low_pass);
    RUN(test_high_pass);
    RUN(test_band_pass);
    RUN(test_resonance);
    RUN(test_envelope);
    RUN(test_drive);
    RUN(test_mix_dry);
    RUN(test_golden);
    RUN(test_block_size_invariance);
    return test_summary();
}
