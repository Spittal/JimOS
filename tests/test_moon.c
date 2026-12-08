/*
 * Moon, the tape echo: each head's echo where the time puts it, as loud as went in; the loop dying away below a gain
 * of 1 and singing on, bounded, above it; turning heads off without a click; short or no bulk; the scratch's two
 * places; a golden hash and block-size invariance.
 *
 * The golden's input is the gears engine playing the chords scenario, with a second of tail. The hash is the same on
 * the Mac and in the Blackfin simulator. If you change the sound on purpose, render it and listen first, then update
 * GOLDEN_GEARS_CHORDS and say why in the commit message.
 */
#include "jim/engines/moon.h"
#include "jim/engines/gears.h"
#include "jim/dsp/osc_sine.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "support/test.h"

#define GOLDEN_GEARS_CHORDS 0x62babcabu

#define MAX_BLOCK 512u
#define RATE 44100u

static uint64_t synth_memory[2048];
static uint64_t fx_memory[32];
static uint64_t bulk[184000u / 8u];
static int32_t fast_scratch[256];

static q15 choice_value(uint32_t i, uint32_t n)
{
    return (q15)((i * (uint32_t)Q15_MAX) / (n - 1u));
}
enum { HEADS_1, HEADS_2, HEADS_3, HEADS_12, HEADS_23, HEADS_13, HEADS_123 };

static void start(uint32_t bulk_bytes, int with_scratch)
{
    for (uint32_t i = 0; i < sizeof fx_memory / sizeof fx_memory[0]; i++) {
        fx_memory[i] = 0;
    }
    for (uint32_t i = 0; i < sizeof bulk / sizeof bulk[0]; i++) {
        bulk[i] = 0;
    }
    CHECK(jim_engine_moon.bulk_size <= sizeof bulk);
    CHECK(jim_engine_moon.state_size <= sizeof fx_memory);
    jim_module_config config = {
        .max_frames = MAX_BLOCK,
        .bulk = bulk_bytes != 0u ? bulk : 0,
        .bulk_bytes = bulk_bytes,
        .audio_scratch = with_scratch ? fast_scratch : 0,
        .audio_scratch_bytes = with_scratch ? sizeof fast_scratch : 0u,
    };
    jim_engine_moon.init(fx_memory, &config);
}

static void param(uint8_t p, q15 value)
{
    jim_event e = { .type = JIM_EVENT_PARAM, .param = p, .value = value };
    jim_engine_moon.handle_event(fx_memory, &e);
}

static void run(const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r, uint32_t frames)
{
    for (uint32_t done = 0; done < frames;) {
        uint32_t n = frames - done < 64u ? frames - done : 64u;
        jim_engine_moon.process(fx_memory, in_l ? in_l + done : 0, in_r ? in_r + done : 0, out_l + done,
                                out_r + done, n);
        done += n;
    }
}

/* A clean tape: no wow, open tone, no drive, no spread, fully wet; the time, heads and feedback given; settled. */
static void clean(q15 time, uint32_t heads, q15 feedback)
{
    param(JIM_MOON_PARAM_TIME, time);
    param(JIM_MOON_PARAM_HEADS, choice_value(heads, 7));
    param(JIM_MOON_PARAM_FEEDBACK, feedback);
    param(JIM_MOON_PARAM_MIX, Q15_MAX);
    param(JIM_MOON_PARAM_WOW, 0);
    param(JIM_MOON_PARAM_TONE, Q15_MAX);
    param(JIM_MOON_PARAM_DRIVE, 0);
    param(JIM_MOON_PARAM_SPREAD, 0);
    static q31 scratch_l[64], scratch_r[64];
    for (int i = 0; i < 2000; i++) { /* the glides settle, the time too (half a frame a frame) */
        run(0, 0, scratch_l, scratch_r, 64);
    }
}

static int32_t absolute(q31 x)
{
    return x < 0 ? (x == Q31_MIN ? Q31_MAX : -x) : x;
}

