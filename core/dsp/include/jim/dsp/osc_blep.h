/*
 * Band-limited sawtooth by polyBLEP (and a triangle by polyBLAMP, below).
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
 * Band-limited triangle by polyBLAMP: the naive triangle's corners (where its slope turns) alias as a saw's step
 * does. polyBLAMP adds, within one sample of a corner, the integral of the polyBLEP correction: for a slope change of
 * c per sample, c (1 - |x|)^3 / 6, the same either side. The triangle's slope is +-4 a cycle, so each corner turns it
 * by 8 a cycle, 8 increment / 2^32 a sample: in Q31, increment * 2/3 * (1 - |x|)^3.
 */
static inline q31 jim_blamp_corner(int32_t d, uint32_t increment, jim_blep_norm norm)
{
    const int32_t sign = d >> 31;
    const uint32_t distance = ((uint32_t)d ^ (uint32_t)sign) - (uint32_t)sign;
    if (distance >= increment) {
        return 0;
    }
    int32_t y = (int32_t)((((increment - distance) >> norm.shift) * (uint32_t)norm.recip) >> 15); /* 1 - |x|, Q15 */
    y = y > Q15_MAX ? Q15_MAX : y;
    const uint32_t y3 = (uint32_t)((((y * y) >> 15) * y) >> 15);
    return (q31)((((increment >> 15) * y3) / 3u) * 2u); /* at most 2^31 * 2/3 */
}

/* One band-limited triangle sample, in phase with jim_sine_at: 0 at phase 0, +1 at a quarter, -1 at three quarters. */
static inline q31 jim_blamp_tri(jim_phase phase, uint32_t increment, jim_blep_norm norm)
{
    const int32_t d = (int32_t)(phase - 0x40000000u); /* from the peak */
    const int32_t sign = d >> 31;
    uint32_t distance = ((uint32_t)d ^ (uint32_t)sign) - (uint32_t)sign;
    distance = distance > 0x7FFFFFFFu ? 0x7FFFFFFFu : distance;
    q31 tri = (q31)(0x7FFFFFFFu - 2u * distance);
    tri -= jim_blamp_corner(d, increment, norm);                                 /* the peak rounded down */
    tri += jim_blamp_corner((int32_t)(phase - 0xC0000000u), increment, norm);    /* the trough rounded up */
    return tri;
}

#endif
