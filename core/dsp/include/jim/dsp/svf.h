/*
 * State-variable filter, the trapezoidal (zero-delay feedback) form after
 * Andrew Simper's "SVF linear trap optimised 2" derivation:
 *     g = tan(pi * fc / fs),  k = 1 / Q
 *     a1 = 1 / (1 + g (g + k)),  a2 = g a1,  a3 = g a2
 *     v3 = v0 - ic2
 *     v1 = a1 ic1 + a2 v3          (band-pass)
 *     v2 = ic2 + a2 ic1 + a3 v3    (low-pass)
 *     ic1 = 2 v1 - ic1,  ic2 = 2 v2 - ic2
 * It stays stable and in tune right up to its cutoff limit, unlike the
 * classic Chamberlin form, so it needs no oversampling.
 *
 * Fixed point: signals and state Q31; a1..a3 lie in [0, 1) and are Q31; g
 * comes from a table at semitone steps (Q28, g up to about 1.4). The design
 * step costs one 32-bit division and is meant to run at control rate.
 * State updates saturate, so a filter driven hard at high resonance clips
 * rather than wraps.
 */
#ifndef JIM_DSP_SVF_H
#define JIM_DSP_SVF_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

typedef struct jim_svf_coefs {
    q31 a1, a2, a3;
} jim_svf_coefs;

typedef struct jim_svf {
    q31 ic1, ic2;
} jim_svf;

/* Pitch in 1/256 semitone: MIDI note 69 (440 Hz) is 69 * 256. */
#define JIM_SVF_PITCH_MAX (128 * 256 - 1) /* about 13 kHz */

/* Damping k = 1/Q in Q28, from resonance 0 (k = 2, no peak) to Q15_MAX (k = 0.04). */
q31 jim_svf_damping(q15 resonance);

/* Coefficients for a cutoff pitch (clamped to 0..JIM_SVF_PITCH_MAX) and damping. */
jim_svf_coefs jim_svf_design(int32_t pitch, q31 damping);

/* One low-pass sample. */
static inline q31 jim_svf_lowpass(jim_svf *f, const jim_svf_coefs *c, q31 in)
{
    q31 v3 = q31_sub_sat(in, f->ic2);
    q31 v1 = q31_add_sat(q31_mul_q31(c->a1, f->ic1), q31_mul_q31(c->a2, v3));
    q31 v2 = q31_add_sat(f->ic2, q31_add_sat(q31_mul_q31(c->a2, f->ic1), q31_mul_q31(c->a3, v3)));
    f->ic1 = q31_sub_sat(q31_add_sat(v1, v1), f->ic1);
    f->ic2 = q31_sub_sat(q31_add_sat(v2, v2), f->ic2);
    return v2;
}

#endif
