/* jim/dsp/math.h: 2^x, log2 and decibels against doubles, at their edges, and the same bits on every target. */
#include "jim/dsp/math.h"
#include "support/test.h"

#define GOLDEN 0xea8bbe0eu

static void test_edges(void)
{
    CHECK_EQ_I(jim_exp2(-1), 0);
    for (int32_t k = 0; k < 32; k++) {
        CHECK(jim_exp2(k << 16) == 1u << k);
        CHECK_EQ_I(jim_log2(1u << k), k << 16);
        CHECK_EQ_I(u32_top_bit(1u << k), k);
        CHECK_EQ_I(u32_top_bit((1u << k) | ((1u << k) - 1u)), k);
    }
    CHECK(jim_exp2(32 << 16) == UINT32_MAX);
    CHECK(jim_exp2(INT32_MAX) == UINT32_MAX);
    CHECK(jim_exp2(INT32_MIN) == 0);
    CHECK_EQ_I(jim_log2(0), 0);
    CHECK((32 << 16) - jim_log2(UINT32_MAX) <= 2);
    CHECK_EQ_I(jim_exp2_q31(0), Q31_MAX);
    CHECK_EQ_I(jim_exp2_q31(INT32_MAX), Q31_MAX);
    CHECK_EQ_I(jim_exp2_q31(-(1 << 16)), 1 << 30);
    CHECK_EQ_I(jim_exp2_q31(-(31 << 16)), 1);
    CHECK_EQ_I(jim_exp2_q31(-(31 << 16) - 1), 0);
    CHECK_EQ_I(jim_exp2_q31(INT32_MIN), 0);
}

static void test_same_bits(void)
{
    uint32_t hash = TEST_HASH_START;
    for (uint32_t x = 0; x < 32u << 16; x += 997u) {
        const q31 a = (q31)jim_exp2((int32_t)x), b = jim_log2(x * 2047u);
        const q31 c = jim_octaves_to_db((int32_t)x - (16 << 16)), d = jim_db_to_octaves((int32_t)x - (16 << 16));
        hash = test_hash_stereo(test_hash_stereo(hash, &a, &b, 1), &c, &d, 1);
    }
    if (hash != GOLDEN) {
        test_print_hex(hash);
        test_print("\n");
    }
    CHECK(hash == GOLDEN);
}

#ifdef JIM_TEST_HOST
#include <math.h>
#include <stdio.h>

static void test_accurate(void)
{
    double worst_exp = 0, worst_log = 0, worst_db = 0;
    for (int32_t x = 20 << 16; x < 32 << 16; x += 7) { /* 20 octaves up: rounding down is under 1e-6 */
        worst_exp = fmax(worst_exp, fabs(jim_exp2(x) / exp2(x / 65536.0) - 1));
    }
    for (double x = 1; x < 4294967295.0; x *= 1.00013) {
        worst_log = fmax(worst_log, fabs(jim_log2((uint32_t)x) / 65536.0 - log2((uint32_t)x)));
    }
    for (int32_t o = -(128 << 16); o < 128 << 16; o += 997) {
        const double db = o / 65536.0 * 20 * log10(2);
        worst_db = fmax(worst_db, fabs(jim_octaves_to_db(o) / 65536.0 - db));
        worst_db = fmax(worst_db, fabs(jim_db_to_octaves(o) / 65536.0 - o / 65536.0 / (20 * log10(2))));
    }
    printf("    2^x within %.1e, log2 within %.1e octave, decibels within %.1e\n", worst_exp, worst_log, worst_db);
    CHECK(worst_exp < 5e-6);
    CHECK(worst_log < 2e-4);
    CHECK(worst_db < 1e-4);
}
#endif

int main(void)
{
    test_print("test_math\n");
    RUN(test_edges);
    RUN(test_same_bits);
#ifdef JIM_TEST_HOST
    RUN(test_accurate);
#endif
    return test_summary();
}
