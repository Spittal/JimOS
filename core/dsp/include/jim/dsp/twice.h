/*
 * Distortion at twice the sample rate. A clipper or a fold makes harmonics without end; what passes 22 kHz comes back
 * down as tones that belong to no note. At 88.2 kHz there is an octave more room, and the half of it nobody hears is
 * filtered off on the way back:
 *
 *     q31 two[2 * TICK];
 *     jim_twice_up(&s->twice, in, two, frames);        a quarter of full scale: room for its jumps
 *     for (uint32_t i = 0; i < 2 * frames; i++) { two[i] = shape(two[i]); }
 *     jim_twice_down(&s->twice, two, out, frames);     comes out at half
 *
 * What comes out is at half scale: a clipped wave with its top harmonics gone overshoots where it was clipped, and
 * saturating that would alias again. Bring it up after the level control.
 *
 * Flat within 0.02 dB to 20 kHz. Its phase isn't: the sound comes out 1.8 samples late, more near the top. To
 * mix the untouched sound with it, take that from jim_twice_dry(), which bends the phase the same way: exactly what up
 * and down with nothing between them give.
 *
 * Each way is a half-band filter of two all-pass chains (four products a sample). One jim_twice a channel, zeroed.
 */
#ifndef JIM_DSP_TWICE_H
#define JIM_DSP_TWICE_H

#include "jim/dsp/osc_sine.h"

typedef struct jim_twice {
    q31 up[2][3], down[2][3], dry[3]; /* each chain's last input, middle and output */
} jim_twice;

/* `frames` samples to twice as many, at a quarter of full scale. */
void jim_twice_up(jim_twice *t, const q31 *restrict in, q31 *restrict two, uint32_t frames);

/* Twice `frames` samples at a quarter of full scale back to `frames`, at half. */
void jim_twice_down(jim_twice *t, const q31 *restrict two, q31 *restrict out, uint32_t frames);

/* What jim_twice_up() was given, late as the sound through both is: from its output, before it is shaped. */
void jim_twice_dry(jim_twice *t, const q31 *restrict two, q31 *restrict out, uint32_t frames);

/* A shape for between them, at their scale: a sine wave's folds. The output turns back at the top instead of clipping
 * there, `folds` / Q31_MAX x 4 times over for a wave at full scale, and once more on each side of nought. */
JIM_INLINE q31 jim_fold(q31 x, q31 folds)
{
    return jim_sine_at((uint32_t)q31_mul_q31(x, folds) << 4) >> 2;
}

#endif
