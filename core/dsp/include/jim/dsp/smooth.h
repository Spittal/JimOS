/*
 * Getting from one value to another: glides for controls, the one-pole low-pass, the DC blocker.
 *
 * Values and their differences fit in 32 bits (both of one sign, or under half scale).
 */
#ifndef JIM_DSP_SMOOTH_H
#define JIM_DSP_SMOOTH_H

#include "jim/dsp/fixed.h"

/* A step towards `target`, 1 / 2^shift of the way: called at an even rate, a control glides with a time constant of about
 * 2^shift calls. It lands exactly, so `value == target` says it is done. */
JIM_INLINE int32_t jim_glide(int32_t value, int32_t target, int shift)
{
    const int32_t left = target - value, step = left >> shift, least = left < 1 ? left : 1;
    return value + (step > least ? step : least); /* the shift rounds down: rising, at least 1 */
}

/* The same, at most `most` a step: a delay's length, so its pitch bends only so far. */
JIM_INLINE int32_t jim_glide_within(int32_t value, int32_t target, int shift, int32_t most)
{
    const int32_t step = jim_glide(value, target, shift) - value;
    return value + (step > most ? most : step < -most ? -most : step);
}

/* In a straight line, `step` a call: a gain that has to arrive. */
JIM_INLINE int32_t jim_ramp(int32_t value, int32_t target, int32_t step)
{
    return target > value + step ? value + step : target < value - step ? value - step : target;
}

/* A one-pole low-pass, 6 dB an octave: its next output from its last (y) and the input (x). `a` is 1 - e^(-2 pi f / 44100),
 * Q31. The input less this is the high-pass. */
JIM_INLINE q31 jim_lowpass(q31 y, q31 x, q31 a)
{
    return q31_add_sat(y, q31_mul_q31(q31_sub_sat(x, y), a));
}

/* The DC blocker: a one-pole high-pass at 7019 / 2^shift Hz (9: 14 Hz, 10: 7 Hz), for what a clipper or a fold leaves
 * lopsided. A step for a loop, or a block in place. */
typedef struct jim_dc {
    q31 in, out; /* the last */
} jim_dc;

JIM_INLINE q31 jim_dc_step(jim_dc *d, q31 x, int shift)
{
    d->out = q31_add_sat(q31_sub_sat(x, d->in), d->out - (d->out >> shift));
    d->in = x;
    return d->out;
}

static inline void jim_dc_block(jim_dc *d, q31 *buffer, uint32_t frames, int shift)
{
    jim_dc now = *d;
    for (uint32_t n = 0; n < frames; n++) {
        buffer[n] = jim_dc_step(&now, buffer[n], shift);
    }
    *d = now;
}

#endif
