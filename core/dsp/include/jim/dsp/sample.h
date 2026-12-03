/*
 * A sample reader (the Sampler lane, ADR 0009): a head moving through 16-bit mono audio at any speed, forwards or
 * backwards, its output linearly interpolated, times a gain ramp, added into a Q31 mix. One copy for every engine that
 * plays recordings (the sampler, the drum sampler), so the audio path's L1 holds it once.
 *
 * The head's position is index + fraction / 2^32 frames, its step per output frame step_whole + step_fraction / 2^32
 * (negative steps have a negative step_whole and a fraction counting up from it: -1.25 is -2 + 0.75). No 64-bit
 * arithmetic: the fraction's carry goes into the index.
 *
 * Exact semantics of one output frame, at index i and fraction f (tests/test_sample.c checks them against a 64-bit
 * reference, on the host and in the Blackfin simulator):
 *     x   = data[i] + floor((data[i+1] - data[i]) * (f >> 17) / 2^15)     an int16: between the two samples
 *     g   = gain >> 16                                                     Q15
 *     mix = q31_add_sat(mix, q15_mul_q31(x, g))
 *     gain += gain_step; (index, fraction) += (step_whole, step_fraction)
 * A frame is made only while the head is inside its limit: forwards (step_whole >= 0) while index < limit, backwards
 * while index >= limit. The caller keeps data[index + 1] readable for every frame made (a guard sample after the end).
 * The interpolation uses 15 bits of the fraction; the output has the source's 16 bits. The gain ramp must not
 * overflow over the frames asked for (the caller ramps between two levels in range).
 */
#ifndef JIM_DSP_SAMPLE_H
#define JIM_DSP_SAMPLE_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

typedef struct jim_sample_head {
    int32_t index;          /* whole frames */
    uint32_t fraction;      /* Q32 */
    int32_t step_whole;     /* per output frame; negative: backwards */
    uint32_t step_fraction; /* Q32, added to `fraction` */
    q31 gain;               /* now; its top 16 bits scale the sample */
    q31 gain_step;          /* added per frame */
} jim_sample_head;

/* Up to `frames` frames into `mix` (added); returns how many were made: fewer once the head reached `limit`. */
uint32_t jim_sample_mix(jim_sample_head *head, const int16_t *data, int32_t limit, q31 *mix, uint32_t frames);

/* The step for a pitch of `cents` (hundredths of a semitone, -4800..+4800: four octaves either way), forwards:
 * 2^(cents / 1200) as step_whole + step_fraction / 2^32, within 2^-14 of it (0 cents: exactly 1; whole octaves: exactly
 * a power of two). Flip it with jim_sample_backwards. */
void jim_sample_step(jim_sample_head *head, int32_t cents);

/* The same speed, the other way: step becomes -step, exactly. */
void jim_sample_backwards(jim_sample_head *head);

#endif
