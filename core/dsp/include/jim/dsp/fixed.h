/*
 * Fixed-point arithmetic, bit-exact on every platform.
 *
 * Formats
 *   q15  int16_t, value / 2^15, range [-1, 1)   coefficients, parameters
 *   q31  int32_t, value / 2^31, range [-1, 1)   audio signal, state
 *
 * Rules every operation here follows
 *   - Results are exactly specified (rounding and saturation included), so the
 *     Mac build and the Blackfin build produce identical bits. Golden tests
 *     depend on this.
 *   - No 64-bit arithmetic. On Blackfin a 64-bit multiply is a library call
 *     (__muldi3) costing tens of cycles; every operation here compiles to
 *     native 16x16 multiplies.
 *
 * Platform assumptions (checked in tests/test_fixed.c): two's complement,
 * arithmetic right shift of negative values, and modulo conversion from
 * uint32_t to int32_t. GCC and Clang guarantee all three.
 */
#ifndef JIM_DSP_FIXED_H
#define JIM_DSP_FIXED_H

#include <stdint.h>

typedef int16_t q15;
typedef int32_t q31;

#define Q15_MAX ((q15)0x7FFF)
#define Q15_MIN ((q15)-0x8000)
#define Q31_MAX ((q31)0x7FFFFFFF)
#define Q31_MIN ((q31)(-0x7FFFFFFF - 1))

/* a + b, saturated. */
static inline q31 q31_add_sat(q31 a, q31 b)
{
    q31 sum = (q31)((uint32_t)a + (uint32_t)b);
    /* Overflow iff a and b share a sign that the sum does not. */
    if (((a ^ sum) & (b ^ sum)) < 0) {
        return a < 0 ? Q31_MIN : Q31_MAX;
    }
    return sum;
}

/* a * b in Q31 (a 16x16 product is exact), saturated: only -1 * -1 overflows. */
static inline q31 q15_mul_q31(q15 a, q15 b)
{
    if (a == Q15_MIN && b == Q15_MIN) {
        return Q31_MAX;
    }
    return (q31)((int32_t)a * b) * 2;
}

/*
 * a * b, rounded to nearest (ties toward +infinity), saturated.
 *
 * Split a into a signed high half and an unsigned low half so both partial
 * products fit 32 bits:  a*b / 2^15 = 2*(hi*b) + (lo*b) / 2^15.
 * The first term is an integer, so rounding only the second is exact.
 */
static inline q31 q31_mul_q15(q31 a, q15 b)
{
    if (a == Q31_MIN && b == Q15_MIN) {
        return Q31_MAX;
    }
    int32_t hi = a >> 16;
    int32_t lo = (int32_t)((uint32_t)a & 0xFFFFu);
    uint32_t high_part = (uint32_t)(hi * b) * 2u;
    uint32_t low_part = (uint32_t)((lo * b + (1 << 14)) >> 15);
    return (q31)(high_part + low_part);
}

/* Q31 to Q15, rounded to nearest (ties toward +infinity), saturated. */
static inline q15 q31_to_q15(q31 a)
{
    if (a >= Q31_MAX - 0x7FFF) {
        return Q15_MAX;
    }
    return (q15)((a + 0x8000) >> 16);
}

static inline q31 q15_to_q31(q15 a)
{
    return (q31)a * 65536;
}

#endif
