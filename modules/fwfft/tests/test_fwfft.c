/*
 * FWFFT, the spectral effect: transparent with every control at rest (but for its 320-frame latency and the
 * rounding), the dry exactly delayed, freeze holding a sound after it stops, shift moving a tone by whole bins, no
 * bulk passing the input through, the scratch's two places, a golden hash and block-size invariance.
 *
 * The golden's input is the gears engine playing the first 2 s of the chords scenario, with half a second of tail.
 * The hash is the same on the Mac and in the Blackfin simulator. If you change the sound on purpose, render it and
 * listen first, then update GOLDEN_GEARS_CHORDS and say why in the commit message.
 */
#include "jim/engines/fwfft.h"
#include "jim/engines/gears.h"
#include "jim/dsp/fft.h"
#include "jim/dsp/osc_sine.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "support/test.h"

#define GOLDEN_GEARS_CHORDS 0x2253e539u

#define MAX_BLOCK 512u
#define RATE 44100u
#define LATENCY 320u

static uint64_t synth_memory[2048];
static uint64_t fx_memory[32];
static uint64_t bulk[13000u / 8u];
static int32_t fast_scratch[256];

static void start(uint32_t bulk_bytes, int with_scratch)
{
    for (uint32_t i = 0; i < sizeof fx_memory / sizeof fx_memory[0]; i++) {
        fx_memory[i] = 0;
    }
    for (uint32_t i = 0; i < sizeof bulk / sizeof bulk[0]; i++) {
        bulk[i] = 0;
    }
    CHECK(jim_engine_fwfft.bulk_size <= sizeof bulk);
    CHECK(jim_engine_fwfft.state_size <= sizeof fx_memory);
    jim_module_config config = {
        .max_frames = MAX_BLOCK,
        .bulk = bulk_bytes != 0u ? bulk : 0,
        .bulk_bytes = bulk_bytes,
        .audio_scratch = with_scratch ? fast_scratch : 0,
        .audio_scratch_bytes = with_scratch ? sizeof fast_scratch : 0u,
    };
    jim_engine_fwfft.init(fx_memory, &config);
}

static void param(uint8_t p, q15 value)
{
    jim_event e = { .type = JIM_EVENT_PARAM, .param = p, .value = value };
    jim_engine_fwfft.handle_event(fx_memory, &e);
}

static void tap(uint8_t t)
{
    jim_event e = { .type = JIM_EVENT_TAP, .param = t };
    jim_engine_fwfft.handle_event(fx_memory, &e);
}

/* Every control at rest: live, no shift, no gate, phases as heard, no scramble, no blur or crush, no hold; the mix
 * given. */
static void at_rest(q15 mix)
{
    param(JIM_FWFFT_PARAM_SMEAR, 0);
    param(JIM_FWFFT_PARAM_SHIFT, 16384);
    param(JIM_FWFFT_PARAM_GATE, 16384);
    param(JIM_FWFFT_PARAM_MIX, mix);
    param(JIM_FWFFT_PARAM_PHASE, 0);
    param(JIM_FWFFT_PARAM_SCRAMBLE, 0);
    param(JIM_FWFFT_PARAM_BLUR_CRUSH, 16384);
    param(JIM_FWFFT_PARAM_HOLD, 0);
}

static void run(const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r, uint32_t frames)
{
    for (uint32_t done = 0; done < frames;) {
        uint32_t n = frames - done < 64u ? frames - done : 64u;
        jim_engine_fwfft.process(fx_memory, in_l ? in_l + done : 0, in_r ? in_r + done : 0, out_l + done,
                                 out_r + done, n);
        done += n;
    }
}

static int32_t absolute(q31 x)
{
    return x < 0 ? (x == Q31_MIN ? Q31_MAX : -x) : x;
}

#define LONG (RATE / 2u)
static q31 in_l[LONG], in_r[LONG], out_l[LONG], out_r[LONG];

/* A sine of `increment` a frame, peak `amplitude`, the same on both sides. */
static void sine(uint32_t increment, q15 amplitude)
{
    jim_phase phase = 0;
    for (uint32_t n = 0; n < LONG; n++) {
        in_l[n] = in_r[n] = q15_mul_q31(jim_sine_q15_at(phase), amplitude);
        phase += increment;
    }
}

/* Root mean square of x[from..to), in units of 2^-16 of full scale. */
static uint32_t rms(const q31 *x, uint32_t from, uint32_t to)
{
    uint64_t sum = 0;
    for (uint32_t n = from; n < to; n++) {
        int32_t v = x[n] >> 15;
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
    const jim_module *m = &jim_engine_fwfft;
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
    }
    CHECK_EQ_I(m->listed[2], JIM_FWFFT_PARAM_MIX + 1); /* the mix on white in the list */
    CHECK(m->visual != 0);
}

