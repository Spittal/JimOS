/*
 * Wavetables: one cycle of any sound, given as its harmonics' levels and played at any pitch without aliasing.
 *
 * A wave is that cycle at seven band limits, 256 harmonics down to 4, each half the one before. A note reads the one
 * whose top harmonic is still in what can be heard (jim_wave_limit). Each is kept as long as it needs to be, sixteen
 * samples to its top harmonic (the first eight), so a straight line between two is enough and a high note's cycle is
 * short and stays in the cache:
 *
 *     init     jim_wave_build(wave, harmonic, work);         a wave is JIM_WAVE_LENGTH samples of big memory
 *     a tick   v->limit = jim_wave_limit(increment);
 *     a pass   const int16_t *cycle = jim_wave_cycle(wave, v->limit);  const unsigned bits = jim_wave_bits(v->limit);
 *     a sample x = jim_wave_at(cycle, bits, phase);          Q15
 *
 * Morph between two waves by reading both and crossfading: every harmonic starts at 0, so they add as their levels do.
 */
#ifndef JIM_DSP_WAVE_H
#define JIM_DSP_WAVE_H

#include "jim/dsp/fixed.h"

#define JIM_WAVE_HARMONICS 256
#define JIM_WAVE_LIMITS 7
#define JIM_WAVE_LENGTH 6087 /* samples a wave: its cycles, each with its first sample again at the end */
#define JIM_WAVE_WORK 2048   /* words to build one in */

/* A wave from the levels of its harmonics 1 to 256 (harmonic[0] is the first), only their proportions counting: 90 % of
 * full scale at its peak, the lower limits as loud harmonic for harmonic. Off the audio path. */
void jim_wave_build(int16_t *restrict wave, const q15 *restrict harmonic, int32_t *restrict work);

/* The band limit for the fastest a note's phase moves, 0 (256 harmonics) to 6: its top harmonic is at 13 to 26 kHz. What
 * is over 22 comes back above 18. */
static inline unsigned jim_wave_limit(uint32_t increment)
{
    unsigned limit = 0;
    for (uint32_t top = 2532141580u / JIM_WAVE_HARMONICS; increment > top && limit < JIM_WAVE_LIMITS - 1; top *= 2u) {
        limit++;
    }
    return limit;
}

/* A limit's cycle is 2^bits samples: 2048, 2048, 1024 ... 64. */
static inline unsigned jim_wave_bits(unsigned limit)
{
    return limit ? 12u - limit : 11u;
}

static inline const int16_t *jim_wave_cycle(const int16_t *wave, unsigned limit)
{
    return limit ? wave + 6145u - (4096u >> (limit - 1u)) + limit - 1u : wave;
}

JIM_INLINE int32_t jim_wave_at(const int16_t *cycle, unsigned bits, uint32_t phase)
{
    const int16_t *x = cycle + (phase >> (32u - bits));
    return x[0] + (((x[1] - x[0]) * (int32_t)((phase << bits) >> 17)) >> 15);
}

#endif
