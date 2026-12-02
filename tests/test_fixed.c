/* Fixed-point semantics: edge cases, plus a sweep against a 64-bit reference. */
#include "jim/dsp/fixed.h"
#include "support/reference.h"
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

/* q31_soft_clip's definition, each step by its 64-bit reference. */
static q31 reference_soft_clip(q31 g)
{
    q15 g15 = reference_q31_to_q15(g);
    q31 cube = reference_q15_mul_q31(reference_q31_to_q15(reference_q15_mul_q31(g15, g15)), g15);
    int64_t sum = (int64_t)g + (((int64_t)g - cube) >> 1);
    return sum > Q31_MAX ? Q31_MAX : sum < Q31_MIN ? Q31_MIN : (q31)sum;
}

/* 1.5 g - 0.5 g^3 with a full-precision cube (floored, saturated): what q31_soft_clip approximates. */
static int64_t exact_soft_clip(q31 g)
{
    int64_t square = ((int64_t)g * g) >> 31; /* at most 2^31, so the next product fits */
    int64_t cube = (square * g) >> 31;
    int64_t y = (3 * (int64_t)g - cube) >> 1;
    return y > Q31_MAX ? Q31_MAX : y < Q31_MIN ? Q31_MIN : y;
}

#define SOFT_CLIP_BOUND (1 << 16) /* 2^-15: the Q15 cube's rounding (fixed.h) */

/* Equal to the reference and the portable definition, and within the bound of the exact curve. */
static int soft_clip_ok(q31 g)
{
    q31 got = q31_soft_clip(g);
    int64_t error = got - exact_soft_clip(g);
    return got == reference_soft_clip(g) && q31_soft_clip_portable(g) == got && error > -SOFT_CLIP_BOUND &&
           error < SOFT_CLIP_BOUND;
}

static void test_soft_clip(void)
{
    CHECK_EQ_I(q31_soft_clip(0), 0);
    CHECK_EQ_I(q31_soft_clip(1), 1);
    CHECK_EQ_I(q31_soft_clip(-1), -2);                  /* the halving floors: odd only to the bound */
    CHECK_EQ_I(q31_soft_clip(0x8000), 0xC000);          /* slope 1.5 at 0 */
    CHECK_EQ_I(q31_soft_clip(-0x8000), -0xC000);
    CHECK_EQ_I(q31_soft_clip(0x40000000), 0x58000000);  /* 0.5 -> 0.6875, exactly: its cube fits Q15 */
    CHECK_EQ_I(q31_soft_clip(-0x40000000), -0x58000000);
    CHECK_EQ_I(q31_soft_clip(0x55555555), 1829354912);  /* 2/3 (a unity-gain knee's 1.0) -> 23/27 = 0.852 */
    CHECK_EQ_I(q31_soft_clip(Q31_MAX), Q31_MAX);        /* flat at full scale */
    CHECK_EQ_I(q31_soft_clip(Q31_MIN), Q31_MIN);
    CHECK_EQ_I(q31_soft_clip(0x7FFF7FFF), Q31_MAX);     /* the last sum saturates */
    for (unsigned i = 0; i < COUNT(edge_q31); i++) {
        SWEEP_CHECK(soft_clip_ok(edge_q31[i]), 1);
    }
    /* Both ends of each Q15 step (where the Q15 cube is furthest off), near +-1 where the sum saturates. */
    for (int32_t g15 = Q15_MAX - 300; g15 <= Q15_MAX; g15++) {
        q31 low = (q31)(g15 * 65536 - 0x8000), high = (q31)(g15 * 65536 + 0x7FFF);
        SWEEP_CHECK(soft_clip_ok(low) && soft_clip_ok(high) && soft_clip_ok(-low) && soft_clip_ok(-high - 1), 1);
    }
    uint32_t seed = 7;
    for (int i = 0; i < 30000; i++) {
        uint32_t r = lcg(&seed);
        /* A third of the time each: any value, the top of a Q15 step, the bottom of one. */
        q31 g = (q31)(i % 3 == 0 ? r : i % 3 == 1 ? (r & 0xFFFF0000u) | 0x7FFFu : (r & 0xFFFF0000u) | 0x8000u);
        if (!soft_clip_ok(g)) {
            CHECK_EQ_I(q31_soft_clip(g), reference_soft_clip(g));
            CHECK_EQ_I(q31_soft_clip(g), exact_soft_clip(g)); /* a bound failure: the two values */
            return;
        }
    }
}

