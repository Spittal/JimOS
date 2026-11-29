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
    RUN(test_platform_assumptions);
    RUN(test_add_sat);
    RUN(test_q15_mul_q31);
    RUN(test_q31_mul_q15);
    RUN(test_q31_to_q15);
    return test_summary();
}
