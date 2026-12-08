/*
 * Opto, the optical leveller (E19x-optofilter): golden output, block-size invariance and what each control does: the
 * ratio of each mode, the make-up gain, the two-stage release, the mix.
 *
 * The golden is Gears' chords through it (a synth's effect slot; the master rack is the same code). If you change the
 * sound on purpose, render it and listen first, then update GOLDEN_GEARS_CHORDS and say why in the commit message.
 */
#include "jim/engines/opto.h"
#include "jim/engines/gears.h"
#include "jim/dsp/osc_sine.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "support/test.h"

#define GOLDEN_GEARS_CHORDS 0x050172b5u

#define MAX_BLOCK 64u
#define STATE_WORDS 2048u

static uint64_t synth_memory[STATE_WORDS];
static uint64_t opto_memory[64];

/* Its own timeline over the chords: each control moved, at frames no block size aligns to. */
static const jim_event opto_events[] = {
    { .frame = 20000, .type = JIM_EVENT_PARAM, .param = JIM_OPTO_PARAM_REDUCTION, .value = 26000 },
    { .frame = 45001, .type = JIM_EVENT_PARAM, .param = JIM_OPTO_PARAM_MODE, .value = Q15_MAX },
    { .frame = 60011, .type = JIM_EVENT_PARAM, .param = JIM_OPTO_PARAM_TUBE, .value = 30000 },
    { .frame = 70003, .type = JIM_EVENT_PARAM, .param = JIM_OPTO_PARAM_MIX, .value = 12000 },
    { .frame = 90007, .type = JIM_EVENT_PARAM, .param = JIM_OPTO_PARAM_GAIN, .value = 16000 },
};
#define OPTO_EVENTS (sizeof opto_events / sizeof opto_events[0])

static void opto_init(void)
{
    for (uint32_t i = 0; i < sizeof opto_memory / sizeof opto_memory[0]; i++) {
        opto_memory[i] = 0;
    }
    jim_module_config config = { .max_frames = MAX_BLOCK };
    jim_engine_opto.init(opto_memory, &config);
}

static void opto_param(uint8_t param, q15 value)
{
    jim_event e = { .type = JIM_EVENT_PARAM, .param = param, .value = value };
    jim_engine_opto.handle_event(opto_memory, &e);
}

/* Gears' chords through it in place, in host blocks of `block` frames, its events on their exact frames. */
static uint32_t render_hash(uint32_t block)
{
    const jim_scenario *scenario = &jim_scenario_chords;
    jim_runner runner;
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_gears, synth_memory, sizeof synth_memory, block,
                               scenario->events, scenario->event_count),
               JIM_RUNNER_OK);
    opto_init();
    q31 left[MAX_BLOCK], right[MAX_BLOCK];
    uint32_t hash = TEST_HASH_START;
    uint32_t next = 0;
    for (uint32_t done = 0; done < scenario->frames;) {
        uint32_t frames = scenario->frames - done < block ? scenario->frames - done : block;
        jim_runner_render(&runner, left, right, frames);
        for (uint32_t at = 0; at < frames;) {
            while (next < OPTO_EVENTS && opto_events[next].frame <= done + at) {
                jim_engine_opto.handle_event(opto_memory, &opto_events[next++]);
            }
            uint32_t run = frames - at;
            if (next < OPTO_EVENTS && opto_events[next].frame < done + frames) {
                run = opto_events[next].frame - (done + at);
            }
            jim_engine_opto.process(opto_memory, left + at, right + at, left + at, right + at, run);
            at += run;
        }
        hash = test_hash_stereo(hash, left, right, frames);
        done += frames;
    }
    return hash;
}

#define LONG 16384u
#define SETTLED (LONG - 4096u)
static q31 in_l[LONG], in_r[LONG], out_l[LONG], out_r[LONG];

/* A sine at `note`, peak `amplitude`, on both channels, from `from` to `to`. */
static void sine(uint32_t from, uint32_t to, uint8_t note, q15 amplitude)
{
    jim_phase phase = 0;
    const uint32_t increment = jim_note_to_increment(note);
    for (uint32_t n = from; n < to; n++) {
        in_l[n] = in_r[n] = q15_mul_q31(jim_sine_q15_at(phase), amplitude);
        phase += increment;
    }
}