#define LONG (RATE * 2u)
static q31 in_l[LONG], in_r[LONG], out_l[LONG], out_r[LONG];

static void clear_input(void)
{
    for (uint32_t n = 0; n < LONG; n++) {
        in_l[n] = in_r[n] = 0;
    }
}

/* Where out_l is loudest in [from, to). */
static uint32_t loudest(uint32_t from, uint32_t to)
{
    uint32_t at = from;
    for (uint32_t n = from; n < to; n++) {
        at = absolute(out_l[n]) > absolute(out_l[at]) ? n : at;
    }
    return at;
}

/* Root mean square of out_l[from..to), in units of 2^-16 of full scale. */
static uint32_t rms(uint32_t from, uint32_t to)
{
    uint64_t sum = 0;
    for (uint32_t n = from; n < to; n++) {
        int32_t v = out_l[n] >> 15;
        sum += (uint64_t)((int64_t)v * v);
    }
    uint64_t mean = sum / (to - from), r = 0;
    while ((r + 1u) * (r + 1u) <= mean) {
        r++;
    }
    return (uint32_t)r;
}

static void test_descriptor(void)
{
    const jim_module *m = &jim_engine_moon;
    CHECK_EQ_I(m->abi_version, JIM_MODULE_ABI_VERSION);
    CHECK_EQ_I(m->kind, JIM_MODULE_EFFECT);
    CHECK(m->flags & JIM_FLAG_TAIL);
    for (uint32_t i = 0; i < JIM_PARAM_COUNT; i++) {
        if (i < JIM_ENCODERS) {
            CHECK(m->params[i].name != 0);
        }
        for (const char *name = m->params[i].name; name && *name; name++) {
            CHECK(name - m->params[i].name < (long)JIM_NAME_MAX);
        }
        for (const char *const *c = m->choices[i]; c && *c; c++) {
            uint32_t length = 0;
            while ((*c)[length]) {
                length++;
            }
            CHECK(length <= JIM_NAME_MAX);
        }
    }
    CHECK_EQ_I(m->listed[2], JIM_MOON_PARAM_MIX + 1); /* the mix on white in the list */
    CHECK(m->visual != 0);
}

/* At 50 ms an impulse comes back from head 3 at 2205 frames; with all three heads, at 735, 1470 and 2205. */
static void test_echo_at_each_head(void)
{
    start(sizeof bulk, 1);
    clean(0, HEADS_3, 0);
    clear_input();
    in_l[0] = in_r[0] = 0x20000000; /* 0.25 */
    run(in_l, in_r, out_l, out_r, 4000u);
    uint32_t at = loudest(1u, 4000u);
    test_print("     head 3: ");
    test_print_int(at);
    test_print(", ");
    test_print_int(out_l[at] >> 16);
    test_print("\n");
    CHECK(at >= 2204u && at <= 2206u);
    CHECK(absolute(out_l[at]) > 0x1A000000 && absolute(out_l[at]) < 0x21000000); /* within 2 dB of 0.25 */

    start(sizeof bulk, 1);
    clean(0, HEADS_123, 0);
    clear_input();
    in_l[0] = in_r[0] = 0x20000000;
    run(in_l, in_r, out_l, out_r, 4000u);
    CHECK(loudest(600u, 1000u) >= 734u && loudest(600u, 1000u) <= 736u);
    CHECK(loudest(1300u, 1700u) >= 1469u && loudest(1300u, 1700u) <= 1471u);
    CHECK(loudest(2000u, 2400u) >= 2204u && loudest(2000u, 2400u) <= 2206u);
}

