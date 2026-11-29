/* Fixed-point semantics: edge cases, plus a sweep against a 64-bit reference. */
#include "jim/dsp/fixed.h"
#include "support/test.h"

static void test_platform_assumptions(void)
{
    int32_t minus_three = -3;
    CHECK_EQ_I(minus_three >> 1, -2); /* arithmetic shift */
    CHECK_EQ_I((int32_t)(uint32_t)0x80000000u, Q31_MIN); /* modulo conversion */
}

static void test_add_sat(void)
{
    CHECK_EQ_I(q31_add_sat(5, -3), 2);
    CHECK_EQ_I(q31_add_sat(Q31_MAX, 1), Q31_MAX);
    CHECK_EQ_I(q31_add_sat(Q31_MIN, -1), Q31_MIN);
    CHECK_EQ_I(q31_add_sat(Q31_MAX, Q31_MIN), -1);
}

static void test_q15_mul_q31(void)
{
    CHECK_EQ_I(q15_mul_q31(0x4000, 0x4000), 0x20000000); /* 0.5 * 0.5 = 0.25 */
    CHECK_EQ_I(q15_mul_q31(Q15_MIN, Q15_MIN), Q31_MAX);   /* -1 * -1 saturates */
    CHECK_EQ_I(q15_mul_q31(Q15_MIN, Q15_MAX), -2147418112);
}

/* The obvious 64-bit definition, which q31_mul_q15 must match bit for bit. */
static q31 reference_mul_q15(q31 a, q15 b)
{
    int64_t product = ((int64_t)a * b + (1 << 14)) >> 15;
    if (product > Q31_MAX) {
        return Q31_MAX;
    }
    return (q31)product;
}

static uint32_t lcg(uint32_t *seed)
{
    *seed = *seed * 1664525u + 1013904223u;
    return *seed;
}

static void test_q31_mul_q15(void)
{
    static const q31 edge_a[] = { 0, 1, -1, Q31_MAX, Q31_MIN, Q31_MIN + 1, 0x00008000, 0x7FFF8000 };
    static const q15 edge_b[] = { 0, 1, -1, Q15_MAX, Q15_MIN, 0x4000 };
    for (unsigned i = 0; i < sizeof edge_a / sizeof edge_a[0]; i++) {
        for (unsigned j = 0; j < sizeof edge_b / sizeof edge_b[0]; j++) {
            CHECK_EQ_I(q31_mul_q15(edge_a[i], edge_b[j]), reference_mul_q15(edge_a[i], edge_b[j]));
        }
    }
    uint32_t seed = 1;
    for (int i = 0; i < 20000; i++) {
        q31 a = (q31)lcg(&seed);
        q15 b = (q15)(lcg(&seed) >> 16);
        q31 got = q31_mul_q15(a, b);
        q31 want = reference_mul_q15(a, b);
        if (got != want) {
            CHECK_EQ_I(got, want);
            return;
        }
    }
}

/* 64-bit references: the obvious definitions, independent of fixed.h's tricks. */
static q31 reference_add_sat(q31 a, q31 b)
{
    int64_t sum = (int64_t)a + b;
    return sum > Q31_MAX ? Q31_MAX : sum < Q31_MIN ? Q31_MIN : (q31)sum;
}

static q31 reference_q15_mul_q31(q15 a, q15 b)
{
    int64_t product = (int64_t)a * b * 2;
    return product > Q31_MAX ? Q31_MAX : (q31)product;
}

static q15 reference_q31_to_q15(q31 a)
{
    int64_t rounded = ((int64_t)a + 0x8000) >> 16;
    return rounded > Q15_MAX ? Q15_MAX : (q15)rounded;
}

static q31 reference_sub_sat(q31 a, q31 b)
{
    int64_t diff = (int64_t)a - b;
    return diff > Q31_MAX ? Q31_MAX : diff < Q31_MIN ? Q31_MIN : (q31)diff;
}

/* The definition of q31_mul_q31, written with 64-bit arithmetic. */
static q31 reference_mul_q31(q31 a, q31 b)
{
    if (a == Q31_MIN && b == Q31_MIN) {
        return Q31_MAX;
    }
    int64_t ah = a >> 16, bh = b >> 16, al = a & 0xFFFF, bl = b & 0xFFFF;
    int64_t sum = 2 * ah * bh + ((ah * bl) >> 15) + ((al * bh) >> 15);
    return (q31)sum;
}

