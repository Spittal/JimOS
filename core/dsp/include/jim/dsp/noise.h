/*
 * Random numbers and noise, for sound: white, pink, held and smooth. The same for the same seed, on every target.
 */
#ifndef JIM_DSP_NOISE_H
#define JIM_DSP_NOISE_H

#include "jim/dsp/fixed.h"

/* The next random number, all 32 bits (use the high ones: the low ones repeat soon). Any seed is as good. As a q31 it is
 * white noise at full scale: q31 x = (q31)jim_random(&s->seed); */
static inline uint32_t jim_random(uint32_t *seed)
{
    return *seed = *seed * 1664525u + 1013904223u;
}

/* A number's own random number (0's is 0): the same each time, with no state to keep. (q15)(jim_hash(n) >> 16) for n = 1, 2,
 * 3... is a sample and hold's values; what is scattered over a picture stays where it is. */
static inline uint32_t jim_hash(uint32_t x)
{
    x *= 0x9E3779B1u;
    x ^= x >> 15;
    x *= 0x85EBCA77u;
    x ^= x >> 13;
    return x;
}

/* Smooth random: from jim_hash(n)'s value to jim_hash(n + 1)'s as `at` goes 0..65535, level at both ends. */
static inline q15 jim_random_smooth(uint32_t n, uint32_t at)
{
    const int32_t a = (int32_t)jim_hash(n) >> 16, b = (int32_t)jim_hash(n + 1u) >> 16, t = (int32_t)(at >> 1);
    const int32_t eased = (((t * t) >> 15) * (3 * 32768 - 2 * t)) >> 15 >> 1; /* 3 t^2 - 2 t^3, Q14 */
    return (q15)(a + ((((b - a) >> 1) * eased) >> 13));
}

/* Pink noise: equal power in every octave, within 0.2 dB from 20 Hz to 17 kHz; about -20 dB (rms). */
typedef struct jim_pink {
    uint32_t seed;
    q31 low[6];
} jim_pink;

static inline q31 jim_pink_step(jim_pink *p)
{
    /* white noise and six one-pole low-passes of it, two octaves apart, weighted to add up to a slope of 3 dB an octave */
    static const q15 weight[6] = { 821, 880, 2470, 3924, 8188, 32767 };
    const q31 white = (q31)jim_random(&p->seed) >> 1;
    q31 sum = q31_mul_q15(white, 114);
    for (unsigned k = 0; k < 6; k++) {
        p->low[k] += (white - p->low[k]) >> (2 * k + 1);
        sum += q31_mul_q15(p->low[k], weight[k]);
    }
    const q31 most = Q31_MAX >> 3;
    return (sum > most ? most : sum < -most ? -most : sum) * 8;
}

#endif