/* q31_crossfade's definition, each step by its 64-bit reference. */
static q31 reference_crossfade(q31 a, q31 b, q31 mix)
{
    int64_t difference = ((int64_t)b >> 1) - ((int64_t)a >> 1); /* fits 32 bits */
    q31 half = reference_mul_q31((q31)difference, mix);
    return reference_add_sat(reference_add_sat(a, half), half);
}

/* a + floor(mix (b - a) / 2^31): what q31_crossfade approximates for mix >= 0 (between a and b: no saturation). */
static int64_t exact_crossfade(q31 a, q31 b, q31 mix)
{
    int64_t product = (int64_t)mix * ((int64_t)b - a); /* below 2^31 x 2^32 */
    return a + (product >> 31);
}

/* Equal to the reference and the portable definition, and for a real mix within the bound of the exact one. */
static int crossfade_ok(q31 a, q31 b, q31 mix)
{
    q31 got = q31_crossfade(a, b, mix);
    int64_t error = mix >= 0 ? got - exact_crossfade(a, b, mix) : 0;
    return got == reference_crossfade(a, b, mix) && q31_crossfade_portable(a, b, mix) == got && error >= -8 &&
           error <= 1;
}

static void test_crossfade(void)
{
    CHECK_EQ_I(q31_crossfade(1000, 3000, 0x40000000), 2000);           /* half way */
    CHECK_EQ_I(q31_crossfade(Q31_MIN, Q31_MAX, 0), Q31_MIN);           /* mix 0: a, exactly */
    CHECK_EQ_I(q31_crossfade(Q31_MAX, Q31_MIN, 0), Q31_MAX);
    CHECK_EQ_I(q31_crossfade(Q31_MIN, Q31_MAX, Q31_MAX), Q31_MAX - 7); /* mix 1: b, within the bound */
    CHECK_EQ_I(q31_crossfade(Q31_MAX, Q31_MIN, Q31_MAX), Q31_MIN + 1);
    CHECK_EQ_I(q31_crossfade(0, Q31_MAX, Q31_MAX), Q31_MAX - 7);
    CHECK_EQ_I(q31_crossfade(Q31_MAX, 0, -0x40000000), Q31_MAX);       /* a negative mix extrapolates, saturated */
    for (unsigned i = 0; i < COUNT(edge_q31); i++) {
        for (unsigned j = 0; j < COUNT(edge_q31); j++) {
            SWEEP_CHECK(q31_crossfade(edge_q31[i], edge_q31[i], edge_q31[j]), edge_q31[i]); /* b == a: a, any mix */
            SWEEP_CHECK(q31_crossfade(edge_q31[i], edge_q31[j], 0), edge_q31[i]);
            for (unsigned k = 0; k < COUNT(edge_q31); k++) {
                SWEEP_CHECK(crossfade_ok(edge_q31[i], edge_q31[j], edge_q31[k]), 1);
            }
        }
    }
    uint32_t seed = 11;
    for (int i = 0; i < 30000; i++) {
        q31 a = (q31)lcg(&seed), b = (q31)lcg(&seed), mix = (q31)lcg(&seed);
        if (i & 1) {
            mix = (q31)((uint32_t)mix & 0x7FFFFFFFu); /* half the time a real mix, where the bound holds */
        }
        if (!crossfade_ok(a, b, mix)) {
            CHECK_EQ_I(q31_crossfade(a, b, mix), reference_crossfade(a, b, mix));
            CHECK_EQ_I(q31_crossfade(a, b, mix), exact_crossfade(a, b, mix)); /* a bound failure: the two values */
            return;
        }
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
    RUN(test_soft_clip);
    RUN(test_crossfade);
    RUN(test_mul_block_matches_portable);
    return test_summary();
}
