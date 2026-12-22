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
 *   - No branches. Saturation is computed with masks, so loops over these
 *     operations stay straight-line and become hardware loops.
 *
 * Two definitions of each operation
 *   name_portable()  the specification, in plain C, available on every target
 *   name()           what DSP code calls: the portable definition, or on
 *                    Blackfin a single-instruction builtin where one exists
 * tests/test_fixed.c checks name() against name_portable() (and both against
 * 64-bit references) on edge cases and random sweeps, in the simulator too,
 * so a fast path that differs in a single bit fails the build. Define
 * JIM_DSP_PORTABLE to compile the portable definitions everywhere.
 *
 * Block operations (name_block) follow the same pattern; their Blackfin fast
 * paths are hand-scheduled assembly in src/bfin/.
 *
 * Signal operations (q31_soft_clip, q31_crossfade) are built from the
 * operations above and follow the same pattern: reach for them instead of
 * writing a clipper or a dry/wet mix out again.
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

#if defined(__bfin__) && !defined(JIM_DSP_PORTABLE)
#define JIM_DSP_BFIN_FAST_PATHS 1
#else
#define JIM_DSP_BFIN_FAST_PATHS 0
#endif

/*
 * For a module's own audio-path helpers (a voice's step, a band's loop):
 * always inlined, whatever the compiler's size heuristics say, so the loop
 * that calls them stays one loop with its values in registers. Not for code
 * off the audio path: that is JIM_COLD (jim/module.h).
 */
#if defined(__GNUC__)
#define JIM_INLINE static inline __attribute__((always_inline))
#else
#define JIM_INLINE static inline
#endif

/* ---- Portable definitions: the specification. ---- */

/* a + b, saturated. */
static inline q31 q31_add_sat_portable(q31 a, q31 b)
{
    q31 sum = (q31)((uint32_t)a + (uint32_t)b);
    /* All ones iff a and b share a sign that the sum does not (overflow). */
    int32_t overflow = ((a ^ sum) & (b ^ sum)) >> 31;
    /* The limit in a's direction: Q31_MAX if a >= 0, Q31_MIN if a < 0. */
    q31 limit = (a >> 31) ^ Q31_MAX;
    return (sum & ~overflow) | (limit & overflow);
}

/*
 * a * b in Q31 (a 16x16 product is exact), saturated: only -1 * -1 overflows.
 * Its product, 2^30, is the only one that large, and doubling it wraps to
 * Q31_MIN; subtracting the comparison turns that into Q31_MAX.
 */
static inline q31 q15_mul_q31_portable(q15 a, q15 b)
{
    int32_t product = (int32_t)a * b;
    return (q31)((uint32_t)product * 2u - (uint32_t)(product == 0x40000000));
}

/*
 * a * b, rounded to nearest (ties toward +infinity), saturated.
 *
 * Split a into a signed high half and an unsigned low half so both partial
 * products fit 32 bits:  a*b / 2^15 = 2*(hi*b) + (lo*b) / 2^15.
 * The first term is an integer, so rounding only the second is exact.
 * Only Q31_MIN * Q15_MIN overflows; it wraps to Q31_MIN, and subtracting the
 * comparison turns that into Q31_MAX.
 */
static inline q31 q31_mul_q15_portable(q31 a, q15 b)
{
    int32_t hi = a >> 16;
    int32_t lo = (int32_t)((uint32_t)a & 0xFFFFu);
    uint32_t high_part = (uint32_t)(hi * b) * 2u;
    uint32_t low_part = (uint32_t)((lo * b + (1 << 14)) >> 15);
    uint32_t overflow = (uint32_t)((a == Q31_MIN) & (b == Q15_MIN));
    return (q31)(high_part + low_part - overflow);
}

/* Q31 to Q15, rounded to nearest (ties toward +infinity), saturated. */
static inline q15 q31_to_q15_portable(q31 a)
{
    return (q15)(q31_add_sat_portable(a, 0x8000) >> 16);
}

/* a * 2^n, saturated: n is 0 to 15. */
static inline q31 q31_shl_sat_portable(q31 a, int n)
{
    const q31 shifted = (q31)((uint32_t)a << n);
    const int32_t overflow = -(int32_t)((shifted >> n) != a);
    return (shifted & ~overflow) | (((a >> 31) ^ Q31_MAX) & overflow);
}

