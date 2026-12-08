/*
 * Halo, the lush reverb: the decay time it is set to, stable at the longest (shimmer up too) and frozen, freeze shuts
 * the input out, width, silence after the tail, no bulk, the scratch's two places, a golden hash and block-size
 * invariance.
 *
 * The golden's input is the gears engine playing the chords scenario. The hash is the same on the Mac and in the
 * Blackfin simulator. If you change the sound on purpose, render it and listen first, then update GOLDEN_GEARS_CHORDS
 * and say why in the commit message.
 */
#include "jim/engines/halo.h"
#include "jim/engines/gears.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "support/test.h"

#define GOLDEN_GEARS_CHORDS 0x0802cfb6u

#define MAX_BLOCK 512u
#define RATE 44100u

static uint64_t synth_memory[2048];
static uint64_t halo_memory[128];
static uint64_t bulk[140000u / 8u];
static int32_t fast_scratch[256];

static void start(uint32_t bulk_bytes, int with_scratch)
{
    for (uint32_t i = 0; i < sizeof halo_memory / sizeof halo_memory[0]; i++) {
        halo_memory[i] = 0;
    }
    for (uint32_t i = 0; i < sizeof bulk / sizeof bulk[0]; i++) {
        bulk[i] = 0;
    }
    CHECK(jim_engine_halo.bulk_size <= sizeof bulk);
    jim_module_config config = {
        .max_frames = MAX_BLOCK,
        .bulk = bulk_bytes != 0u ? bulk : 0,
        .bulk_bytes = bulk_bytes,
        .audio_scratch = with_scratch ? fast_scratch : 0,
        .audio_scratch_bytes = with_scratch ? sizeof fast_scratch : 0u,
    };
    jim_engine_halo.init(halo_memory, &config);
}

static void param(uint8_t p, q15 value)
{
    jim_event e = { .type = JIM_EVENT_PARAM, .param = p, .value = value };
    jim_engine_halo.handle_event(halo_memory, &e);
}

static void tap(uint8_t t)
{
    jim_event e = { .type = JIM_EVENT_TAP, .param = t };
    jim_engine_halo.handle_event(halo_memory, &e);
}

static void run(const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r, uint32_t frames)
{
    for (uint32_t done = 0; done < frames;) {
        uint32_t n = frames - done < 64u ? frames - done : 64u;
        jim_engine_halo.process(halo_memory, in_l ? in_l + done : 0, in_r ? in_r + done : 0, out_l + done,
                                out_r + done, n);
        done += n;
    }
}

static int32_t absolute(q31 x)
{
    return x < 0 ? (x == Q31_MIN ? Q31_MAX : -x) : x;
}

/* x squared in units of 2^-32 (x >> 16, squared). */
static uint64_t power(q31 x)
{
    int32_t a = absolute(x) >> 16;
    return (uint64_t)(a * a);
}

#define LONG (RATE * 5u)
static q31 in_l[LONG], in_r[LONG], out_l[LONG], out_r[LONG];

static uint32_t seed = 1u;
static q31 noise(void)
{
    seed = seed * 1664525u + 1013904223u;
    return (q31)seed >> 2; /* a quarter of full scale */
}

static void silence(uint32_t frames)
{
    for (uint32_t n = 0; n < frames; n++) {
        in_l[n] = in_r[n] = 0;
    }
}

static uint64_t energy_of(uint32_t frames)
{
    uint64_t e = 0;
    for (uint32_t n = 0; n < frames; n++) {
        e += power(out_l[n]) + power(out_r[n]);
    }
    return e;
}

static void test_descriptor(void)
{
    const jim_module *m = &jim_engine_halo;
    CHECK_EQ_I(m->abi_version, JIM_MODULE_ABI_VERSION);
    CHECK_EQ_I(m->kind, JIM_MODULE_EFFECT);
    CHECK(m->flags & JIM_FLAG_TAIL);
    CHECK(m->state_size <= sizeof halo_memory);
    for (uint32_t i = 0; i < JIM_PARAM_COUNT; i++) {
        CHECK(m->params[i].name != 0);
        for (const char *name = m->params[i].name; name && *name; name++) {
            CHECK(name - m->params[i].name < (long)JIM_NAME_MAX);
        }
    }
    CHECK_EQ_I(m->listed[2], JIM_HALO_PARAM_MIX + 1); /* the mix on white in the list, as every effect's */
    CHECK(m->taps[JIM_HALO_TAP_FREEZE] != 0);
}