static void controls(q15 reduction, q15 gain, q15 mix, q15 mode, q15 tube)
{
    opto_init();
    opto_param(JIM_OPTO_PARAM_REDUCTION, reduction);
    opto_param(JIM_OPTO_PARAM_GAIN, gain);
    opto_param(JIM_OPTO_PARAM_MIX, mix);
    opto_param(JIM_OPTO_PARAM_MODE, mode);
    opto_param(JIM_OPTO_PARAM_TUBE, tube);
}

/* The input through it in blocks of 64, `times` over (the state carries on: a long steady signal). */
static void run(uint32_t times)
{
    for (uint32_t t = 0; t < times; t++) {
        for (uint32_t done = 0; done < LONG; done += MAX_BLOCK) {
            jim_engine_opto.process(opto_memory, in_l + done, in_r + done, out_l + done, out_r + done, MAX_BLOCK);
        }
    }
}

static int32_t absolute(q31 x)
{
    return x < 0 ? (x == Q31_MIN ? Q31_MAX : -x) : x;
}

/* The largest |x| from `from` to `to`. */
static int32_t peak(const q31 *x, uint32_t from, uint32_t to)
{
    int32_t most = 0;
    for (uint32_t n = from; n < to; n++) {
        int32_t a = absolute(x[n]);
        most = a > most ? a : most;
    }
    return most;
}

/* A steady sine's level out, settled (three passes: 1.1 s), for its level in. */
static int32_t steady(uint8_t note, q15 amplitude)
{
    sine(0, LONG, note, amplitude);
    run(3);
    return peak(out_l, SETTLED, LONG);
}

