/*
 * The delay (M5, docs/plans/m5-effects.md): echoes where and as loud as set, hold, a loop that never grows, glides
 * without clicks, short or no bulk, the scratch's two places, a golden hash and block-size invariance.
 *
 * The golden's input is the gears engine playing the chords scenario. The hash is the same on the Mac and in the
 * Blackfin simulator. If you change the sound on purpose, render it and listen first, then update GOLDEN_GEARS_CHORDS
 * and say why in the commit message.
 */
#include "jim/engines/delay.h"
#include "jim/engines/gears.h"
#include "jim/dsp/osc_sine.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "support/test.h"
#include "support/transport_quiet.h"

#define GOLDEN_GEARS_CHORDS 0x84e07e71u

#define MAX_BLOCK 512u
#define RATE 44100u

static uint64_t synth_memory[2048];
static uint64_t delay_memory[64];
static uint64_t bulk[360000u / 8u];
static int32_t fast_scratch[256];

/* 120 BPM: 229.6875 frames a tick, exactly; a quarter note (sync "1/4") is 22050 frames. */
static jim_clock clock120 = { .frames_per_tick_q16 = 15052800u, .bpm_x100 = 12000, .beats_per_bar = 4 };
static jim_transport_status shared; /* the transport service's state (E257), its clock the test's */
static const jim_transport_service shared_transport = JIM_TRANSPORT_QUIET(&shared);

static q15 choice_value(uint32_t i, uint32_t n)
{
    return (q15)((i * (uint32_t)Q15_MAX) / (n - 1u));
}
#define SYNC_QUARTER choice_value(4, 8)
#define SYNC_SIXTEENTH choice_value(1, 8)

static void start(uint32_t bulk_bytes, int with_scratch, const jim_clock *clock)
{
    for (uint32_t i = 0; i < sizeof delay_memory / sizeof delay_memory[0]; i++) {
        delay_memory[i] = 0;
    }
    for (uint32_t i = 0; i < sizeof bulk / sizeof bulk[0]; i++) {
        bulk[i] = 0;
    }
    CHECK(jim_engine_delay.bulk_size <= sizeof bulk);
    jim_module_config config = {
        .max_frames = MAX_BLOCK,
        .bulk = bulk_bytes != 0u ? bulk : 0,
        .bulk_bytes = bulk_bytes,
        .audio_scratch = with_scratch ? fast_scratch : 0,
        .audio_scratch_bytes = with_scratch ? sizeof fast_scratch : 0u,
        .transport = clock ? &shared_transport : 0,
    };
    if (clock) {
        shared.clock = *clock;
    }
    jim_engine_delay.init(delay_memory, &config);
}

static void param(uint8_t p, q15 value)
{
    jim_event e = { .type = JIM_EVENT_PARAM, .param = p, .value = value };
    jim_engine_delay.handle_event(delay_memory, &e);
}

static void tap(uint8_t t)
{
    jim_event e = { .type = JIM_EVENT_TAP, .param = t };
    jim_engine_delay.handle_event(delay_memory, &e);
}