/* The decay time from an impulse response (Schroeder's backward integration, T30: the time from -5 to -35 dB, twice),
 * in milliseconds, still (motion 0) and bright. */
static uint32_t measured_rt60_ms(q15 space, uint32_t frames)
{
    start(sizeof bulk, 1);
    param(JIM_HALO_PARAM_SPACE, space);
    param(JIM_HALO_PARAM_TONE, Q15_MAX);
    param(JIM_HALO_PARAM_MIX, Q15_MAX);
    param(JIM_HALO_PARAM_PREDELAY, 0);
    param(JIM_HALO_PARAM_LOW_CUT, 0);
    param(JIM_HALO_PARAM_MOTION, 0);
    silence(frames);
    run(in_l, in_r, out_l, out_r, 4096u); /* the glides settle */
    in_l[0] = in_r[0] = Q31_MAX;
    run(in_l, in_r, out_l, out_r, frames);
    static uint64_t energy[LONG / 441u + 1u];
    uint32_t windows = frames / 441u;
    for (uint32_t w = 0; w < windows; w++) {
        uint64_t e = 0;
        for (uint32_t n = w * 441u; n < (w + 1u) * 441u; n++) {
            e += power(out_l[n]) + power(out_r[n]);
        }
        energy[w] = e;
    }
    for (uint32_t w = windows - 1u; w > 0; w--) {
        energy[w - 1u] += energy[w];
    }
    uint32_t at5 = 0, at35 = 0;
    for (uint32_t w = 0; w < windows; w++) {
        if (at5 == 0 && energy[w] * 10000u < energy[0] * 3162u) {
            at5 = w;
        }
        if (at35 == 0 && energy[w] * 10000000u < energy[0] * 3162u) {
            at35 = w;
        }
    }
    CHECK(at35 > at5);
    return (at35 - at5) * 2u * 10u; /* windows are 10 ms */
}

/* Within 15% of the time set: 1.2 s and 4.6 s (1.2 x 15^v). */
static void check_rt60(q15 space, uint32_t want_ms, uint32_t frames)
{
    uint32_t got = measured_rt60_ms(space, frames);
    if (got * 100u < want_ms * 85u || got * 100u > want_ms * 115u) {
        test_print("     RT60 ");
        test_print_int(got);
        test_print(" ms, set ");
        test_print_int(want_ms);
        test_print("\n");
    }
    CHECK(got * 100u >= want_ms * 85u && got * 100u <= want_ms * 115u);
}

static void test_decay_time(void)
{
    check_rt60(0, 1200, RATE * 2u);
#ifdef JIM_TEST_HOST /* 5 s of response: long for the Blackfin simulator */
    check_rt60(16384, 4650, LONG);
#endif
}

/* The longest space, the shimmer and the motion all the way up: every second quieter, never a runaway. Frozen (still),
 * it holds within 1 dB and never grows. */
static void test_stable_and_frozen(void)
{
    start(sizeof bulk, 1);
    param(JIM_HALO_PARAM_SPACE, Q15_MAX);
    param(JIM_HALO_PARAM_TONE, Q15_MAX);
    param(JIM_HALO_PARAM_MIX, Q15_MAX);
    param(JIM_HALO_PARAM_SHIMMER, Q15_MAX);
    param(JIM_HALO_PARAM_MOTION, Q15_MAX);
    for (uint32_t n = 0; n < RATE; n++) {
        in_l[n] = noise();
        in_r[n] = noise();
    }
    run(in_l, in_r, out_l, out_r, RATE);
    silence(RATE);
    uint64_t previous = ~(uint64_t)0;
#ifdef JIM_TEST_HOST
    const int falling = 10; /* long enough for a runaway in the shimmer's loop to show */
#else
    const int falling = 3;
#endif
    for (int second = 0; second < falling; second++) {
        run(in_l, in_r, out_l, out_r, RATE);
        uint64_t e = energy_of(RATE);
        CHECK(e < previous);
        CHECK(e * 10u > previous || second == 0); /* 18 s: about -3 dB a second, not a collapse */
        previous = e;
    }
    param(JIM_HALO_PARAM_MOTION, 0);
    tap(JIM_HALO_TAP_FREEZE);
    run(in_l, in_r, out_l, out_r, RATE / 2u); /* the freeze's glides settle */
    uint64_t held = 0;
#ifdef JIM_TEST_HOST
    const int seconds = 30;
#else
    const int seconds = 3; /* the Blackfin simulator is slow */
#endif
    for (int second = 0; second < seconds; second++) {
        run(in_l, in_r, out_l, out_r, RATE);
        uint64_t e = energy_of(RATE);
        held = held != 0 ? held : e;
        CHECK(e * 100u <= held * 126u); /* never above +1 dB */
        CHECK(e * 126u >= held * 100u); /* never below -1 dB */
    }
}