/* At rest and fully wet, a tone (between bins: 1000 Hz) and a chord-like mix come back as they went in, 320 frames
 * later, within -60 dB. */
static void test_transparent_at_rest(void)
{
    start(sizeof bulk, 1);
    at_rest(Q15_MAX);
    jim_phase a = 0, b = 0;
    for (uint32_t n = 0; n < LONG; n++) {
        q31 v = q15_mul_q31(jim_sine_q15_at(a), 12000) + q15_mul_q31(jim_sine_q15_at(b), 9000);
        in_l[n] = v;
        in_r[n] = v >> 1;
        a += jim_note_to_increment(83); /* about 988 Hz */
        b += jim_note_to_increment(52); /* about 165 Hz */
    }
    run(in_l, in_r, out_l, out_r, LONG);
    int32_t worst = 0;
    for (uint32_t n = 4096u; n < LONG; n++) {
        q31 mono = (in_l[n - LATENCY] >> 1) + (in_r[n - LATENCY] >> 1);
        int32_t e = absolute(out_l[n] - mono);
        worst = e > worst ? e : worst;
        CHECK(absolute(out_l[n] - out_r[n]) < (1 << 16)); /* the wet is mono (the mix's top is 1 - 2^-15) */
    }
    test_print("     worst error at rest: ");
    test_print_int(worst);
    test_print("\n");
    CHECK(worst < (1 << 21)); /* 2^-10 of full scale: -60 dB */
}

/* At mix 0 the output is the input exactly, 320 frames late, on each side. */
static void test_dry_is_exact(void)
{
    start(sizeof bulk, 1);
    param(JIM_FWFFT_PARAM_MIX, 0);
    for (uint32_t i = 0; i < 64u; i++) { /* the mix glides to 0 on silence: a whole number of latencies */
        run(0, 0, out_l, out_r, LATENCY);
    }
    jim_phase a = 0;
    for (uint32_t n = 0; n < LONG; n++) {
        in_l[n] = jim_sine_at(a) >> 1;
        in_r[n] = (q31)(a ^ 0x5A5A5A5Au) >> 2;
        a += 7777777u;
    }
    run(in_l, in_r, out_l, out_r, LONG);
    for (uint32_t n = 0; n < LONG; n++) {
        CHECK_EQ_I(out_l[n], n < LATENCY ? 0 : in_l[n - LATENCY]);
        CHECK_EQ_I(out_r[n], n < LATENCY ? 0 : in_r[n - LATENCY]);
    }
}

/* Frozen, the spectrum sounds on after its input stops; let go, it dies away. */
static void test_freeze_holds(void)
{
    start(sizeof bulk, 1);
    at_rest(Q15_MAX);
    sine(jim_note_to_increment(69), 16000);
    run(in_l, in_r, out_l, out_r, LONG);
    uint32_t before = rms(out_l, LONG - 8192u, LONG);
    tap(JIM_FWFFT_TAP_FREEZE);
    run(0, 0, out_l, out_r, LONG);
    uint32_t held = rms(out_l, LONG - 8192u, LONG);
    test_print("     rms before, frozen: ");
    test_print_int(before);
    test_print(", ");
    test_print_int(held);
    test_print("\n");
    CHECK(held > before / 2u && held < before * 2u); /* within 6 dB */
    tap(JIM_FWFFT_TAP_FREEZE);
    run(0, 0, out_l, out_r, LONG);
    CHECK(rms(out_l, LONG - 8192u, LONG) == 0u);
}

/* A level of the bin nearest `hz` in a 1024-point transform of out_l's last 1024 frames. */
static int32_t level_at(uint32_t hz)
{
    static q31 x[1024];
    for (uint32_t n = 0; n < 1024u; n++) {
        x[n] = out_l[LONG - 1024u + n];
    }
    jim_fft_hann(x, 10);
    jim_fft_real((jim_complex *)x, 10);
    uint32_t k = (hz * 1024u + RATE / 2u) / RATE;
    return jim_fft_db(((jim_complex *)x)[k]);
}

