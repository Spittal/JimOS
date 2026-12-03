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

int main(void)
{
    RUN(test_sweep_against_reference);
    RUN(test_whole_positions_and_extremes);
    RUN(test_limits);
    RUN(test_carry);
    RUN(test_steps);
    return test_summary();
}
