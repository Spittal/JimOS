/*
 * Powers and logarithms of two, and decibels, for what is set or shown: a control's curve, a filter's or an envelope's
 * rate, a level drawn. Octaves are in Q16 (65536 an octave) everywhere. At control rate, not a sample.
 *
 *     s->increment = jim_exp2(LOW + span * knob);          an exponential control, octaves in, an integer out
 *     s->decay = jim_exp2_q31(-octaves_lost_a_tick);       a factor below 1
 *     s->gain = jim_exp2(jim_db_to_octaves(db) + (28 << 16));   a gain in Q28: its format's bits are octaves too
 *     int32_t db = jim_octaves_to_db(jim_log2(level) - (31 << 16));   a Q31 level in decibels
 */
#ifndef JIM_DSP_MATH_H
#define JIM_DSP_MATH_H

#include "jim/dsp/fixed.h"

/* 2^(x / 65536), rounded down, within 0.0005 % (0.01 cent): 0 for x < 0, UINT32_MAX from 32 octaves. */
uint32_t jim_exp2(int32_t x);

/* log2(x) * 65536, within 0.0002 of an octave (0.001 dB); 0 for x = 0. */
int32_t jim_log2(uint32_t x);

/* 2^(x / 65536) in Q31: Q31_MAX for x >= 0. */
static inline q31 jim_exp2_q31(int32_t x)
{
    return x >= 0 ? Q31_MAX : x < -(31 << 16) ? 0 : (q31)jim_exp2(x + (31 << 16));
}

/* A level's octaves in decibels (6.0206 each) and back, both Q16, to +-5000 octaves. */
static inline int32_t jim_octaves_to_db(int32_t octaves)
{
    return 6 * octaves + q31_mul_q31(octaves, 44236804); /* 0.0205999 */
}
static inline int32_t jim_db_to_octaves(int32_t db)
{
    return q31_mul_q31(db, 356689143); /* 0.1660964 */
}

#endif