/* floor(a * b / 2^31), saturated: what q31_mul_q31 approximates. */
static int64_t exact_mul_q31(q31 a, q31 b)
{
    int64_t product = (int64_t)a * b;
    int64_t floored = product >= 0 ? product >> 31 : -((-product + 0x7FFFFFFF) >> 31);
    return floored > Q31_MAX ? Q31_MAX : floored;
}

/* Report the first mismatch only: a sweep can fail thousands of times. */
#define SWEEP_CHECK(got, want) \
    do { \
        if ((int64_t)(got) != (int64_t)(want)) { \
            CHECK_EQ_I(got, want); \
            return; \
        } \
    } while (0)

static const q31 edge_q31[] = { 0, 1, -1, 2, -2, 0x7FFF, 0x8000, -0x8000, 0x7FFF7FFF, 0x7FFF8000,
                                0x40000000, -0x40000000, Q31_MAX, Q31_MAX - 1, Q31_MIN, Q31_MIN + 1 };
static const q15 edge_q15[] = { 0, 1, -1, 2, 0x3FFF, 0x4000, -0x4000, Q15_MAX, Q15_MIN, Q15_MIN + 1 };
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

/*
 * Every operation that DSP code calls equals its portable definition and a
 * 64-bit reference. On Blackfin, name() is a builtin and this is the proof
 * that the fast path is bit-exact; on the host both are the same code and
 * this checks the portable definitions alone.
 */
static void test_fast_paths_match(void)
{
    for (unsigned i = 0; i < COUNT(edge_q31); i++) {
        for (unsigned j = 0; j < COUNT(edge_q31); j++) {
            q31 a = edge_q31[i], b = edge_q31[j];
            SWEEP_CHECK(q31_add_sat(a, b), reference_add_sat(a, b));
            SWEEP_CHECK(q31_add_sat_portable(a, b), reference_add_sat(a, b));
            SWEEP_CHECK(q31_sub_sat(a, b), reference_sub_sat(a, b));
            SWEEP_CHECK(q31_sub_sat_portable(a, b), reference_sub_sat(a, b));
            SWEEP_CHECK(q31_mul_q31(a, b), reference_mul_q31(a, b));
            int64_t error = exact_mul_q31(a, b) - q31_mul_q31(a, b);
            SWEEP_CHECK(error >= 0 && error <= 3, 1);
        }
        SWEEP_CHECK(q31_to_q15(edge_q31[i]), reference_q31_to_q15(edge_q31[i]));
        SWEEP_CHECK(q31_to_q15_portable(edge_q31[i]), reference_q31_to_q15(edge_q31[i]));
        for (unsigned j = 0; j < COUNT(edge_q15); j++) {
            q31 a = edge_q31[i];
            q15 b = edge_q15[j];
            SWEEP_CHECK(q31_mul_q15(a, b), reference_mul_q15(a, b));
            SWEEP_CHECK(q31_mul_q15_portable(a, b), reference_mul_q15(a, b));
        }
    }
    for (unsigned i = 0; i < COUNT(edge_q15); i++) {
        for (unsigned j = 0; j < COUNT(edge_q15); j++) {
            q15 a = edge_q15[i], b = edge_q15[j];
            SWEEP_CHECK(q15_mul_q31(a, b), reference_q15_mul_q31(a, b));
            SWEEP_CHECK(q15_mul_q31_portable(a, b), reference_q15_mul_q31(a, b));
        }
    }
    uint32_t seed = 3;
    for (int i = 0; i < 50000; i++) {
        q31 a = (q31)lcg(&seed);
        q31 b = (q31)lcg(&seed);
        /* Half the time, push the sum towards overflow. */
        if (i & 1) {
            b = (q31)(((uint32_t)b & 0x7FFFFFFFu) | ((uint32_t)a & 0x80000000u));
        }
        q15 c = (q15)(b >> 16);
        q15 d = (q15)a;
        SWEEP_CHECK(q31_add_sat(a, b), reference_add_sat(a, b));
        SWEEP_CHECK(q31_add_sat_portable(a, b), reference_add_sat(a, b));
        SWEEP_CHECK(q31_sub_sat(a, ~b), reference_sub_sat(a, ~b));
        SWEEP_CHECK(q31_sub_sat_portable(a, ~b), reference_sub_sat(a, ~b));
        SWEEP_CHECK(q31_mul_q31(a, b), reference_mul_q31(a, b));
        int64_t error = exact_mul_q31(a, b) - q31_mul_q31(a, b);
        SWEEP_CHECK(error >= 0 && error <= 3, 1);
        SWEEP_CHECK(q15_mul_q31(c, d), reference_q15_mul_q31(c, d));
        SWEEP_CHECK(q15_mul_q31_portable(c, d), reference_q15_mul_q31(c, d));
        SWEEP_CHECK(q31_to_q15(a), reference_q31_to_q15(a));
        SWEEP_CHECK(q31_to_q15_portable(a), reference_q31_to_q15(a));
    }
}

