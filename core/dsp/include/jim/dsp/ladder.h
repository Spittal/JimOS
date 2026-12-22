/*
 * The ladder: four one-pole low-passes in a row, 24 dB an octave, the last one's output taken from the input. The more
 * of it (k), the taller the peak at the cutoff and the thinner the low end, 1 / (1 + k); from k = 4 it sings by itself.
 *
 * The loop is solved within the sample (trapezoidal stages, as svf.h's), so the peak is at the cutoff and as tall at
 * 10 kHz as at 100 Hz: with the feedback a sample late it is a quarter flat and 20 dB short up there. What goes into
 * the stages passes q31_soft_clip: a loud note is warmed, and the loop can't run away.
 *
 *     a tick    v->coefs = jim_ladder_design(pitch, k);          a division or two
 *     a sample  y = jim_ladder_step(&ladder, &coefs, x);         comes out at half scale
 */
#ifndef JIM_DSP_LADDER_H
#define JIM_DSP_LADDER_H

#include "jim/dsp/fixed.h"

typedef struct jim_ladder {
    q31 s[4]; /* the stages' states, at half scale */
} jim_ladder;

typedef struct jim_ladder_coefs {
    q31 g; /* a stage's share of its input; the rest, of its state */
    q31 in, back;
} jim_ladder_coefs;

#define JIM_LADDER_K_MAX 1207959552 /* 4.5, Q28 */

/* For a cutoff pitch in 1/256 semitone (clamped to 0 .. JIM_SVF_PITCH_MAX) and k, Q28, 0 to JIM_LADDER_K_MAX. */
jim_ladder_coefs jim_ladder_design(int32_t pitch, q31 k);

JIM_INLINE q31 jim_ladder_step(jim_ladder *f, const jim_ladder_coefs *c, q31 x)
{
    /* what the last stage would give for no input (over 1 - g, which `back` has): the states' part of the loop */
    q31 y = f->s[0];
    for (unsigned i = 1; i < 4; i++) {
        y = q31_add_sat(q31_mul_q31(y, c->g), f->s[i]);
    }
    y = q31_soft_clip(q31_shl_sat(q31_sub_sat(q31_mul_q31(x, c->in), q31_mul_q31(y, c->back)), 3)) >> 1;
    for (unsigned i = 0; i < 4; i++) {
        const q31 step = q31_mul_q31(q31_sub_sat(y, f->s[i]), c->g);
        y = q31_add_sat(f->s[i], step);
        f->s[i] = q31_add_sat(y, step);
    }
    return y;
}

#endif
