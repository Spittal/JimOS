/*
 * Band-limited sawtooth by polyBLEP.
 *
 * A naive sawtooth jumps from +1 to -1 once per cycle, and that step aliases.
 * polyBLEP adds a two-sample polynomial correction around each step:
 * with x the signed distance to the step in samples (|x| < 1),
 *     saw = naive + (1 - |x|)^2   just after the step   (x >= 0)
 *     saw = naive - (1 - |x|)^2   just before it        (x < 0)
 * and nothing elsewhere. A pulse is the difference of two saws.
 *
 * Fixed point: phases are 32-bit (jim_phase), so x = d / increment with d
 * the phase read as a signed number. The division is replaced by a
 * reciprocal computed when the increment changes (jim_blep_norm). The
 * correction is computed only near the step (see jim_blep_saw).
 */
#ifndef JIM_DSP_OSC_BLEP_H
#define JIM_DSP_OSC_BLEP_H

#include <stdint.h>

#include "jim/dsp/fixed.h"
#include "jim/dsp/osc_sine.h" /* jim_phase */

/* Per-oscillator constants, recomputed only when the increment changes. */
typedef struct jim_blep_norm {
    uint32_t shift; /* increment >> shift lies in [2^14, 2^15) */
    int32_t recip;  /* 2^30 / (increment >> shift), at most 2^16 */
} jim_blep_norm;

/* For increments from 2^14 (0.17 Hz) to below 2^31 (half the sample rate). */
jim_blep_norm jim_blep_norm_for(uint32_t increment);

/* The polyBLEP correction for a phase within one sample of the step. */
static inline q31 jim_blep_residual(jim_phase phase, uint32_t increment, jim_blep_norm norm)
{
    int32_t d = (int32_t)phase;       /* distance to the step, in phase units */
    int32_t sign = d >> 31;           /* 0 after the step, -1 before it */
    uint32_t distance = ((uint32_t)d ^ (uint32_t)sign) - (uint32_t)sign;
    int32_t near = (int32_t)(increment - distance); /* > 0 only within one sample */
    near = near < 0 ? 0 : near;
    /* (1 - |x|) in Q15: (near / increment), via the reciprocal. */
    int32_t y = (int32_t)((((uint32_t)near >> norm.shift) * (uint32_t)norm.recip) >> 15);
    y = y > Q15_MAX ? Q15_MAX : y;
    q31 residual = q15_mul_q31((q15)y, (q15)y);
    return (residual ^ sign) - sign;
}

/*
 * One band-limited sawtooth sample, -1 at phase 0 rising to +1.
 *
 * The correction is non-zero only while the phase is within one increment
 * of the step: two samples a cycle. So it sits behind a branch the compiler
 * lays out as not taken; the common path is the naive saw plus an add and a
 * compare. The condition is exactly "residual may be non-zero" (phase + increment
 * lies in (0, 2 * increment)), so the output equals computing it always.
 */
static inline q31 jim_blep_saw(jim_phase phase, uint32_t increment, jim_blep_norm norm)
{
    uint32_t naive = phase ^ 0x80000000u;
    if (__builtin_expect((uint32_t)(phase + increment) - 1u < 2u * increment - 1u, 0)) {
        naive += (uint32_t)jim_blep_residual(phase, increment, norm);
    }
    return (q31)naive;
}

/*
 * 4-point polyBLEP (E13). The step is band-limited by the integral H of the
 * cubic B-spline, which spreads it over four samples instead of two. With x
 * the distance to the step in samples (0 <= x < 2) the correction is
 * +2 h(x) after the step and -2 h(x) before it, where
 *     h(x) = 1/2 - 2x/3 + x^3/3 - x^4/8     0 <= x < 1
 *     h(x) = (2 - x)^4 / 24                 1 <= x < 2
 * (h = 1/2 at the step, falling smoothly to 0 two samples away).
 *
 * Fixed point: x in Q15 from the same reciprocal as the 2-point form (x up
 * to 2.0, so Q15 values up to 65535), h in Q30 from 16x16-bit products,
 * then the correction 2 h in Q31 is h << 2. The polynomial constants are
 * rounded to Q15 or Q20: the result is within a few 2^16 of exact (tests).
 */
static inline q31 jim_blep4_residual(jim_phase phase, jim_blep_norm norm)
{
    int32_t d = (int32_t)phase;
    int32_t sign = d >> 31;
    uint32_t distance = ((uint32_t)d ^ (uint32_t)sign) - (uint32_t)sign;
    int32_t x = (int32_t)((((distance >> norm.shift) * (uint32_t)norm.recip)) >> 15); /* Q15, < 2^16 */
    int32_t h;
    if (x >= 32768) {
        int32_t v = 65536 - x;                  /* 2 - x, Q15 in [0, 1] */
        v = v < 0 ? 0 : v;
        int32_t v2 = (v * v) >> 15;             /* Q15 */
        h = ((v2 * v2) >> 15) * 43691 >> 5;     /* v^4 / 24, Q30 (43691 = 2^20 / 24) */
    } else {
        int32_t x2 = (x * x) >> 15;             /* Q15 */
        int32_t x3 = (x2 * x) >> 15;            /* Q15 */
        h = (1 << 29)                           /* 1/2 */
            - ((x * 43691) >> 1)                /* 2x/3   (43691 = 2^16 * 2/3) */
            + x3 * 10923                        /* x^3/3  (10923 = 2^15 / 3) */
            - ((x2 * x2) >> 3);                 /* x^4/8 */
        h = h < 0 ? 0 : h;
    }
    /* 2h in Q31, negated before the step; unsigned, because h = 1/2 gives 2^31 (see jim_blep4_saw). */
    uint32_t residual = (uint32_t)h << 2;
    return (q31)((residual ^ (uint32_t)sign) - (uint32_t)sign);
}

/*
 * One 4-point band-limited sawtooth sample. The correction acts within two
 * samples of the step, four samples a cycle, so it sits behind a not-taken
 * branch as in jim_blep_saw. The sum is formed in unsigned arithmetic: the
 * exact result always lies in [-1, 1) (the integrated B-spline is monotone,
 * so there is no overshoot), so the wrap of h = 1/2 to 2^31 cancels.
 * Increments below 2^30 only (fundamentals under 11,025 Hz, at least four
 * samples a cycle, so the corrections of neighbouring steps never overlap);
 * above JIM_BLEP4_MAX_INCREMENT use jim_blep_saw.
 */
static inline q31 jim_blep4_saw(jim_phase phase, uint32_t increment, jim_blep_norm norm)
{
    uint32_t naive = phase ^ 0x80000000u;
    if (__builtin_expect((uint32_t)(phase + 2u * increment) - 1u < 4u * increment - 1u, 0)) {
        naive += (uint32_t)jim_blep4_residual(phase, norm);
    }
    return (q31)naive;
}

#define JIM_BLEP4_MAX_INCREMENT (1u << 30)

#endif
