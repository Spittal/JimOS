/*
 * The sample reader (jim/dsp/sample.h): its exact semantics against a 64-bit reference (a sweep of random data, steps
 * and gains, both directions), the edges (full-scale steps, the carry, the limits, a stopped head), and the pitch steps.
 */
#include "jim/dsp/sample.h"
#include "support/test.h"

static uint32_t rng = 0x12345678u;

static uint32_t next(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

#define DATA 4096
static int16_t data[DATA + 1];
static q31 got[256], want[256];

/* The reference: position and gain in 64 bits, the frame as sample.h writes it. */
static uint32_t reference(const jim_sample_head *start, int32_t limit, q31 *mix, uint32_t frames)
{
    int64_t position = (int64_t)start->index * 4294967296LL + start->fraction;
    const int64_t step = (int64_t)start->step_whole * 4294967296LL + start->step_fraction;
    int64_t gain = start->gain;
    uint32_t n = 0;
    for (; n < frames; n++) {
        const int64_t index = position >> 32; /* floor */
        if (step >= 0 ? index >= limit : index < limit) {
            break;
        }
        const int64_t f15 = (position & 0xFFFFFFFFLL) >> 17;
        const int64_t s0 = data[index], s1 = data[index + 1];
        int64_t d = (s1 - s0) * f15;
        const int64_t x = s0 + (d >= 0 ? d >> 15 : -((-d + 32767) >> 15)); /* floor, spelled out */
        int64_t product = x * (gain >> 16) * 2;
        product = product > 2147483647LL ? 2147483647LL : product;
        int64_t sum = (int64_t)mix[n] + product;
        mix[n] = (q31)(sum > 2147483647LL ? 2147483647LL : sum < -2147483648LL ? -2147483648LL : sum);
        gain += start->gain_step;
        position += step;
    }
    return n;
}

static void fill_random(void)
{
    for (int i = 0; i <= DATA; i++) {
        data[i] = (int16_t)next();
    }
}

static void test_sweep_against_reference(void)
{
    fill_random();
    for (int round = 0; round < 3000; round++) {
        jim_sample_head head;
        const int backwards = (int)(next() & 1u);
        head.step_whole = (int32_t)(next() % 5u); /* 0..4 frames, plus a fraction */
        head.step_fraction = next();
        if (round % 7 == 0) {
            head.step_fraction = 0;
        }
        if (backwards) {
            jim_sample_backwards(&head);
        }
        head.index = (int32_t)(1200u + next() % 1600u);
        head.fraction = next();
        head.gain = (q31)(next() & 0x7FFFFFFFu);
        const uint32_t frames = 1u + next() % 256u;
        /* a ramp that stays in range over the frames: to a random level */
        const q31 to = (q31)(next() & 0x7FFFFFFFu);
        head.gain_step = (to >> 8) - (head.gain >> 8); /* over 256 frames at most: never past `to` */
        const int32_t limit = backwards ? (int32_t)(next() % 1200u) : (int32_t)(2800u + next() % 1295u);
        for (uint32_t n = 0; n < 256; n++) {
            got[n] = want[n] = (q31)next();
        }
        jim_sample_head copy = head;
        const uint32_t made = jim_sample_mix(&head, data, limit, got, frames);
        const uint32_t expected = reference(&copy, limit, want, frames);
        CHECK_EQ_I(made, expected);
        for (uint32_t n = 0; n < 256; n++) {
            if (got[n] != want[n]) {
                CHECK_EQ_I(got[n], want[n]);
                return;
            }
        }
        /* the head ends where the reference's does */
        const int64_t p0 = (int64_t)copy.index * 4294967296LL + copy.fraction;
        const int64_t step = (int64_t)copy.step_whole * 4294967296LL + copy.step_fraction;
        const int64_t p1 = (int64_t)head.index * 4294967296LL + head.fraction;
        CHECK(p1 == p0 + step * (int64_t)made);
        CHECK_EQ_I(head.gain, copy.gain + (int32_t)made * copy.gain_step);
    }
}

/* Whole positions give the samples themselves, at full gain to within the gain's top bit: x * 32767 * 2. */
static void test_whole_positions_and_extremes(void)
{
    data[0] = 32767;
    data[1] = -32768;
    data[2] = -32768;
    data[3] = 0;
    jim_sample_head h = { 0, 0, 1, 0, Q31_MAX, 0 };
    q31 mix[3] = { 0, 0, 0 };
    CHECK_EQ_I(jim_sample_mix(&h, data, 3, mix, 3), 3);
    CHECK_EQ_I(mix[0], 32767 * 32767 * 2);
    CHECK_EQ_I(mix[1], -32768 * 32767 * 2);
    CHECK_EQ_I(h.index, 3);
    /* halfway between full-scale opposites: floor(-65535 x 16384 / 32768) = -32768, so 32767 - 32768 */
    jim_sample_head half = { 0, 0x80000000u, 0, 0, Q31_MAX, 0 };
    q31 m = 0;
    CHECK_EQ_I(jim_sample_mix(&half, data, 1, &m, 1), 1);
    CHECK_EQ_I(m, -1 * 32767 * 2);
    /* the mix saturates */
    jim_sample_head full = { 0, 0, 1, 0, Q31_MAX, 0 };
    q31 high = Q31_MAX - 5;
    jim_sample_mix(&full, data, 1, &high, 1);
    CHECK_EQ_I(high, Q31_MAX);
}

/* The limits: forwards stops at index == limit, backwards below it; a head already past makes nothing. */
static void test_limits(void)
{
    fill_random();
    q31 mix[64] = { 0 };
    jim_sample_head f = { 10, 0, 1, 0x80000000u, Q31_MAX, 0 }; /* 1.5 a frame: 10, 11.5, 13, 14.5, 16 */
    CHECK_EQ_I(jim_sample_mix(&f, data, 16, mix, 64), 4);
    CHECK_EQ_I(f.index, 16);
    CHECK_EQ_I(jim_sample_mix(&f, data, 16, mix, 64), 0);
    jim_sample_head b = { 10, 0, 1, 0x80000000u, Q31_MAX, 0 };
    jim_sample_backwards(&b); /* -1.5: -2 + 0.5 */
    CHECK_EQ_I(b.step_whole, -2);
    CHECK_EQ_I(b.step_fraction, 0x80000000u);
    CHECK_EQ_I(jim_sample_mix(&b, data, 4, mix, 64), 5); /* 10, 8.5, 7, 5.5, 4 */
    CHECK_EQ_I(b.index, 2);
    CHECK_EQ_I(b.fraction, 0x80000000u);
    jim_sample_head whole = { 5, 0, 3, 0, 0, 0 };
    jim_sample_backwards(&whole);
    CHECK_EQ_I(whole.step_whole, -3);
    CHECK_EQ_I(whole.step_fraction, 0);
    /* a stopped head (step 0) makes every frame asked for, all the same */
    jim_sample_head still = { 7, 0x40000000u, 0, 0, Q31_MAX, 0 };
    for (int n = 0; n < 64; n++) {
        mix[n] = 0;
    }
    CHECK_EQ_I(jim_sample_mix(&still, data, 8, mix, 64), 64);
    CHECK_EQ_I(mix[63], mix[0]);
}

/* The fraction's carry: 0.25 a frame from just below a whole frame. */
static void test_carry(void)
{
    q31 mix[8] = { 0 };
    jim_sample_head h = { 3, 0xE0000000u, 0, 0x40000000u, 0, 0 };
    CHECK_EQ_I(jim_sample_mix(&h, data, 100, mix, 2), 2);
    CHECK_EQ_I(h.index, 4);
    CHECK_EQ_I(h.fraction, 0x60000000u);
}

/* The pitch steps: 0 cents exactly 1, octaves exact powers of two, a fifth within 2^-14, and backwards exact. */
static void test_steps(void)
{
    jim_sample_head h;
    jim_sample_step(&h, 0);
    CHECK_EQ_I(h.step_whole, 1);
    CHECK_EQ_I(h.step_fraction, 0);
    jim_sample_step(&h, 1200);
    CHECK_EQ_I(h.step_whole, 2);
    CHECK_EQ_I(h.step_fraction, 0);
    jim_sample_step(&h, 4800);
    CHECK_EQ_I(h.step_whole, 16);
    CHECK_EQ_I(h.step_fraction, 0);
    jim_sample_step(&h, -1200);
    CHECK_EQ_I(h.step_whole, 0);
    CHECK_EQ_I(h.step_fraction, 0x80000000u);
    jim_sample_step(&h, -4800);
    CHECK_EQ_I(h.step_whole, 0);
    CHECK_EQ_I(h.step_fraction, 0x10000000u);
    jim_sample_step(&h, 9999); /* clamped: four octaves */
    CHECK_EQ_I(h.step_whole, 16);
    /* every semitone from -48 to +48 against 2^(k/12) x 2^32 (exact values, rounded), within 2^-14 relative */
    static const int64_t semitones[12] = { 4294967296LL, 4550359342LL, 4820937788LL, 5107605667LL, 5411319705LL,
                                           5733093519LL, 6074001000LL, 6435179895LL, 6817835604LL, 7223245206LL,
                                           7652761717LL, 8107818609LL };
    for (int32_t k = -48; k <= 48; k++) {
        jim_sample_step(&h, k * 100);
        const int64_t q32 = (int64_t)h.step_whole * 4294967296LL + h.step_fraction;
        const int32_t octave = (k + 48) / 12 - 4, within = (k + 48) % 12;
        const int64_t exact = octave >= 0 ? semitones[within] << octave : semitones[within] >> -octave;
        const int64_t error = q32 > exact ? q32 - exact : exact - q32;
        CHECK(error <= (exact >> 14) + 1);
    }
    /* rising: every cent a larger step */
    int64_t last = 0;
    for (int32_t c = -4800; c <= 4800; c++) {
        jim_sample_step(&h, c);
        const int64_t q = (int64_t)h.step_whole * 4294967296LL + h.step_fraction;
        CHECK(q > last);
        last = q;
    }
}


/* ---- regions ---- */

/* The frames a region plays, as the samples they read (data[i] = 100 i, whole steps, full gain). */
static uint32_t play_frames(jim_sample_play *p, int32_t *out, uint32_t frames, int *ended)
{
    for (int i = 0; i <= 64; i++) {
        data[i] = (int16_t)(100 * i);
    }
    q31 mix[64] = { 0 };
    p->head.gain = 0x7FFF0000;
    *ended = !jim_sample_play_run(p, data, mix, frames);
    uint32_t n = 0;
    for (; n < frames && mix[n] != 0; n++) {
        out[n] = mix[n] / (32767 * 2) / 100;
    }
    return n;
}

static int same(const int32_t *a, const int32_t *b, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        if (a[i] != b[i]) {
            CHECK_EQ_I(a[i], b[i]);
            return 0;
        }
    }
    return 1;
}

