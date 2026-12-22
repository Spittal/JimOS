/*
 * FM's operator (phase modulation): a sine whose phase another signal moves. Operators written into a buffer and read from
 * it are a stack; added into one, side by side:
 *
 *     jim_op_feedback(&top, feedback, buffer, 0, 0, frames);       a modulator, fed back into itself
 *     jim_op_render(&bottom, buffer, buffer, 0, 0, frames);        a carrier on it
 *
 * An operator's output is its sine times its level, Q30. Read as modulation, a full level moves the phase two cycles
 * (an index of 4 pi). The sidebands are the ideal ones to 60 dB or better (tests/test_fm.c); but unlike the
 * oscillators' harmonics (jim/dsp/osc.h) nothing keeps them under half the sample rate: past it they fold back. The top
 * one that matters is about (index + 2) times the modulator's frequency over the carrier's: lower the index for high notes.
 *
 * Each call is inlined: give `add` and `shift` as constants, and it is a short loop of its own.
 */
#ifndef JIM_DSP_FM_H
#define JIM_DSP_FM_H

#include "jim/dsp/osc_sine.h"

typedef struct jim_op {
    jim_phase phase;
    uint32_t increment;
    q31 level, step;   /* 0 to Q31_MAX, moved by `step` a sample */
    int32_t last[2];   /* its last two outputs, Q15: the feedback */
} jim_op;

#define JIM_OP_MOD_SHIFT 3 /* Q30 to phase: full level two cycles */

/* Sine times level: Q30 (one 16 x 16 multiply, Q31, halved). */
JIM_INLINE int32_t jim_op_scale(q15 sine, q31 level, int shift)
{
    return q15_mul_q31(sine, (q15)(level >> 16)) >> (shift + 1);
}

/* An operator, its phase moved by `mod` (null: not), its output shifted `shift` down and written to `out`, or added to it
 * (`add`). `mod` and `out` may be one buffer. */
JIM_INLINE void jim_op_render(jim_op *o, const int32_t *mod, int32_t *out, int add, int shift, uint32_t frames)
{
    jim_phase p = o->phase;
    q31 level = o->level;
    const q31 step = o->step;
    const uint32_t increment = o->increment;
    for (uint32_t i = 0; i < frames; i++, p += increment) {
        level += step;
        const jim_phase at = mod ? p + ((uint32_t)mod[i] << JIM_OP_MOD_SHIFT) : p;
        const int32_t y = jim_op_scale(jim_sine_q15_at(at), level, shift);
        out[i] = add ? out[i] + y : y;
    }
    o->phase = p;
    o->level = level;
}

/* An operator moved by its own output: the mean of the last two (which keeps the loop from hunting) times `feedback`, a
 * half cycle at Q15_MAX. Toward a saw up to about 0.35, then a hiss. */
JIM_INLINE void jim_op_feedback(jim_op *o, q15 feedback, int32_t *out, int add, int shift, uint32_t frames)
{
    jim_phase p = o->phase;
    q31 level = o->level;
    const q31 step = o->step;
    const uint32_t increment = o->increment;
    int32_t y1 = o->last[0], y2 = o->last[1];
    for (uint32_t i = 0; i < frames; i++, p += increment) {
        level += step;
        const q15 sine = jim_sine_q15_at(p + (uint32_t)q15_mul_q31((q15)((y1 + y2) >> 1), feedback));
        y2 = y1;
        y1 = sine;
        const int32_t y = jim_op_scale(sine, level, shift);
        out[i] = add ? out[i] + y : y;
    }
    o->phase = p;
    o->level = level;
    o->last[0] = y1;
    o->last[1] = y2;
}

#endif
