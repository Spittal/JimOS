/*
 * The audio interrupt's output loop (platform/op1/src/audio_out.h, E388) against the loop it replaced, kept here word
 * for word: the same words to the codec's ring and the same two meters, for every gain the volume knob can set (0 to
 * 32767, at rest and ramping from any to any) and every kind of sample. The same source the unit's image compiles;
 * here on the host and in the Blackfin simulator.
 */
#include <stdint.h>

#include "support/test.h"

#include "../platform/op1/src/audio_out.h"

#define HALF JIM_OP1_AUDIO_HALF

/* audio_op1.c's loop before E388, unchanged but for its names (gain_now, gain_target, peak and heard were the
 * file's). */
static void reference(uint32_t *out, const q31 *left, const q31 *right, int32_t gain_now, int32_t target,
                      uint32_t *peak, uint32_t *heard)
{
    uint32_t loudest = *peak, loud = *heard;
    const int32_t step = (target - gain_now) * 256 / (int32_t)HALF; /* Q15 << 8 a frame */
    int32_t g = gain_now * 256;
    for (uint32_t i = 0; i < HALF; i++) {
        g += step;
        const q15 gain = (q15)(g >> 8);
        out[2u * i] = (uint32_t)q31_mul_q15(left[i], gain);
        out[2u * i + 1u] = (uint32_t)q31_mul_q15(right[i], gain);
        const uint32_t ml = left[i] < 0 ? (uint32_t)-(left[i] + 1) : (uint32_t)left[i];
        const uint32_t mr = right[i] < 0 ? (uint32_t)-(right[i] + 1) : (uint32_t)right[i];
        loud = ml > loud ? ml : loud;
        loud = mr > loud ? mr : loud;
        const uint32_t m = left[i] < 0 ? (uint32_t)-(left[i] + 1) : (uint32_t)left[i];
        if (m > loudest) {
            loudest = m;
        }
    }
    *peak = loudest;
    *heard = loud;
}

/* audio_op1.c's use of the new one: this half's two magnitudes, then each meter raised to its own. */
static void now(uint32_t *out, const q31 *left, const q31 *right, int32_t gain_now, int32_t target, uint32_t *peak,
                uint32_t *heard)
{
    uint32_t loudest = 0, loud = 0;
    jim_op1_audio_out(out, left, right, gain_now, target, &loudest, &loud);
    if (loudest > *peak) {
        *peak = loudest;
    }
    if (loud > *heard) {
        *heard = loud;
    }
}