/* Feedback 0.5: the echoes die away. At the top, full drive, the loop sings on for good, loud but bounded. */
static void test_loop_bounded(void)
{
    start(sizeof bulk, 1);
    clean(8000, HEADS_13, 14000); /* about 0.49 */
    clear_input();
    for (uint32_t n = 0; n < 2000u; n++) {
        in_l[n] = in_r[n] = (q31)(n * 2654435761u) >> 1;
    }
    run(in_l, in_r, out_l, out_r, LONG);
    run(0, 0, out_l, out_r, LONG);
    CHECK(rms(LONG - RATE / 2u, LONG) < 4u); /* under -84 dB */

    start(sizeof bulk, 1);
    clean(8000, HEADS_123, Q15_MAX);
    param(JIM_MOON_PARAM_DRIVE, Q15_MAX);
    param(JIM_MOON_PARAM_WOW, Q15_MAX);
    run(in_l, in_r, out_l, out_r, LONG);
    for (int i = 0; i < 4; i++) {
        run(0, 0, out_l, out_r, LONG);
    }
    uint32_t singing = rms(LONG - RATE / 2u, LONG);
    test_print("     self-oscillating rms (2^-16): ");
    test_print_int(singing);
    test_print("\n");
    CHECK(singing > 2000u);  /* above -30 dB: it sings on */
    CHECK(singing < 40000u); /* below -4 dB: held by the tape's clip */
}

/* Changing the heads crossfades: no step larger than the signal's own. */
static void test_heads_without_clicks(void)
{
    start(sizeof bulk, 1);
    clean(20000, HEADS_1, 0);
    jim_phase a = 0;
    for (uint32_t n = 0; n < LONG; n++) {
        in_l[n] = in_r[n] = jim_sine_at(a) >> 2;
        a += jim_note_to_increment(57);
    }
    run(in_l, in_r, out_l, out_r, RATE);
    param(JIM_MOON_PARAM_HEADS, choice_value(HEADS_3, 7));
    run(in_l + RATE, in_r + RATE, out_l + RATE, out_r + RATE, RATE);
    int32_t worst = 0;
    for (uint32_t n = RATE - 100u; n < RATE + 2000u; n++) {
        int32_t d = absolute((out_l[n] >> 1) - (out_l[n - 1u] >> 1));
        worst = d > worst ? d : worst;
    }
    CHECK(worst < 0x01000000); /* a 220 Hz sine at 0.25 moves at most 0.008 a frame (half scale: 2^24 is 0.016) */
}

/* Less bulk: a shorter longest time; none: the input as it comes. */
static void test_short_and_no_bulk(void)
{
    start(20000u, 1); /* 5000 words: about 100 ms */
    clean(Q15_MAX, HEADS_3, 0);
    clear_input();
    in_l[0] = in_r[0] = 0x20000000;
    run(in_l, in_r, out_l, out_r, 8000u);
    uint32_t at = loudest(1u, 8000u);
    CHECK(at >= 4539u && at <= 4541u); /* 5000 - 460, at the longest */

    start(0, 1);
    for (uint32_t n = 0; n < 1000u; n++) {
        in_l[n] = (q31)(n * 2654435761u);
        in_r[n] = -in_l[n] >> 1;
    }
    run(in_l, in_r, out_l, out_r, 1000u);
    for (uint32_t n = 0; n < 1000u; n++) {
        CHECK_EQ_I(out_l[n], in_l[n]);
        CHECK_EQ_I(out_r[n], in_r[n]);
    }
}

/* ---- the golden ---- */