static void test_regions(void)
{
    jim_sample_play p;
    int32_t out[64];
    int ended;
    /* once, forwards: 10..19 then the end */
    jim_sample_play_start(&p, 10, 20, 10, JIM_SAMPLE_ONCE, 0, 0);
    CHECK_EQ_I(jim_sample_play_left(&p), 10);
    CHECK_EQ_I(play_frames(&p, out, 30, &ended), 10);
    CHECK(ended);
    static const int32_t once[] = { 10, 11, 12, 13, 14, 15, 16, 17, 18, 19 };
    CHECK(same(out, once, 10));
    /* once, reversed: 19..10 */
    jim_sample_play_start(&p, 10, 20, 10, JIM_SAMPLE_ONCE, 1, 0);
    CHECK_EQ_I(jim_sample_play_left(&p), 10);
    CHECK_EQ_I(play_frames(&p, out, 30, &ended), 10);
    CHECK(ended);
    static const int32_t back[] = { 19, 18, 17, 16, 15, 14, 13, 12, 11, 10 };
    CHECK(same(out, back, 10));
    /* looping 4..7 after 1..7 (start 1: frame 0 would read as silence) */
    jim_sample_play_start(&p, 1, 8, 4, JIM_SAMPLE_LOOP, 0, 0);
    CHECK_EQ_I(play_frames(&p, out, 16, &ended), 16);
    CHECK(!ended);
    static const int32_t loop[] = { 1, 2, 3, 4, 5, 6, 7, 4, 5, 6, 7, 4, 5, 6, 7, 4 };
    CHECK(same(out, loop, 16));
    /* looping, reversed: 7..4, then wrapping to 7 */
    jim_sample_play_start(&p, 1, 8, 4, JIM_SAMPLE_LOOP, 1, 0);
    CHECK_EQ_I(play_frames(&p, out, 10, &ended), 10);
    static const int32_t loop_back[] = { 7, 6, 5, 4, 7, 6, 5, 4, 7, 6 };
    CHECK(same(out, loop_back, 10));
    /* ping-pong: up to 7, mirrored about 7 (6, 5, 4), about 4 (5, 6, 7), ... */
    jim_sample_play_start(&p, 1, 8, 4, JIM_SAMPLE_PINGPONG, 0, 0);
    CHECK_EQ_I(play_frames(&p, out, 16, &ended), 16);
    static const int32_t pong[] = { 1, 2, 3, 4, 5, 6, 7, 6, 5, 4, 5, 6, 7, 6, 5, 4 };
    CHECK(same(out, pong, 16));
    /* twice the speed, looping 4..7: 1, 3, 5, 7, then 9 wraps to 5 */
    jim_sample_play_start(&p, 1, 8, 4, JIM_SAMPLE_LOOP, 0, 1200);
    CHECK_EQ_I(play_frames(&p, out, 8, &ended), 8);
    static const int32_t fast[] = { 1, 3, 5, 7, 5, 7, 5, 7 };
    CHECK(same(out, fast, 8));
    /* a loop shorter than a step (eight times the speed, a 2-frame loop): stays inside it */
    jim_sample_play_start(&p, 1, 8, 6, JIM_SAMPLE_LOOP, 0, 3600);
    CHECK_EQ_I(play_frames(&p, out, 8, &ended), 8);
    for (int i = 1; i < 8; i++) {
        CHECK(out[i] >= 6 && out[i] <= 7);
    }
}

