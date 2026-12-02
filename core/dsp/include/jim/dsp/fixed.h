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
 *     2*(ah*bh) + ((ah*bl) >> 15) + ((al*bh) >> 15)        (mod 2^32)
 * which drops al*bl (worth less than 2 LSB) and floors the two cross terms
 * separately (less than 1 LSB each), so it is 0 to 3 LSB below
 * floor(a*b / 2^31); tests/test_fixed.c checks the bound against a 64-bit
 * product. Saturated: only Q31_MIN * Q31_MIN overflows, and that is
 * the only input whose sum wraps to Q31_MIN, so the comparison fixes it.
 * Meant for filter and envelope arithmetic, where 3 LSB (about 2^-29.4) is noise.
 */
static inline q31 q31_mul_q31_portable(q31 a, q31 b)
{
    int32_t ah = a >> 16, bh = b >> 16;
    int32_t al = (int32_t)((uint32_t)a & 0xFFFFu), bl = (int32_t)((uint32_t)b & 0xFFFFu);
    uint32_t sum = (uint32_t)(ah * bh) * 2u + (uint32_t)((ah * bl) >> 15) + (uint32_t)((al * bh) >> 15);
    return (q31)(sum - (uint32_t)(sum == 0x80000000u));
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
    /*
     * The three partial products as 16x16 multiplies: ah*bh signed (IS), and
     * the cross terms in mixed mode (M, IS: first operand signed, second
     * unsigned), which only MAC1 does, so their destinations are odd
     * registers (constraint W). The sum is the portable definition's.
     */
    int32_t hh, hl, lh;
    __asm__("%0 = %3.H * %4.H (IS);\n\t"
            "%1 = %3.H * %4.L (M, IS);\n\t"
            "%2 = %4.H * %3.L (M, IS);"
            : "=&d"(hh), "=&W"(hl), "=&W"(lh)
            : "d"(a), "d"(b));
    /*
     * hh + (hh + t) with saturating adds equals the portable sum: hh + t
     * cannot overflow (|hh| <= 2^30, |t| < 2^17); the outer add saturates
     * only for Q31_MIN * Q31_MIN (hh = 2^30, t = 0), the portable overflow
     * case; with hh = 2^30 and t < 0 it lands on Q31_MAX or below unsaturated;
     * and no input's true result is -2^31. No 0x80000000 constant, compare
     * or doubling: 8 instructions.
     */
    int32_t t = (hl >> 15) + (lh >> 15);
    return __builtin_bfin_add_fr1x32(hh, __builtin_bfin_add_fr1x32(hh, t));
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
    return q31_mul_q15_portable(a, b); /* no single-instruction equivalent */
}

static inline q15 q31_to_q15(q31 a)
{
    return (q15)(q31_add_sat(a, 0x8000) >> 16);
}

static inline q31 q15_to_q31(q15 a)
{
    return (q31)a * 65536;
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

/* ---- Block operations. ---- */

/* out[n] = q31_mul_q15(in[n], gain) for n < frames. out may equal in. */
static inline void q31_mul_q15_block_portable(q31 *out, const q31 *in, q15 gain, uint32_t frames)
{
    for (uint32_t n = 0; n < frames; n++) {
        out[n] = q31_mul_q15_portable(in[n], gain);
    }
}

#if JIM_DSP_BFIN_FAST_PATHS
/* src/bfin/q31_mul_q15_block.S; requires gain != Q15_MIN. */
void q31_mul_q15_block_bfin(q31 *out, const q31 *in, q15 gain, uint32_t frames);
#endif

static inline void q31_mul_q15_block(q31 *out, const q31 *in, q15 gain, uint32_t frames)
{
#if JIM_DSP_BFIN_FAST_PATHS
    if (gain != Q15_MIN) {
        q31_mul_q15_block_bfin(out, in, gain, frames);
        return;
    }
#endif
    q31_mul_q15_block_portable(out, in, gain, frames);
}

#endif
