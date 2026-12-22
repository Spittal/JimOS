/*
 * How loud a sound is, for a picture that moves with it (docs/drawing.md, style 8): the mean level of a block, followed
 * over about 0.2 s, and that as a loudness from 0 to 256.
 *
 *     jim_level_follow(&s->heard, jim_level_mean(left, right, frames), frames);   at the end of process()
 *     int32_t loud = jim_level_loudness(s->heard);                                in draw()
 */
#ifndef JIM_DSP_LEVEL_H
#define JIM_DSP_LEVEL_H

#include "jim/dsp/math.h"

/* The mean of |left + right| / 2 over 1 to 32767 frames, Q15. */
static inline int32_t jim_level_mean(const q31 *left, const q31 *right, uint32_t frames)
{
    uint32_t sum = 0;
    for (uint32_t n = 0; n < frames; n++) {
        const int32_t mono = (left[n] >> 1) + (right[n] >> 1);
        sum += (uint32_t)((mono < 0 ? -mono : mono) >> 16);
    }
    return (int32_t)u32_div_u15(sum, frames);
}

/* `heard` follows `level` (0..Q15_MAX) with a time constant of about 0.2 s; it is Q15 with 8 bits more, so that small steps
 * aren't lost. At most 1024 frames a call. */
static inline void jim_level_follow(int32_t *heard, int32_t level, uint32_t frames)
{
    *heard += ((((level * 256) - *heard) >> 4) * (int32_t)(frames * 7u)) >> 12; /* 7 / 65536 a frame */
}

/* x on a scale of five octaves, 0 to 256: 0 up to 2^(floor / 256). */
static inline int32_t jim_level_octaves(int32_t x, int32_t floor)
{
    const int32_t at = ((jim_log2((uint32_t)x) >> 8) - floor) * 51 >> 8;
    return at < 0 ? 0 : at > 256 ? 256 : at;
}

/* What was followed, as a loudness: 0 at -54 dB, 256 at -24 dB (loud playing), even in decibels between. */
static inline int32_t jim_level_loudness(int32_t heard)
{
    return jim_level_octaves(heard, 3589); /* log2 Q8 of 65 (Q15), Q8 */
}

/* 0..256 bent to rise slowly, then faster and faster: (2^(octaves x) - 1) / (2^octaves - 1), for 1 to 4 octaves. */
static inline int32_t jim_level_swell(int32_t x, int octaves)
{
    const int32_t most = (1 << octaves) - 1;
    return ((int32_t)jim_exp2((octaves * x + (8 << 8)) << 8) - 256) * ((256 + most / 2) / most) >> 8;
}

#endif
