/*
 * 64-bit references for jim/dsp/fixed.h: the obvious definitions, independent
 * of fixed.h's tricks. The tests check every operation against them
 * (AGENTS.md, "Rules for code"). Test code only: nothing here may be used on
 * an audio path.
 */
#ifndef JIM_TEST_REFERENCE_H
#define JIM_TEST_REFERENCE_H

#include "jim/dsp/fixed.h"
#include "support/test.h"

/* The obvious 64-bit definition, which q31_mul_q15 must match bit for bit. */
static inline q31 reference_mul_q15(q31 a, q15 b)
{
    int64_t product = ((int64_t)a * b + (1 << 14)) >> 15;
    if (product > Q31_MAX) {
        return Q31_MAX;
    }
    return (q31)product;
}

static inline q31 reference_add_sat(q31 a, q31 b)
{
    int64_t sum = (int64_t)a + b;
    return sum > Q31_MAX ? Q31_MAX : sum < Q31_MIN ? Q31_MIN : (q31)sum;
}

static inline q31 reference_q15_mul_q31(q15 a, q15 b)
{
    int64_t product = (int64_t)a * b * 2;
    return product > Q31_MAX ? Q31_MAX : (q31)product;
}

static inline q15 reference_q31_to_q15(q31 a)
{
    int64_t rounded = ((int64_t)a + 0x8000) >> 16;
    return rounded > Q15_MAX ? Q15_MAX : (q15)rounded;
}

static inline q31 reference_sub_sat(q31 a, q31 b)
{
    int64_t diff = (int64_t)a - b;
    return diff > Q31_MAX ? Q31_MAX : diff < Q31_MIN ? Q31_MIN : (q31)diff;
}

/* The definition of q31_mul2, written with 64-bit arithmetic; q31_mul_q31 is its first half. */
static inline q31 reference_mul2(q31 a, q31 b, q31 c, q31 d)
{
    const int64_t ah = a >> 16, bh = b >> 16, ch = c >> 16, dh = d >> 16;
    const int64_t al = a & 0xFFFF, bl = b & 0xFFFF, cl = c & 0xFFFF, dl = d & 0xFFFF;
    const int64_t high = 2 * (ah * bh + ch * dh);
    const int64_t sum = high + ((ah * bl + bh * al + ch * dl + dh * cl) >> 15);
    return sum > Q31_MAX ? Q31_MAX : sum < Q31_MIN ? Q31_MIN : (q31)sum;
}

static inline q31 reference_mul_q31(q31 a, q31 b)
{
    return reference_mul2(a, b, 0, 0);
}

/* floor(a * b / 2^31), saturated: what q31_mul_q31 approximates. */
static inline int64_t exact_mul_q31(q31 a, q31 b)
{
    int64_t product = (int64_t)a * b;
    int64_t floored = product >= 0 ? product >> 31 : -((-product + 0x7FFFFFFF) >> 31);
    return floored > Q31_MAX ? Q31_MAX : floored;
}

static inline uint32_t lcg(uint32_t *seed)
{
    *seed = *seed * 1664525u + 1013904223u;
    return *seed;
}

/* Report the first mismatch only: a sweep can fail thousands of times. */
#define SWEEP_CHECK(got, want) \
    do { \
        if ((int64_t)(got) != (int64_t)(want)) { \
            CHECK_EQ_I(got, want); \
            return; \
        } \
    } while (0)

#endif