/* a - b, saturated. */
static inline q31 q31_sub_sat_portable(q31 a, q31 b)
{
    q31 diff = (q31)((uint32_t)a - (uint32_t)b);
    /* All ones iff a and b differ in sign and the difference does not keep a's. */
    int32_t overflow = ((a ^ b) & (a ^ diff)) >> 31;
    q31 limit = (a >> 31) ^ Q31_MAX;
    return (diff & ~overflow) | (limit & overflow);
}

/*
 * a * b in Q31, from three 16x16 partial products. Not the exact product:
 * with a = ah*2^16 + al and b = bh*2^16 + bl (ah, bh signed; al, bl
 * unsigned), it is defined as
 *     2*(ah*bh) + ((ah*bl + al*bh) >> 15)        (saturated)
 * which drops al*bl (worth less than 2 LSB), so it is 0 to 2 LSB below
 * floor(a*b / 2^31); tests/test_fixed.c checks the bound against a 64-bit
 * product. Saturated: only Q31_MIN * Q31_MIN overflows, and that is
 * the only input whose sum wraps to Q31_MIN, so the comparison fixes it.
 * Meant for filter and envelope arithmetic, where 3 LSB (about 2^-29.4) is noise.
 */
static inline q31 q31_mul_q31_portable(q31 a, q31 b)
{
    int32_t ah = a >> 16, bh = b >> 16;
    int32_t al = (int32_t)((uint32_t)a & 0xFFFFu), bl = (int32_t)((uint32_t)b & 0xFFFFu);
    const int32_t x = ah * bl, y = al * bh;
    const int32_t cross = (x >> 15) + (y >> 15) + (((x & 0x7FFF) + (y & 0x7FFF)) >> 15); /* floor((x + y) / 2^15) */
    return q31_add_sat_portable(ah * bh, ah * bh + cross);
}

/*
 * The cubic soft clip 1.5 g - 0.5 g^3: odd, slope 1.5 at 0, flat at +-1 where
 * it reaches full scale. For a unity-gain knee feed it 2/3 of the signal: the
 * output then reaches full scale, and stays there, once the signal reaches
 * 1.5. Scale and saturate g first; the clip itself has no gain control.
 *
 * Defined as g + (g - cube) / 2 with the cube in Q15:
 *     g15  = q31_to_q15(g)
 *     cube = q15_mul_q31(q31_to_q15(q15_mul_q31(g15, g15)), g15)
 *     q31_add_sat(g, (g - cube) >> 1)
 * so it costs two 16x16 multiplies. The cube only shapes the distortion: its
 * Q15 rounding leaves the result within 2^-15 of the exact curve (about
 * -90 dB; tests/test_fixed.c checks the bound), so it is odd and rising
 * only to that precision (q31_soft_clip(-1) is -2). cube has g's sign and
 * |cube| <= 2^31, so g - cube cannot overflow; the last sum saturates only
 * for |g| above 0.996, where the exact curve is within 2^-15 of +-1 anyway.
 * q31_soft_clip(0) is 0.
 */
static inline q31 q31_soft_clip_portable(q31 g)
{
    q15 g15 = q31_to_q15_portable(g);
    q31 cube = q15_mul_q31_portable(q31_to_q15_portable(q15_mul_q31_portable(g15, g15)), g15);
    return q31_add_sat_portable(g, (g - cube) >> 1);
}

/*
 * a + mix (b - a): a at mix 0, b at mix 1 (a dry/wet mix: a dry, b wet).
 *
 * The difference is taken at half scale, where it always fits, and added
 * back twice, saturating:
 *     half = q31_mul_q31((b >> 1) - (a >> 1), mix)
 *     q31_add_sat(q31_add_sat(a, half), half)
 * One q31_mul_q31. mix is Q31 and meant to be 0..Q31_MAX: mix 0 (and b == a)
 * returns a exactly; over that range the result is at most 8 LSB below and
 * 1 LSB above a + floor(mix (b - a) / 2^31), so Q31_MAX gives b to within
 * that, not exactly (tests/test_fixed.c checks the bound). A negative mix
 * extrapolates beyond a, saturating.
 */