/* Shift +10 bins moves a tone at bin 20's centre (3445 Hz) to bin 30's (5168 Hz). */
static void test_shift_moves_a_tone(void)
{
    start(sizeof bulk, 1);
    at_rest(Q15_MAX);
    param(JIM_FWFFT_PARAM_SHIFT, (q15)(((48 + 10) * 32768 + 96) / 97 + 1)); /* +10 bins */
    sine(20u << 24, 16000); /* bin 20 of 256: 20/256 of a turn a frame */
    run(in_l, in_r, out_l, out_r, LONG);
    int32_t moved = level_at(5168u), left = level_at(3445u);
    test_print("     shifted, left behind (dB/256): ");
    test_print_int(moved);
    test_print(", ");
    test_print_int(left);
    test_print("\n");
    CHECK(moved > left + 30 * 256); /* the tone moved: 30 dB more where it went than where it was */
}

/* Held at the longest (2.1 s on average), a tone's bins sound on after it stops, as most haven't run out yet; with
 * hold off the same stop is silence. */
static void test_hold_holds(void)
{
    for (int on = 0; on < 2; on++) {
        start(sizeof bulk, 1);
        at_rest(Q15_MAX);
        sine(20u << 24, 16000);
        run(in_l, in_r, out_l, out_r, LONG);
        param(JIM_FWFFT_PARAM_HOLD, on ? Q15_MAX : 0); /* on: every bin takes the tone as it is, and holds it */
        run(in_l, in_r, out_l, out_r, LONG);
        uint32_t before = rms(out_l, LONG - 8192u, LONG);
        run(0, 0, out_l, out_r, LONG / 2u); /* a quarter of a second of nothing */
        uint32_t after = rms(out_l, LONG / 2u - 4096u, LONG / 2u);
        test_print(on ? "     held, rms before, after: " : "     not held, rms before, after: ");
        test_print_int(before);
        test_print(", ");
        test_print_int(after);
        test_print("\n");
        CHECK(on ? after > before / 4u : after == 0u); /* held: within 12 dB */
    }
}

/* The band gates halfway left (44% of the bands muted, no transport: 16ths at 120 BPM, 5512.5 frames): a tone at
 * 3445 Hz (band 3) is gone on some 16ths of the bar and sounds on others, each 16th one or the other. Gone is about
 * -40 dB: the sine window leaks a tone into bins well outside its band, and those bands still sound. */
static void test_bands_mute(void)
{
    start(sizeof bulk, 1);
    at_rest(Q15_MAX);
    param(JIM_FWFFT_PARAM_GATE, 16384 - 8192);
    sine(20u << 24, 16000);
    uint32_t silent = 0, sounding = 0;
    for (uint32_t step = 0; step < 16u; step++) {
        /* the 16th's middle, clear of the 2.9 ms crossfades and the 7.3 ms latency at its ends */
        const uint32_t begin = step * 11025u / 2u, from = begin + 1024u, to = begin + 5000u;
        static q31 l[5512], r[5512];
        run(in_l, in_r, l, r, from - (step * 11025u / 2u) + 0u); /* up to the middle */
        run(in_l, in_r, l, r, to - from);
        uint32_t level = rms(l, 0, to - from);
        run(in_l, in_r, l, r, (step + 1u) * 11025u / 2u - to); /* the rest of the 16th */
        silent += level < 600u ? 1u : 0u;      /* -31 dB: the sine window's leakage from the bands beside */
        sounding += level > 20000u ? 1u : 0u;
    }
    test_print("     16ths silent, sounding: ");
    test_print_int((int32_t)silent);
    test_print(", ");
    test_print_int((int32_t)sounding);
    test_print("\n");
    CHECK(silent > 0u && sounding > 0u);
    CHECK_EQ_I(silent + sounding, 16);
}

/* Blur at its widest spreads a tone at bin 20's centre into the bins around it, as noise (a vocoder's bins near a
 * tone all turn at its rate: the level they gain needs angles of its own): 3 bins up (517 Hz away) is at least 20 dB
 * louder than without. */
static void test_blur_spreads(void)
{
    int32_t near[2];
    for (int on = 0; on < 2; on++) {
        start(sizeof bulk, 1);
        at_rest(Q15_MAX);
        param(JIM_FWFFT_PARAM_BLUR_CRUSH, on ? 0 : 16384);
        sine(20u << 24, 16000);
        run(in_l, in_r, out_l, out_r, LONG);
        near[on] = level_at(3445u + 517u);
    }
    test_print("     3 bins away, sharp and blurred (dB/256): ");
    test_print_int(near[0]);
    test_print(", ");
    test_print_int(near[1]);
    test_print("\n");
    CHECK(near[1] > near[0] + 20 * 256);
}