static void run(const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r, uint32_t frames)
{
    for (uint32_t done = 0; done < frames;) {
        uint32_t n = frames - done < 64u ? frames - done : 64u;
        jim_engine_delay.process(delay_memory, in_l ? in_l + done : 0, in_r ? in_r + done : 0, out_l + done,
                                 out_r + done, n);
        done += n;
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

static void test_descriptor(void)
{
    const jim_module *m = &jim_engine_delay;
    CHECK_EQ_I(m->abi_version, JIM_MODULE_ABI_VERSION);
    CHECK_EQ_I(m->kind, JIM_MODULE_EFFECT);
    CHECK(m->flags & JIM_FLAG_TAIL);
    CHECK(m->state_size <= sizeof delay_memory);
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
    CHECK_EQ_I(m->listed[2], JIM_DELAY_PARAM_MIX + 1); /* the mix on white in the list (the owner) */
}

/* An impulse comes back at exactly the synced time (22050 frames), then again times the feedback. */
static void test_echo_at_time(void)
{
    start(sizeof bulk, 1, &clock120);
    param(JIM_DELAY_PARAM_SYNC, SYNC_QUARTER);
    param(JIM_DELAY_PARAM_TONE, Q15_MAX);
    param(JIM_DELAY_PARAM_MIX, Q15_MAX);
    param(JIM_DELAY_PARAM_FEEDBACK, 16722); /* 0.5 after the 0.98 scale */
    q31 scratch_l[64], scratch_r[64];
    for (int i = 0; i < 400; i++) { /* the glides settle, the time too (half a frame a frame) */
        run(0, 0, scratch_l, scratch_r, 64);
    }
    clear_input();
    in_l[0] = in_r[0] = 0x40000000; /* 0.5 */
    run(in_l, in_r, out_l, out_r, LONG);
    for (uint32_t n = 1; n < 22050u; n++) {
        CHECK_EQ_I(out_l[n], 0);
    }
    CHECK(absolute(out_l[22050] - 0x40000000) < (1 << 18)); /* the open lowpass's 2^-15 */
    CHECK(absolute(out_l[22049]) == 0);
    /* The second, 0.5 x 0.5 less the soft clip's rounding of loud repeats (0.9% at 0.25). */
    CHECK(out_l[44100] > 0x1EC00000 && out_l[44100] < 0x20080000);
    CHECK_EQ_I(out_l[44100], out_r[44100]);
}

/* The energy of one 5512-frame loop, from samples in units of 2^-16. */
static uint64_t loop_energy(const q31 *x)
{
    uint64_t sum = 0;
    for (uint32_t n = 0; n < 5512u; n++) {
        int32_t a = absolute(x[n]) >> 16;
        sum += (uint64_t)(a * a);
    }
    return sum;
}

/* Hold: the loop repeats exactly while a different input keeps playing and is shut out. */
static void test_hold(void)
{
    start(sizeof bulk, 1, &clock120);
    param(JIM_DELAY_PARAM_SYNC, SYNC_SIXTEENTH); /* 5512.5 frames, rounded to 5513 */
    param(JIM_DELAY_PARAM_MIX, Q15_MAX);
    jim_phase a = 0, b = 0;
    for (uint32_t n = 0; n < LONG; n++) {
        in_l[n] = in_r[n] = jim_sine_at(a) >> 2;
        a += jim_note_to_increment(57);
    }
    run(in_l, in_r, out_l, out_r, RATE / 2u);
    tap(JIM_DELAY_TAP_HOLD);
    for (uint32_t n = 0; n < LONG; n++) {
        in_l[n] = in_r[n] = jim_sine_at(b) >> 2; /* another note: must not enter */
        b += jim_note_to_increment(64);
    }
    run(in_l, in_r, out_l, out_r, RATE / 2u); /* the hold's glide settles */
    uint64_t first = loop_energy(out_l + RATE / 2u - 5512u);
#ifdef JIM_TEST_HOST
    const int passes = 5; /* 10 s held */
#else
    const int passes = 2; /* 4 s: the Blackfin simulator is slow */
#endif
    for (int pass = 0; pass < passes; pass++) {
        run(in_l, in_r, out_l, out_r, LONG);
    }
    uint64_t last = loop_energy(out_l + LONG - 5512u);
    CHECK(last > ((uint64_t)0x0400u * 0x0400u) * 5512u / 2u); /* still sounding (above -36 dB rms) */
    /* Within 0.1 dB of the first loop held. */
    CHECK(last * 1000u > first * 977u && last * 1000u < first * 1024u);
}

/* Hold with a whole-frame loop repeats bit for bit. */
static void test_hold_exact(void)
{
    start(sizeof bulk, 1, &clock120);
    param(JIM_DELAY_PARAM_SYNC, SYNC_QUARTER); /* 22050 frames */
    param(JIM_DELAY_PARAM_MIX, Q15_MAX);
    jim_phase a = 0;
    for (uint32_t n = 0; n < LONG; n++) {
        in_l[n] = jim_sine_at(a) >> 2;
        in_r[n] = -in_l[n];
        a += jim_note_to_increment(57);
    }
    run(in_l, in_r, out_l, out_r, RATE);
    tap(JIM_DELAY_TAP_HOLD);
    clear_input(); /* silence in: the dry part is exactly zero */
    for (int pass = 0; pass < 3; pass++) {
        run(in_l, in_r, out_l, out_r, LONG);
    }
    for (uint32_t n = 0; n + 22050u < LONG; n++) {
        CHECK_EQ_I(out_l[n + 22050u], out_l[n]);
        CHECK_EQ_I(out_r[n + 22050u], out_r[n]);
    }
    CHECK(absolute(out_l[1000]) + absolute(out_l[5000]) + absolute(out_l[9000]) > 0x08000000);
}

/* Full-scale input at the top feedback, ping-pong and wow, then silence: the loop never grows, every second quieter. */
static void test_loop_never_grows(void)
{
    start(sizeof bulk, 1, 0);
    param(JIM_DELAY_PARAM_TIME, 12000);
    param(JIM_DELAY_PARAM_FEEDBACK, Q15_MAX);
    param(JIM_DELAY_PARAM_PINGPONG, 20000);
    param(JIM_DELAY_PARAM_WOW, Q15_MAX);
    param(JIM_DELAY_PARAM_MIX, Q15_MAX);
    jim_phase a = 0;
    for (uint32_t n = 0; n < LONG; n++) {
        in_l[n] = jim_sine_at(a);
        in_r[n] = jim_sine_at(a * 3u);
        a += jim_note_to_increment(45);
    }
    run(in_l, in_r, out_l, out_r, LONG);
    clear_input();
    uint64_t previous = ~(uint64_t)0;
    for (int second = 0; second < 8; second++) {
        run(in_l, in_r, out_l, out_r, RATE);
        uint64_t energy = 0;
        for (uint32_t n = 0; n < RATE; n++) {
            energy += (uint64_t)((absolute(out_l[n]) >> 16) * (absolute(out_l[n]) >> 16));
            energy += (uint64_t)((absolute(out_r[n]) >> 16) * (absolute(out_r[n]) >> 16));
        }
        CHECK(energy < previous);
        previous = energy;
    }
    CHECK(previous > 0); /* and still ringing at 0.98 */
}

/* The time from its longest to its shortest while a tone plays: the pitch bends, nothing clicks. */
static void test_glide_without_clicks(void)
{
    start(sizeof bulk, 1, 0);
    param(JIM_DELAY_PARAM_TIME, Q15_MAX);
    param(JIM_DELAY_PARAM_MIX, Q15_MAX);
    param(JIM_DELAY_PARAM_FEEDBACK, 0); /* one bend only: feedback would bend each echo again */
    param(JIM_DELAY_PARAM_TONE, Q15_MAX);
    jim_phase a = 0;
    for (uint32_t n = 0; n < LONG; n++) {
        in_l[n] = in_r[n] = jim_sine_at(a) >> 1; /* 220 Hz, half scale: at most 0.016 a frame */
        a += jim_note_to_increment(57);
    }
    for (int pass = 0; pass < 2; pass++) {
        run(in_l, in_r, out_l, out_r, LONG);
    }
    param(JIM_DELAY_PARAM_TIME, 0);
    int32_t steepest = 0;
    for (int pass = 0; pass < 3; pass++) {
        run(in_l, in_r, out_l, out_r, LONG);
        for (uint32_t n = 1; n < LONG; n++) {
            int32_t d = absolute((out_l[n] >> 1) - (out_l[n - 1] >> 1));
            steepest = d > steepest ? d : steepest;
        }
    }
    CHECK(steepest < 0x04000000 / 2); /* under 1/32 a frame: a 1.5x bend of the louder echoes, no jump */
}

/* Less bulk: a shorter longest time, still echoing. None: the input exactly. */
static void test_short_and_no_bulk(void)
{
    start(20000u * 4u, 1, 0);
    param(JIM_DELAY_PARAM_TIME, Q15_MAX);
    param(JIM_DELAY_PARAM_MIX, Q15_MAX);
    param(JIM_DELAY_PARAM_TONE, Q15_MAX);
    param(JIM_DELAY_PARAM_FEEDBACK, 0);
    q31 scratch_l[64], scratch_r[64];
    for (int i = 0; i < 100; i++) {
        run(0, 0, scratch_l, scratch_r, 64);
    }
    clear_input();
    in_l[0] = in_r[0] = 0x40000000;
    run(in_l, in_r, out_l, out_r, 30000u);
    uint32_t at = 0;
    for (uint32_t n = 1; n < 30000u; n++) {
        at = absolute(out_l[n]) > 0x20000000 ? n : at;
    }
    CHECK(at > 19000u && at < 20000u);

    start(0, 1, 0);
    jim_phase a = 0;
    for (uint32_t n = 0; n < 1000u; n++) {
        in_l[n] = jim_sine_at(a);
        in_r[n] = -in_l[n];
        a += 1234567u;
    }
    run(in_l, in_r, out_l, out_r, 1000u);
    for (uint32_t n = 0; n < 1000u; n++) {
        CHECK_EQ_I(out_l[n], in_l[n]);
        CHECK_EQ_I(out_r[n], in_r[n]);
    }
    run(0, 0, out_l, out_r, 64u);
    CHECK_EQ_I(out_l[3], 0);
}

/* ---- the golden ---- */

static const jim_event delay_events[] = {
    { .frame = 0, .type = JIM_EVENT_PARAM, .param = JIM_DELAY_PARAM_MIX, .value = 16000 },
    { .frame = 0, .type = JIM_EVENT_PARAM, .param = JIM_DELAY_PARAM_FEEDBACK, .value = 22000 },
    { .frame = 30001, .type = JIM_EVENT_PARAM, .param = JIM_DELAY_PARAM_TIME, .value = 15000 },
    { .frame = 50003, .type = JIM_EVENT_PARAM, .param = JIM_DELAY_PARAM_PINGPONG, .value = Q15_MAX },
    { .frame = 70007, .type = JIM_EVENT_PARAM, .param = JIM_DELAY_PARAM_WOW, .value = 25000 },
    { .frame = 90011, .type = JIM_EVENT_PARAM, .param = JIM_DELAY_PARAM_TONE, .value = 3000 },
    { .frame = 110013, .type = JIM_EVENT_TAP, .param = JIM_DELAY_TAP_HOLD },
    { .frame = 150017, .type = JIM_EVENT_TAP, .param = JIM_DELAY_TAP_HOLD },
};
#define DELAY_EVENTS (sizeof delay_events / sizeof delay_events[0])

static q31 block_l[MAX_BLOCK], block_r[MAX_BLOCK];

/* Gears' chords through the delay, in place, in host blocks of `block` frames, events on their exact frames, and a
 * second of tail after the scenario. */
static uint32_t render_hash(uint32_t block, int with_scratch)
{
    const jim_scenario *scenario = &jim_scenario_chords;
    jim_runner runner;
    CHECK_EQ_I(jim_runner_init(&runner, &jim_engine_gears, synth_memory, sizeof synth_memory, block,
                               scenario->events, scenario->event_count),
               JIM_RUNNER_OK);
    start(sizeof bulk, with_scratch, 0);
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
            while (next < DELAY_EVENTS && delay_events[next].frame <= done + at) {
                jim_engine_delay.handle_event(delay_memory, &delay_events[next++]);
            }
            uint32_t run = frames - at;
            if (next < DELAY_EVENTS && delay_events[next].frame < done + frames) {
                run = delay_events[next].frame - (done + at);
            }
            jim_engine_delay.process(delay_memory, block_l + at, block_r + at, block_l + at, block_r + at, run);
            at += run;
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
        test_print("     gears chords through the delay: hash ");
        test_print_hex(reference);
        test_print("\n");
    }
    CHECK(reference == GOLDEN_GEARS_CHORDS);
}

/* Events and blocks: any block size gives the golden's bits (a run of its own: each render is long in the
 * Blackfin simulator, so the golden and this run side by side). */
static void test_block_size_invariance(void)
{
    CHECK(render_hash(7, 1) == GOLDEN_GEARS_CHORDS);
#ifdef JIM_TEST_HOST /* the Blackfin simulator's 300 s allow two renders */
    CHECK(render_hash(32, 0) == GOLDEN_GEARS_CHORDS); /* the scratch at bulk's end: the same bits */
    CHECK(render_hash(1, 1) == GOLDEN_GEARS_CHORDS);
    CHECK(render_hash(16, 1) == GOLDEN_GEARS_CHORDS);
    CHECK(render_hash(512, 1) == GOLDEN_GEARS_CHORDS);
#endif
}

int main(void)
{
    test_print("test_delay\n");
    RUN(test_descriptor);
    RUN(test_echo_at_time);
    RUN(test_hold);
    RUN(test_hold_exact);
    RUN(test_loop_never_grows);
    RUN(test_glide_without_clicks);
    RUN(test_short_and_no_bulk);
    RUN(test_golden);
    RUN(test_block_size_invariance);
    return test_summary();
}