static inline q31 q31_crossfade_portable(q31 a, q31 b, q31 mix)
{
    q31 half = q31_mul_q31_portable((b >> 1) - (a >> 1), mix);
    return q31_add_sat_portable(q31_add_sat_portable(a, half), half);
}

/* ---- What DSP code calls. ---- */

#if JIM_DSP_BFIN_FAST_PATHS
/* The two results of a dual multiply: an even data register and the odd one after it. */
#define JIM_PAIR(even, odd) "=&q0,&q2,&q4,&q6"(even), "=&q1,&q3,&q5,&q7"(odd)
#endif

static inline q31 q31_add_sat(q31 a, q31 b)
{
#if JIM_DSP_BFIN_FAST_PATHS
    return __builtin_bfin_add_fr1x32(a, b); /* R = R + R (S) */
#else
    return q31_add_sat_portable(a, b);
#endif
}

static inline q31 q31_sub_sat(q31 a, q31 b)
{
#if JIM_DSP_BFIN_FAST_PATHS
    return __builtin_bfin_sub_fr1x32(a, b); /* R = R - R (S) */
#else
    return q31_sub_sat_portable(a, b);
#endif
}

static inline q31 q31_mul_q31(q31 a, q31 b)
{
#if JIM_DSP_BFIN_FAST_PATHS
    q31 product;
    __asm__("A1 = %1.H * %2.L (M), A0 = %1.H * %2.H;\n\tA1 += %2.H * %1.L (M);\n\tA1 = A1 >>> 15;\n\t%0 = (A0 += A1);"
            : "=d"(product) : "d"(a), "d"(b) : "A0", "A1");
    return product;
#else
    return q31_mul_q31_portable(a, b);
#endif
}

static inline q31 q15_mul_q31(q15 a, q15 b)
{
#if JIM_DSP_BFIN_FAST_PATHS
    return __builtin_bfin_mult_fr1x32(a, b); /* R = R.L * R.L (fractional, saturating) */
#else
    return q15_mul_q31_portable(a, b);
#endif
}

static inline q31 q31_mul_q15(q31 a, q15 b)
{
#if JIM_DSP_BFIN_FAST_PATHS
    int32_t hh, t;
    /* t = b*lo rounded: (((b*lo >> 14) + 1) >> 1); then hi*b + (hi*b + t), saturating as q31_mul_q31 does. */
    __asm__("%1 = %3.L * %2.L (M, IS), %0 = %3.L * %2.H (IS);\n\t"
            "%1 >>>= 14;\n\t"
            "%1 += 1;\n\t"
            "%1 >>>= 1;\n\t"
            "%1 = %0 + %1;\n\t"
            "%0 = %0 + %1 (S);"
            : JIM_PAIR(hh, t)
            : "d,d,d,d"(a), "d,d,d,d"(b));
    return hh;
#else
    return q31_mul_q15_portable(a, b);
#endif
}

static inline q15 q31_to_q15(q31 a)
{
    return (q15)(q31_add_sat(a, 0x8000) >> 16);
}

static inline q31 q15_to_q31(q15 a)
{
    return (q31)a * 65536;
}

/* The highest set bit's place, 0..31, for x > 0. */
static inline uint32_t u32_top_bit(uint32_t x)
{
#if JIM_DSP_BFIN_FAST_PATHS
    return x >> 31 ? 31u : 30u - (uint32_t)__builtin_bfin_norm_fr1x32((q31)x);
#else
    uint32_t b = 0;
    for (uint32_t half = 16; half; half >>= 1) {
        if (x >> half) {
            x >>= half;
            b += half;
        }
    }
    return b;
#endif
}

/*
 * n / d for 0 < d < 2^15 and n < 2^20 d: a quotient of up to 20 bits, for a 1 / x at control rate. On Blackfin two runs
 * of the divide primitive (PRM rev 2.2 p15-19; as udiv16 in core/gfx/src/path.c), the second on the first's remainder:
 * about 45 cycles, against the library division's 186 (the unit).
 */