/* Every control at its wildest on full-scale noise: it runs, sounds and never wraps (the arithmetic saturates). */
static void test_wild_settings(void)
{
    start(sizeof bulk, 1);
    for (uint8_t p = 0; p < JIM_PARAM_COUNT; p++) {
        param(p, Q15_MAX);
    }
    uint32_t seed = 1u;
    for (uint32_t n = 0; n < LONG; n++) {
        seed = seed * 1664525u + 1013904223u;
        in_l[n] = (q31)seed;
        in_r[n] = (q31)(seed * 3u);
    }
    run(in_l, in_r, out_l, out_r, LONG);
    CHECK(rms(out_l, LONG / 2u, LONG) > 0u);
    for (uint8_t p = 0; p < JIM_PARAM_COUNT; p++) {
        param(p, 16384);
    }
    tap(JIM_FWFFT_TAP_FREEZE);
    run(in_l, in_r, out_l, out_r, LONG);
    CHECK(rms(out_l, LONG / 2u, LONG) > 0u);
}

/* No bulk: the input as it comes. */
static void test_no_bulk(void)
{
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
    { .frame = 0, .type = JIM_EVENT_PARAM, .param = JIM_FWFFT_PARAM_MIX, .value = 26000 },
    { .frame = 20011, .type = JIM_EVENT_PARAM, .param = JIM_FWFFT_PARAM_SHIFT, .value = 21000 },
    { .frame = 35003, .type = JIM_EVENT_PARAM, .param = JIM_FWFFT_PARAM_PHASE, .value = 16384 },
    { .frame = 45007, .type = JIM_EVENT_PARAM, .param = JIM_FWFFT_PARAM_SCRAMBLE, .value = 12000 },
    { .frame = 52001, .type = JIM_EVENT_PARAM, .param = JIM_FWFFT_PARAM_GATE, .value = 26384 }, /* peaks */
    { .frame = 60013, .type = JIM_EVENT_PARAM, .param = JIM_FWFFT_PARAM_BLUR_CRUSH, .value = 20884 }, /* crush */
    { .frame = 66017, .type = JIM_EVENT_PARAM, .param = JIM_FWFFT_PARAM_PHASE, .value = 30000 },
    { .frame = 72019, .type = JIM_EVENT_TAP, .param = JIM_FWFFT_TAP_FREEZE },
    { .frame = 80021, .type = JIM_EVENT_PARAM, .param = JIM_FWFFT_PARAM_SMEAR, .value = 30000 },
    { .frame = 90023, .type = JIM_EVENT_TAP, .param = JIM_FWFFT_TAP_FREEZE },
};
#define FX_EVENTS (sizeof fx_events / sizeof fx_events[0])

static q31 block_l[MAX_BLOCK], block_r[MAX_BLOCK];

/* Gears' chords (the first 2 s) through FWFFT, in place, in host blocks of `block` frames, events on their exact
 * frames, and half a second of tail. */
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
    const uint32_t played = scenario->frames < 2u * RATE ? scenario->frames : 2u * RATE;
    const uint32_t total = played + RATE / 2u;
    for (uint32_t done = 0; done < total;) {
        uint32_t frames = total - done < block ? total - done : block;
        if (done < played) {
            frames = played - done < frames ? played - done : frames;
            jim_runner_render(&runner, block_l, block_r, frames);
        } else {
            for (uint32_t n = 0; n < frames; n++) {
                block_l[n] = block_r[n] = 0;
            }
        }
        for (uint32_t at = 0; at < frames;) {
            while (next < FX_EVENTS && fx_events[next].frame <= done + at) {
                jim_engine_fwfft.handle_event(fx_memory, &fx_events[next++]);
            }
            uint32_t run_frames = frames - at;
            if (next < FX_EVENTS && fx_events[next].frame < done + frames) {
                run_frames = fx_events[next].frame - (done + at);
            }
            jim_engine_fwfft.process(fx_memory, block_l + at, block_r + at, block_l + at, block_r + at, run_frames);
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
        test_print("     gears chords through FWFFT: hash ");
        test_print_hex(reference);
        test_print("\n");
    }
    CHECK(reference == GOLDEN_GEARS_CHORDS);
}

/* Any block size gives the golden's bits: every frame's work starts at a fixed frame count. */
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
    test_print("test_fwfft\n");
    RUN(test_descriptor);
    RUN(test_transparent_at_rest);
    RUN(test_dry_is_exact);
    RUN(test_freeze_holds);
    RUN(test_shift_moves_a_tone);
    RUN(test_hold_holds);
    RUN(test_bands_mute);
    RUN(test_blur_spreads);
    RUN(test_wild_settings);
    RUN(test_no_bulk);
    RUN(test_golden);
    RUN(test_block_size_invariance);
    return test_summary();
}