static void test_descriptor(void)
{
    const jim_module *m = &jim_engine_opto;
    CHECK_EQ_I(m->abi_version, JIM_MODULE_ABI_VERSION);
    CHECK_EQ_I(m->kind, JIM_MODULE_EFFECT);
    CHECK(m->state_size <= sizeof opto_memory);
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
        test_print("     gears chords through opto: hash ");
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

/* No input is silence in: silence out, exactly, however it is set. */
static void test_no_input_is_silence(void)
{
    controls(Q15_MAX, Q15_MAX, Q15_MAX, 0, Q15_MAX);
    for (uint32_t n = 0; n < MAX_BLOCK; n++) {
        out_l[n] = out_r[n] = 12345;
    }
    jim_engine_opto.process(opto_memory, 0, 0, out_l, out_r, MAX_BLOCK);
    for (uint32_t n = 0; n < MAX_BLOCK; n++) {
        CHECK_EQ_I(out_l[n], 0);
        CHECK_EQ_I(out_r[n], 0);
    }
}

/* In place gives the same bits as separate buffers. */
static void test_in_place(void)
{
    sine(0, LONG, 57, 20000);
    for (uint32_t n = 0; n < LONG; n++) {
        in_r[n] = -in_r[n] >> 1;
    }
    controls(26000, 9000, 25000, 0, 20000);
    run(1);
    static q31 keep_l[LONG], keep_r[LONG];
    for (uint32_t n = 0; n < LONG; n++) {
        keep_l[n] = out_l[n], keep_r[n] = out_r[n];
        out_l[n] = in_l[n], out_r[n] = in_r[n];
    }
    controls(26000, 9000, 25000, 0, 20000);
    for (uint32_t done = 0; done < LONG; done += MAX_BLOCK) {
        jim_engine_opto.process(opto_memory, out_l + done, out_r + done, out_l + done, out_r + done, MAX_BLOCK);
    }
    for (uint32_t n = 0; n < LONG; n++) {
        CHECK_EQ_I(out_l[n], keep_l[n]);
        CHECK_EQ_I(out_r[n], keep_r[n]);
    }
}

/* Reduction 0, gain 0 dB, no tube: the input passes, but for the DC blocker's phase at 220 Hz (within 4%). */
static void test_clean_when_off(void)
{
    controls(0, 0, Q15_MAX, 0, 0);
    sine(0, LONG, 57, 20000);
    run(1);
    int32_t worst = 0;
    for (uint32_t n = SETTLED; n < LONG; n++) {
        int32_t error = absolute(out_l[n] - in_l[n]);
        worst = error > worst ? error : worst;
    }
    CHECK(worst < q15_to_q31(20000) / 25);
}

/* Gain at its top is +30 dB (31.6x), below the threshold. */
static void test_makeup_gain(void)
{
    controls(0, Q15_MAX, Q15_MAX, 0, 0);
    const int32_t out = steady(69, 300);
    const int32_t in = q15_to_q31(300);
    CHECK((int64_t)out > (int64_t)in * 29 && (int64_t)out < (int64_t)in * 34);
}

/* Well above the threshold, 20 dB more in gives about 6.7 dB more out compressing (3:1: 2.16x), about 1.7 dB limiting
 * (12:1: 1.21x). */
static void test_ratios(void)
{
    controls(Q15_MAX, 0, Q15_MAX, 0, 0); /* the threshold at -46 dBFS */
    int32_t quiet = steady(69, 1638);    /* -26 dBFS */
    controls(Q15_MAX, 0, Q15_MAX, 0, 0);
    int32_t loud = steady(69, 16384);    /* -6 dBFS */
    CHECK((int64_t)loud * 10 > (int64_t)quiet * 18 && (int64_t)loud * 10 < (int64_t)quiet * 26);
    CHECK(loud < 16384 * 65536 / 8); /* and it is reduced: over 18 dB at -6 dBFS */
    controls(Q15_MAX, 0, Q15_MAX, Q15_MAX, 0);
    quiet = steady(69, 1638);
    controls(Q15_MAX, 0, Q15_MAX, Q15_MAX, 0);
    loud = steady(69, 16384);
    CHECK((int64_t)loud * 100 > (int64_t)quiet * 105 && (int64_t)loud * 100 < (int64_t)quiet * 145);
}

/* The two-stage release: after a long squeeze it lets go more slowly than after a short peak. A quiet probe tone,
 * below the threshold, after a loud burst: 300 ms after the burst its level is lower after 1.5 s of burst than after
 * 50 ms. */
static int32_t after_burst(uint32_t burst_frames)
{
    controls(22000, 0, Q15_MAX, 0, 0); /* the threshold at -30 dBFS */
    uint32_t left = burst_frames;
    while (left > 0) { /* the burst, -6 dBFS */
        const uint32_t now = left < LONG ? left : LONG;
        sine(0, now, 69, 16384);
        for (uint32_t done = 0; done < now; done += MAX_BLOCK) {
            const uint32_t f = now - done < MAX_BLOCK ? now - done : MAX_BLOCK;
            jim_engine_opto.process(opto_memory, in_l + done, in_r + done, out_l + done, out_r + done, f);
        }
        left -= now;
    }
    sine(0, LONG, 69, 100); /* the probe, -50 dBFS: 370 ms */
    run(1);
    return peak(out_l, 13230 - 441, 13230 + 441); /* about 300 ms after */
}

static void test_two_stage_release(void)
{
    const int32_t short_burst = after_burst(2205);
    const int32_t long_burst = after_burst(66150);
    CHECK((int64_t)long_burst * 10 < (int64_t)short_burst * 8); /* at least 2 dB more reduction left */
    CHECK(short_burst > q15_to_q31(100) * 8 / 10); /* the short one nearly gone (within 2 dB) */
}

/* Mix at 0 is the dry signal, however hard it compresses. */
static void test_mix_dry(void)
{
    controls(Q15_MAX, Q15_MAX, 0, Q15_MAX, Q15_MAX);
    sine(0, LONG, 57, 20000);
    run(1);
    for (uint32_t n = SETTLED; n < LONG; n++) {
        CHECK(absolute(out_l[n] - in_l[n]) < (1 << 17));
    }
}

/* Driven as hard as it goes (full scale, no reduction, +30 dB, tube full), it saturates, never wraps: the output
 * keeps the input's sign. */
static void test_saturates(void)
{
    controls(0, Q15_MAX, Q15_MAX, 0, Q15_MAX);
    sine(0, LONG, 45, Q15_MAX);
    run(1);
    for (uint32_t n = SETTLED; n < LONG; n++) {
        if (absolute(in_l[n]) > (1 << 28)) {
            CHECK((out_l[n] < 0) == (in_l[n] < 0));
        }
    }
}

int main(void)
{
    test_print("test_opto\n");
    RUN(test_descriptor);
    RUN(test_no_input_is_silence);
    RUN(test_in_place);
    RUN(test_clean_when_off);
    RUN(test_makeup_gain);
    RUN(test_ratios);
    RUN(test_two_stage_release);
    RUN(test_mix_dry);
    RUN(test_saturates);
    RUN(test_golden);
    RUN(test_block_size_invariance);
    return test_summary();
}