/* Frozen, a new input changes nothing but the dry part. */
static void test_freeze_shuts_input_out(void)
{
    static q31 first_l[RATE];
    for (int pass = 0; pass < 2; pass++) {
        start(sizeof bulk, 1);
        param(JIM_HALO_PARAM_MIX, Q15_MAX);
        param(JIM_HALO_PARAM_SHIMMER, 20000);
        seed = 7u;
        for (uint32_t n = 0; n < RATE; n++) {
            in_l[n] = noise();
            in_r[n] = noise();
        }
        run(in_l, in_r, out_l, out_r, RATE / 2u);
        tap(JIM_HALO_TAP_FREEZE);
        silence(RATE);
        run(in_l, in_r, out_l, out_r, RATE / 4u);
        if (pass == 1) {
            for (uint32_t n = 0; n < RATE; n++) {
                in_l[n] = noise() << 1; /* loud */
                in_r[n] = noise() << 1;
            }
        }
        run(in_l, in_r, out_l, out_r, RATE);
        for (uint32_t n = 0; n < RATE; n++) {
            if (pass == 0) {
                first_l[n] = out_l[n];
            } else {
                CHECK(absolute(out_l[n] - first_l[n]) < (1 << 17)); /* the dry's 2^-15, no more */
            }
        }
    }
}

/* Width 0: both sides the same, exactly. Wide: the tails barely correlate. */
static void test_width(void)
{
    for (int wide = 0; wide < 2; wide++) {
        start(sizeof bulk, 1);
        param(JIM_HALO_PARAM_WIDTH, wide ? Q15_MAX : 0);
        param(JIM_HALO_PARAM_MIX, Q15_MAX);
        silence(RATE);
        run(in_l, in_r, out_l, out_r, 4096u);
        in_l[0] = in_r[0] = Q31_MAX;
        run(in_l, in_r, out_l, out_r, RATE);
        int64_t lr = 0;
        uint64_t ll = 0, rr = 0;
        for (uint32_t n = RATE / 4u; n < RATE; n++) { /* the tail */
            if (!wide) {
                CHECK_EQ_I(out_l[n], out_r[n]);
            }
            int32_t a = out_l[n] >> 16, b = out_r[n] >> 16;
            lr += (int64_t)a * b;
            ll += (uint64_t)((int64_t)a * a);
            rr += (uint64_t)((int64_t)b * b);
        }
        CHECK(ll > 0 && rr > 0);
        if (wide) { /* correlation below 0.5: lr^2 < ll rr / 4 */
            uint64_t lr2 = (uint64_t)(lr < 0 ? -lr : lr) >> 16;
            CHECK(lr2 * lr2 < ((ll >> 16) * (rr >> 16)) / 4u);
        }
    }
}

/* Silence in: once the tail is over, the output is (all but) silent, below 2^-23; and the picture is still. */
static void test_silence_after_tail(void)
{
    start(sizeof bulk, 1);
    param(JIM_HALO_PARAM_SPACE, 0); /* 1.2 s */
    param(JIM_HALO_PARAM_SHIMMER, Q15_MAX);
    for (uint32_t n = 0; n < RATE; n++) {
        in_l[n] = noise();
        in_r[n] = noise();
    }
    run(in_l, in_r, out_l, out_r, RATE / 4u);
    CHECK(jim_engine_halo.animating(halo_memory) != 0);
    silence(RATE);
    for (int second = 0; second < 4; second++) {
        run(in_l, in_r, out_l, out_r, RATE);
    }
    run(in_l, in_r, out_l, out_r, RATE);
    for (uint32_t n = 0; n < RATE; n++) {
        CHECK(absolute(out_l[n]) < (1 << 8));
        CHECK(absolute(out_r[n]) < (1 << 8));
    }
    CHECK(jim_engine_halo.animating(halo_memory) == 0);
}