static inline uint32_t u32_div_u15(uint32_t n, uint32_t d)
{
#if JIM_DSP_BFIN_FAST_PATHS
#define JIM_DIVQ4 "DIVQ (%0, %1);\n\tDIVQ (%0, %1);\n\tDIVQ (%0, %1);\n\tDIVQ (%0, %1);\n\t"
#define JIM_DIV16(r, d) \
    __asm__("DIVS (%0, %1);\n\t" JIM_DIVQ4 JIM_DIVQ4 JIM_DIVQ4 JIM_DIVQ4 "%0 = %0.L (Z);" : "+d"(r) : "d"(d))
    uint32_t high = n >> 4, low;
    JIM_DIV16(high, d);
    low = n - ((high * d) << 4); /* the remainder: under 16 d */
    JIM_DIV16(low, d);
    return (high << 4) + low;
#undef JIM_DIV16
#undef JIM_DIVQ4
#else
    return n / d;
#endif
}

/*
 * a b + c d in Q31: the high products summed, the four cross products summed and floored once, the total saturated:
 *     2 (ah bh + ch dh) + floor((ah bl + bh al + ch dl + dh cl) / 2^15)
 * (the low products, under 2 LSB each, dropped). Six instructions on
 * Blackfin's two multiply-accumulators, where two q31_mul_q31 and an addition are fifteen.
 */
static inline q31 q31_mul2(q31 a, q31 b, q31 c, q31 d)
{
#if JIM_DSP_BFIN_FAST_PATHS
    q31 sum;
    __asm__("A1 = %1.H * %2.L (M), A0 = %1.H * %2.H;\n\tA1 += %2.H * %1.L (M);\n\t"
            "A1 += %3.H * %4.L (M), A0 += %3.H * %4.H;\n\tA1 += %4.H * %3.L (M);\n\t"
            "A1 = A1 >>> 15;\n\t%0 = (A0 += A1);"
            : "=d"(sum) : "d"(a), "d"(b), "d"(c), "d"(d) : "A0", "A1");
    return sum;
#else
    const int64_t cross = (int64_t)(a >> 16) * (b & 0xFFFF) + (int64_t)(b >> 16) * (a & 0xFFFF)
                          + (int64_t)(c >> 16) * (d & 0xFFFF) + (int64_t)(d >> 16) * (c & 0xFFFF);
    const int64_t sum = ((int64_t)(a >> 16) * (b >> 16) + (int64_t)(c >> 16) * (d >> 16)) * 2 + (cross >> 15);
    return sum > Q31_MAX ? Q31_MAX : sum < Q31_MIN ? Q31_MIN : (q31)sum;
#endif
}

static inline q31 q31_shl_sat(q31 a, int n)
{
#if JIM_DSP_BFIN_FAST_PATHS
    q31 shifted;
    __asm__("%0 = ASHIFT %1 BY %2.L (S);" : "=d"(shifted) : "d"(a), "d"(n));
    return shifted;
#else
    return q31_shl_sat_portable(a, n);
#endif
}

/* |a|, saturated: |Q31_MIN| is Q31_MAX. */
static inline q31 q31_abs_sat(q31 a)
{
#if JIM_DSP_BFIN_FAST_PATHS
    return __builtin_bfin_abs_fr1x32(a); /* R = ABS R */
#else
    const q31 sign = a >> 31, magnitude = (q31)(((uint32_t)a ^ (uint32_t)sign) - (uint32_t)sign);
    return magnitude == Q31_MIN ? Q31_MAX : magnitude;
#endif
}

/* The same sequences on the fast operations: bit-identical, as each step is. */
static inline q31 q31_soft_clip(q31 g)
{
    q15 g15 = q31_to_q15(g);
    q31 cube = q15_mul_q31(q31_to_q15(q15_mul_q31(g15, g15)), g15);
    return q31_add_sat(g, (g - cube) >> 1);
}

static inline q31 q31_crossfade(q31 a, q31 b, q31 mix)
{
    q31 half = q31_mul_q31((b >> 1) - (a >> 1), mix);
    return q31_add_sat(q31_add_sat(a, half), half);
}

#endif