/* ---- recording ---- */

static int16_t tape[1000 + 1];
static uint8_t peaks[(1000 >> JIM_SAMPLE_PEAK_SHIFT) + 1];

static void test_recording(void)
{
    jim_sample_recorder r = { tape, peaks, 1000, 0, 0, 0, 0, 0, JIM_SAMPLE_REC_WAITING };
    r.gain = jim_sample_gain_db(0);
    r.threshold = 1000;
    q31 in[600];
    for (int n = 0; n < 600; n++) { /* quiet for 100 frames, then a ramp of 16-bit values */
        in[n] = n < 100 ? (q31)(500 << 16) : (q31)((n * 50 - 30000) << 16);
    }
    jim_sample_record(&r, in, in, 600);
    /* n * 50 - 30000 reaches |1000| at n = 580 going down? from -25000 at n = 100: loud at once */
    CHECK_EQ_I(r.state, JIM_SAMPLE_REC_ON);
    CHECK_EQ_I(r.frames, 500);
    CHECK_EQ_I(tape[0], 100 * 50 - 30000);
    CHECK_EQ_I(tape[499], 599 * 50 - 30000);
    CHECK_EQ_I(r.meter, 25000);
    CHECK_EQ_I(peaks[0], 25000 >> 7);
    jim_sample_record(&r, in, 0, 600); /* right null: left alone, mono = left/2 + left/2 */
    CHECK_EQ_I(r.state, JIM_SAMPLE_REC_FULL);
    CHECK_EQ_I(r.frames, 1000);
    CHECK_EQ_I(tape[500], 500);
    CHECK_EQ_I(jim_sample_record_end(&r), 1000);
    CHECK_EQ_I(tape[1000], tape[999]);
    CHECK_EQ_I(r.state, JIM_SAMPLE_REC_OFF);
    /* +24 dB saturates: 16x of 0.25 full scale clips to 32767 */
    jim_sample_recorder loud = { tape, peaks, 1000, 0, 0, 0, 0, 0, JIM_SAMPLE_REC_WAITING };
    loud.gain = jim_sample_gain_db(30);
    CHECK_EQ_I(loud.gain, 2127207634);
    q31 quarter[4] = { 0x20000000, -0x20000000, 1 << 16, 0 };
    jim_sample_record(&loud, quarter, quarter, 4);
    CHECK_EQ_I(tape[0], 32767);
    CHECK_EQ_I(tape[1], -32768);
    CHECK_EQ_I(tape[2], 16); /* 1 x 15.85, rounded */
    /* waiting, never loud enough: nothing */
    jim_sample_recorder quiet = { tape, peaks, 1000, 0, 0, 0, 0, 0, JIM_SAMPLE_REC_WAITING };
    quiet.gain = jim_sample_gain_db(0);
    quiet.threshold = 30000;
    jim_sample_record(&quiet, in, in, 600);
    CHECK_EQ_I(quiet.frames, 0);
    CHECK_EQ_I(jim_sample_record_end(&quiet), 0);
}

int main(void)
{
    RUN(test_sweep_against_reference);
    RUN(test_whole_positions_and_extremes);
    RUN(test_limits);
    RUN(test_carry);
    RUN(test_steps);
    RUN(test_regions);
    RUN(test_recording);
    return test_summary();
}