/* No bulk, or too little: the input exactly. */
static void test_no_bulk(void)
{
    for (int i = 0; i < 2; i++) {
        start(i == 0 ? 0u : 1000u, 1);
        for (uint32_t n = 0; n < 1000u; n++) {
            in_l[n] = noise();
            in_r[n] = -in_l[n];
        }
        run(in_l, in_r, out_l, out_r, 1000u);
        for (uint32_t n = 0; n < 1000u; n++) {
            CHECK_EQ_I(out_l[n], in_l[n]);
            CHECK_EQ_I(out_r[n], in_r[n]);
        }
    }
}

/* ---- the golden ---- */

static const jim_event halo_events[] = {
    { .frame = 0, .type = JIM_EVENT_PARAM, .param = JIM_HALO_PARAM_MIX, .value = 14000 },
    { .frame = 20011, .type = JIM_EVENT_PARAM, .param = JIM_HALO_PARAM_SHIMMER, .value = 24000 },
    { .frame = 30001, .type = JIM_EVENT_PARAM, .param = JIM_HALO_PARAM_SPACE, .value = 8000 },
    { .frame = 50003, .type = JIM_EVENT_PARAM, .param = JIM_HALO_PARAM_SPACE, .value = 30000 },
    { .frame = 70007, .type = JIM_EVENT_PARAM, .param = JIM_HALO_PARAM_TONE, .value = 4000 },
    { .frame = 80009, .type = JIM_EVENT_PARAM, .param = JIM_HALO_PARAM_PREDELAY, .value = 30000 },
    { .frame = 85013, .type = JIM_EVENT_PARAM, .param = JIM_HALO_PARAM_MOTION, .value = Q15_MAX },
    { .frame = 90011, .type = JIM_EVENT_PARAM, .param = JIM_HALO_PARAM_WIDTH, .value = 10000 },
    { .frame = 100013, .type = JIM_EVENT_PARAM, .param = JIM_HALO_PARAM_LOW_CUT, .value = 25000 },
    { .frame = 120017, .type = JIM_EVENT_TAP, .param = JIM_HALO_TAP_FREEZE },
    { .frame = 160019, .type = JIM_EVENT_TAP, .param = JIM_HALO_TAP_FREEZE },
};
#define HALO_EVENTS (sizeof halo_events / sizeof halo_events[0])

static q31 block_l[MAX_BLOCK], block_r[MAX_BLOCK];

/* Gears' chords through Halo, in place, in host blocks of `block` frames, events on their exact frames, and a second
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
            while (next < HALO_EVENTS && halo_events[next].frame <= done + at) {
                jim_engine_halo.handle_event(halo_memory, &halo_events[next++]);
            }
            uint32_t run_frames = frames - at;
            if (next < HALO_EVENTS && halo_events[next].frame < done + frames) {
                run_frames = halo_events[next].frame - (done + at);
            }
            jim_engine_halo.process(halo_memory, block_l + at, block_r + at, block_l + at, block_r + at, run_frames);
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
        test_print("     gears chords through halo: hash ");
        test_print_hex(reference);
        test_print("\n");
    }
    CHECK(reference == GOLDEN_GEARS_CHORDS);
}

/* Events and blocks: any block size gives the golden's bits (a run of its own: each render is long in the Blackfin
 * simulator, so the golden and this run side by side). */
static void test_block_size_invariance(void)
{
    CHECK(render_hash(7, 1) == GOLDEN_GEARS_CHORDS);
#ifdef JIM_TEST_HOST
    CHECK(render_hash(32, 0) == GOLDEN_GEARS_CHORDS); /* the scratch at bulk's end: the same bits */
    CHECK(render_hash(1, 1) == GOLDEN_GEARS_CHORDS);
    CHECK(render_hash(16, 1) == GOLDEN_GEARS_CHORDS);
    CHECK(render_hash(512, 1) == GOLDEN_GEARS_CHORDS);
#endif
}

int main(void)
{
    test_print("test_halo\n");
    RUN(test_descriptor);
    RUN(test_decay_time);
    RUN(test_stable_and_frozen);
    RUN(test_freeze_shuts_input_out);
    RUN(test_width);
    RUN(test_silence_after_tail);
    RUN(test_no_bulk);
    RUN(test_golden);
    RUN(test_block_size_invariance);
    return test_summary();
}