static const jim_event fx_events[] = {
    { .frame = 0, .type = JIM_EVENT_PARAM, .param = JIM_MOON_PARAM_MIX, .value = 16000 },
    { .frame = 0, .type = JIM_EVENT_PARAM, .param = JIM_MOON_PARAM_FEEDBACK, .value = 22000 },
    { .frame = 30001, .type = JIM_EVENT_PARAM, .param = JIM_MOON_PARAM_TIME, .value = 15000 },
    { .frame = 50003, .type = JIM_EVENT_PARAM, .param = JIM_MOON_PARAM_HEADS, .value = 32767 },
    { .frame = 70007, .type = JIM_EVENT_PARAM, .param = JIM_MOON_PARAM_WOW, .value = 25000 },
    { .frame = 90011, .type = JIM_EVENT_PARAM, .param = JIM_MOON_PARAM_TONE, .value = 3000 },
    { .frame = 110013, .type = JIM_EVENT_PARAM, .param = JIM_MOON_PARAM_DRIVE, .value = 30000 },
    { .frame = 130017, .type = JIM_EVENT_PARAM, .param = JIM_MOON_PARAM_SPREAD, .value = Q15_MAX },
    { .frame = 150019, .type = JIM_EVENT_PARAM, .param = JIM_MOON_PARAM_FEEDBACK, .value = Q15_MAX },
};
#define FX_EVENTS (sizeof fx_events / sizeof fx_events[0])

static q31 block_l[MAX_BLOCK], block_r[MAX_BLOCK];

/* Gears' chords through Moon, in place, in host blocks of `block` frames, events on their exact frames, and a second
 * of tail after the scenario. */
static uint32_t render_hash(uint32_t block, int with_scratch)
{
    const jim_scenario *scenario = &jim_scenario_chords;
    jim_runner runner;
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_gears, synth_memory, sizeof synth_memory, block,
                               scenario->events, scenario->event_count),
               JIM_RUNNER_OK);
    start(sizeof bulk, with_scratch);
    uint32_t hash = TEST_HASH_START;
    uint32_t next = 0;
    const uint32_t total = scenario->frames + RATE;
    for (uint32_t done = 0; done < total;) {
        uint32_t frames = total - done < block ? total - done : block;
        if (done < scenario->frames) {
            frames = scenario->frames - done < frames ? scenario->frames - done : frames;
            jim_runner_render(&runner, block_l, block_r, frames);
        } else {
            for (uint32_t n = 0; n < frames; n++) {
                block_l[n] = block_r[n] = 0;
            }
        }
        for (uint32_t at = 0; at < frames;) {
            while (next < FX_EVENTS && fx_events[next].frame <= done + at) {
                jim_engine_moon.handle_event(fx_memory, &fx_events[next++]);
            }
            uint32_t run_frames = frames - at;
            if (next < FX_EVENTS && fx_events[next].frame < done + frames) {
                run_frames = fx_events[next].frame - (done + at);
            }
            jim_engine_moon.process(fx_memory, block_l + at, block_r + at, block_l + at, block_r + at, run_frames);
            at += run_frames;
        }
        hash = test_hash_stereo(hash, block_l, block_r, frames);
        done += frames;
    }
    return hash;
}

static void test_golden(void)
{
    uint32_t reference = render_hash(32, 1);
    if (reference != GOLDEN_GEARS_CHORDS) {
        test_print("     gears chords through moon: hash ");
        test_print_hex(reference);
        test_print("\n");
    }
    CHECK(reference == GOLDEN_GEARS_CHORDS);
}

static void test_block_size_invariance(void)
{
    CHECK(render_hash(7, 1) == GOLDEN_GEARS_CHORDS);
#ifdef JIM_TEST_HOST /* the Blackfin simulator's time allows one render a run */
    CHECK(render_hash(32, 0) == GOLDEN_GEARS_CHORDS); /* the scratch at bulk's end: the same bits */
    CHECK(render_hash(1, 1) == GOLDEN_GEARS_CHORDS);
    CHECK(render_hash(16, 1) == GOLDEN_GEARS_CHORDS);
    CHECK(render_hash(512, 1) == GOLDEN_GEARS_CHORDS);
#endif
}

int main(void)
{
    test_print("test_moon\n");
    RUN(test_descriptor);
    RUN(test_echo_at_each_head);
    RUN(test_loop_bounded);
    RUN(test_heads_without_clicks);
    RUN(test_short_and_no_bulk);
    RUN(test_golden);
    RUN(test_block_size_invariance);
    return test_summary();
}