static uint32_t seed = 0x12345678u;
static uint32_t rnd(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static const q31 edges[] = {
    0,          1,          -1,         2,           -2,          0x7FFF,      0x8000,      0xFFFF,     0x10000,
    0x10001,    -0x7FFF,    -0x8000,    -0x8001,     -0xFFFF,     -0x10000,    -0x10001,    0x3FFFFFFF, 0x40000000,
    0x7FFEFFFF, 0x7FFF0000, 0x7FFF7FFF, 0x7FFF8000,  0x7FFFFFFE,  0x7FFFFFFF,  INT32_MIN,   INT32_MIN + 1,
    -0x7FFF0001, -0x7FFF0000, -0x7FFE8000, -0x40000000, -0x3FFFFFFF, 0x00004000, 0x00003FFF, -0x00004000,
};
#define EDGES (sizeof edges / sizeof edges[0])

static const int32_t gains[] = { 0, 1, 2, 3, 127, 128, 129, 255, 256, 257, 4095, 16383, 16384, 16385, 32639, 32640,
                                 32766, 32767 };
#define GAINS (sizeof gains / sizeof gains[0])

/* kind 0: every sample random; 1: quiet (small magnitudes of both signs); 2: edges; 3: one side only negative, the
 * other only positive; 4: silence but one sample */
static void fill(q31 *left, q31 *right, unsigned kind)
{
    for (uint32_t i = 0; i < HALF; i++) {
        switch (kind) {
        case 0:
            left[i] = (q31)rnd();
            right[i] = (q31)rnd();
            break;
        case 1:
            left[i] = (q31)(rnd() & 0x1FFFFu) - 0x10000;
            right[i] = (q31)(rnd() & 0x1FFu) - 0x100;
            break;
        case 2:
            left[i] = edges[rnd() % EDGES];
            right[i] = edges[rnd() % EDGES];
            break;
        case 3:
            left[i] = (q31)(rnd() | 0x80000000u);
            right[i] = (q31)(rnd() & 0x7FFFFFFFu);
            break;
        default:
            left[i] = right[i] = 0;
            break;
        }
    }
    if (kind == 4) {
        (rnd() & 1u ? left : right)[rnd() % HALF] = edges[rnd() % EDGES];
    }
}

static void same(const q31 *left, const q31 *right, int32_t from, int32_t to, uint32_t peak, uint32_t heard)
{
    static uint32_t want[2u * HALF], got[2u * HALF];
    uint32_t want_peak = peak, want_heard = heard, got_peak = peak, got_heard = heard;
    for (uint32_t i = 0; i < 2u * HALF; i++) {
        want[i] = 0xAAAAAAAAu;
        got[i] = 0x55555555u;
    }
    reference(want, left, right, from, to, &want_peak, &want_heard);
    now(got, left, right, from, to, &got_peak, &got_heard);
    uint32_t differ = 0;
    for (uint32_t i = 0; i < 2u * HALF; i++) {
        differ += want[i] != got[i];
    }
    CHECK_EQ_I(differ, 0);
    CHECK_EQ_I(got_peak, want_peak);
    CHECK_EQ_I(got_heard, want_heard);
}

/* The scaling alone against q31_mul_q15: every edge by every gain listed, and by every gain there is. */
static void test_scaled(void)
{
    for (unsigned e = 0; e < EDGES; e++) {
        uint32_t differ = 0;
        for (int32_t gain = 0; gain <= 32767; gain++) {
            differ += jim_op1_audio_scaled(edges[e], gain) != (uint32_t)q31_mul_q15(edges[e], (q15)gain);
        }
        CHECK_EQ_I(differ, 0);
    }
    uint32_t differ = 0;
    for (uint32_t n = 0; n < 200000u; n++) {
        const q31 a = (q31)rnd();
        const int32_t gain = n & 1u ? (int32_t)(rnd() & 0x7FFFu) : gains[rnd() % GAINS];
        differ += jim_op1_audio_scaled(a, gain) != (uint32_t)q31_mul_q15(a, (q15)gain);
    }
    CHECK_EQ_I(differ, 0);
}

/* The knob at rest: one gain across the half. */
static void test_rest(void)
{
    static q31 left[HALF], right[HALF];
    for (unsigned kind = 0; kind < 5u; kind++) {
        for (unsigned g = 0; g < GAINS; g++) {
            fill(left, right, kind);
            same(left, right, gains[g], gains[g], 0, 0);
        }
        for (unsigned n = 0; n < 40u; n++) {
            const int32_t gain = (int32_t)(rnd() & 0x7FFFu);
            fill(left, right, kind);
            same(left, right, gain, gain, 0, 0);
        }
    }
}

/* The knob turning: from any gain to any other, up and down, by a little and by everything. */
static void test_ramp(void)
{
    static q31 left[HALF], right[HALF];
    for (unsigned kind = 0; kind < 5u; kind++) {
        for (unsigned a = 0; a < GAINS; a++) {
            for (unsigned b = 0; b < GAINS; b++) {
                fill(left, right, kind);
                same(left, right, gains[a], gains[b], 0, 0);
            }
        }
        for (unsigned n = 0; n < 100u; n++) {
            fill(left, right, kind);
            same(left, right, (int32_t)(rnd() & 0x7FFFu), (int32_t)(rnd() & 0x7FFFu), 0, 0);
        }
    }
}

/* The meters: raised from what they held, never lowered; the left's alone in one, both sides' in the other. */
static void test_meters(void)
{
    static q31 left[HALF], right[HALF];
    static const uint32_t held[] = { 0, 1, 0x100, 0x00010000, 0x3FFFFFFF, 0x40000000, 0x7FFFFFFE, 0x7FFFFFFF };
    for (unsigned kind = 0; kind < 5u; kind++) {
        for (unsigned p = 0; p < sizeof held / sizeof held[0]; p++) {
            for (unsigned h = 0; h < sizeof held / sizeof held[0]; h++) {
                fill(left, right, kind);
                same(left, right, 20000, 20000, held[p], held[h]);
            }
        }
    }
    /* by hand: the left's largest is 5, the right's -9 (magnitude 8): peak 5, heard 8; then over meters held higher */
    for (uint32_t i = 0; i < HALF; i++) {
        left[i] = right[i] = 0;
    }
    left[3] = 5;
    left[4] = -3;
    right[100] = -9;
    right[101] = 7;
    static uint32_t out[2u * HALF];
    uint32_t peak = 0, heard = 0;
    now(out, left, right, 32767, 32767, &peak, &heard);
    CHECK_EQ_I(peak, 5);
    CHECK_EQ_I(heard, 8);
    peak = 6;
    heard = 7;
    now(out, left, right, 32767, 32767, &peak, &heard);
    CHECK_EQ_I(peak, 6);
    CHECK_EQ_I(heard, 8);
    left[0] = INT32_MIN;
    now(out, left, right, 0, 0, &peak, &heard);
    CHECK_EQ_I(peak, 0x7FFFFFFF);
    CHECK_EQ_I(heard, 0x7FFFFFFF);
    CHECK_EQ_I(out[0], 0); /* silent at gain 0, whatever the sample */
}

int main(void)
{
    test_print("test_audio_out\n");
    RUN(test_scaled);
    RUN(test_rest);
    RUN(test_ramp);
    RUN(test_meters);
    return test_summary();
}
