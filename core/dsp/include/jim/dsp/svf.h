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
 *
 * One step, two spellings: reach for these instead of writing the recurrence
 * out in a module.
 *   jim_svf_step     the equations above as written: a1, a2, a3, four
 *                    products. jim_svf_lowpass is its low-pass output.
 *   jim_svf_step_g   the low-pass sum taken as g v1 (a2 ic1 + a3 v3 = g v1,
 *                    since a2 = g a1 and a3 = g a2): three products, for a
 *                    module that has g itself. Equal in exact arithmetic,
 *                    not bit for bit (the rounding falls elsewhere), so
 *                    changing a module from one to the other changes its
 *                    output's last bits.
 * Both are exactly specified sequences of fixed.h operations;
 * tests/test_svf.c checks them against 64-bit references. Keep the filter
 * and its coefficients in locals around a loop (copy in, run, copy back, as
 * modules/gears does): through a pointer every store to the output might
 * change them, and they would be reloaded each sample. Both are JIM_INLINE:
 * inlined early they compile to the code of the recurrence written out in
 * the loop; left to the compiler's later inlining, the drum's voice loops
 * cost 1 to 2 cycles a sample more (the drum synth's benchmark then, simulator; now `jimos module bench drumsynth`).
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

/* One step's outputs: v1 and v2. (The high-pass is in - k band - low.) */
typedef struct jim_svf_out {
    q31 band, low;
} jim_svf_out;

/*
 * One sample through the filter; every sum saturates:
 *     v3  = in - ic2
 *     v1  = a1 ic1 + a2 v3
 *     v2  = ic2 + (a2 ic1 + a3 v3)
 *     ic1 = (v1 + v1) - ic1,  ic2 = (v2 + v2) - ic2
 * with q31_mul_q31 products, coefficient first. Returns { v1, v2 }.
 */
JIM_INLINE jim_svf_out jim_svf_step(jim_svf *f, const jim_svf_coefs *c, q31 in)
{
    q31 v3 = q31_sub_sat(in, f->ic2);
    q31 v1 = q31_add_sat(q31_mul_q31(c->a1, f->ic1), q31_mul_q31(c->a2, v3));
    q31 v2 = q31_add_sat(f->ic2, q31_add_sat(q31_mul_q31(c->a2, f->ic1), q31_mul_q31(c->a3, v3)));
    f->ic1 = q31_sub_sat(q31_add_sat(v1, v1), f->ic1);
    f->ic2 = q31_sub_sat(q31_add_sat(v2, v2), f->ic2);
    return (jim_svf_out){ v1, v2 };
}

/* One low-pass sample. */
static inline q31 jim_svf_lowpass(jim_svf *f, const jim_svf_coefs *c, q31 in)
{
    return jim_svf_step(f, c, in).low;
}

/*
 * One sample through the filter, the three-product form; every sum saturates:
 *     v3  = in - ic2
 *     v1  = a1 ic1 + a2 v3
 *     gv  = v1 g_half                  (v1 first)
 *     v2  = ic2 + (gv + gv)
 *     ic1 = (v1 + v1) - ic1,  ic2 = (v2 + v2) - ic2
 * a1 and a2 are jim_svf_coefs's, Q31; g_half is g / 2 in Q31 (g reaches about
 * 1.4). jim_svf_design does not return g: this is for a module with its own
 * coefficients (the EQ's come from its table, modules/eq/gen_coefs.py).
 * Returns { v1, v2 }.
 */
JIM_INLINE jim_svf_out jim_svf_step_g(jim_svf *f, q31 a1, q31 a2, q31 g_half, q31 in)
{
    q31 v3 = q31_sub_sat(in, f->ic2);
    q31 v1 = q31_add_sat(q31_mul_q31(a1, f->ic1), q31_mul_q31(a2, v3));
    q31 gv = q31_mul_q31(v1, g_half);
    q31 v2 = q31_add_sat(f->ic2, q31_add_sat(gv, gv));
    f->ic1 = q31_sub_sat(q31_add_sat(v1, v1), f->ic1);
    f->ic2 = q31_sub_sat(q31_add_sat(v2, v2), f->ic2);
    return (jim_svf_out){ v1, v2 };
}

#endif