#define BLOCK_MAX 41u

/* The block kernel (assembly on Blackfin) against the portable loop. */
static int block_matches(q15 gain, uint32_t frames, int in_place, uint32_t *seed)
{
    q31 in[BLOCK_MAX + 2], fast[BLOCK_MAX + 2], slow[BLOCK_MAX + 2];
    for (uint32_t n = 0; n < frames + 2; n++) {
        uint32_t r = lcg(seed);
        /* Mostly random, sometimes the extremes. */
        in[n] = (r & 7u) == 0 ? Q31_MIN : (r & 7u) == 1 ? Q31_MAX : (q31)lcg(seed);
        fast[n] = slow[n] = (q31)lcg(seed);
    }
    if (in_place) {
        for (uint32_t n = 1; n <= frames; n++) {
            fast[n] = slow[n] = in[n];
        }
        q31_mul_q15_block(fast + 1, fast + 1, gain, frames);
        q31_mul_q15_block_portable(slow + 1, slow + 1, gain, frames);
    } else {
        q31_mul_q15_block(fast + 1, in + 1, gain, frames);
        q31_mul_q15_block_portable(slow + 1, in + 1, gain, frames);
    }
    for (uint32_t n = 0; n < frames + 2; n++) {
        if (fast[n] != slow[n]) {
            test_print("     mismatch: gain ");
            test_print_int(gain);
            test_print(" frames ");
            test_print_int(frames);
            test_print(in_place ? " in place\n" : "\n");
            return 0;
        }
    }
    return 1;
}

static void test_mul_block_matches_portable(void)
{
    uint32_t seed = 5;
    for (unsigned g = 0; g < COUNT(edge_q15); g++) {
        for (uint32_t frames = 0; frames <= BLOCK_MAX; frames++) {
            if (!block_matches(edge_q15[g], frames, (int)(frames & 1u), &seed)) {
                CHECK(0);
                return;
            }
        }
    }
    for (int i = 0; i < 2000; i++) {
        if (!block_matches((q15)(lcg(&seed) >> 16), lcg(&seed) % (BLOCK_MAX + 1), i & 1, &seed)) {
            CHECK(0);
            return;
        }
    }
}

static void test_q31_to_q15(void)
{
    CHECK_EQ_I(q31_to_q15(Q31_MAX), Q15_MAX);
    CHECK_EQ_I(q31_to_q15(0x7FFF7FFF), Q15_MAX);
    CHECK_EQ_I(q31_to_q15(Q31_MIN), Q15_MIN);
    CHECK_EQ_I(q31_to_q15(0x00008000), 1);   /* ties toward +infinity */
    CHECK_EQ_I(q31_to_q15(-0x00008000), 0);
    CHECK_EQ_I(q31_to_q15(q15_to_q31(-1234)), -1234);
}

int main(void)
{
    test_print("test_fixed\n");
    test_print(JIM_DSP_BFIN_FAST_PATHS ? "  (Blackfin fast paths)\n" : "  (portable definitions)\n");
    RUN(test_platform_assumptions);
    RUN(test_add_sat);
    RUN(test_q15_mul_q31);
    RUN(test_q31_mul_q15);
    RUN(test_q31_to_q15);
    RUN(test_fast_paths_match);
    RUN(test_mul_block_matches_portable);
    return test_summary();
}
