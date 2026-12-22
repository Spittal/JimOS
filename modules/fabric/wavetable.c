/*
 * Fabric's wavetables: each frame a jim/dsp wave, its harmonics' levels from a recipe per table that changes
 * across the eight frames (x = frame / 7):
 *   grid    a saw whose even harmonics fade: saw to square
 *   twist   a saw under a bump that sweeps from the 1st harmonic to the 31st: a vowel opening
 *   zigzag  a saw through a comb whose notches sweep closer: phasing, hard-sync-like
 *   bands   drawbars: a flute (1, 2, 3) to a full organ (1, 2, 3, 4, 5, 6, 8, 10, 12)
 *   braid   a jagged spectrum, two random sets blended: digital
 * jim/dsp/wave.h makes the frame from them.
 */
#include "wavetable.h"

#include "jim/dsp/noise.h"
#include "jim/dsp/osc_sine.h"

int32_t fabric_harmonic(int t, int f, int h)
{
    const int32_t x = f * 4681; /* f / 7, Q15 */
    const int32_t saw = 32767 / h;
    switch (t) {
    case 0: return (h & 1) ? saw : (saw * (32767 - x)) >> 15;
    case 1: { /* a bump 3 harmonics wide, its centre from 1 to 31 (Q4) */
        const int32_t centre = 16 + ((x * 30) >> 15) * 16, d = (h << 4) - centre;
        const int32_t bump = (int32_t)((32767u * 2304u) / (2304u + (uint32_t)(d * d)));
        return (saw >> 1) + (bump >> 1);
    }
    case 2: { /* a comb: notches every 1/s harmonics, s from 0.03 to 0.28 turns a harmonic */
        const uint32_t s = 128849019u + (uint32_t)x * 32768u; /* 0.03 * 2^32 + x * 0.25 * 2^32 / 2^15 */
        const int32_t c = jim_sine_q15_at((uint32_t)h * s + 0x40000000u);
        return (saw * (32768 + c)) >> 16;
    }
    case 3: {
        static const uint8_t bars[2][13] = { { 0, 8, 8, 6, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
                                             { 0, 6, 4, 8, 5, 6, 3, 0, 6, 0, 3, 0, 4 } };
        if (h > 12) {
            return 0;
        }
        return (bars[0][h] * (32767 - x) + bars[1][h] * x) >> 3; /* each bar an eighth */
    }
    default: {
        const int32_t a = (int32_t)(jim_hash((uint32_t)h * 131u) & 0x7FFF), b = (int32_t)(jim_hash((uint32_t)h * 977u + 7u) & 0x7FFF);
        return ((a + (((b - a) * x) >> 15)) * 3) / (3 + h);
    }
    }
}

void fabric_build(int16_t *waves, int32_t *work)
{
    q15 *const harmonic = (q15 *)(void *)(work + JIM_WAVE_WORK);
    for (int t = 0; t < FABRIC_TABLES; t++) {
        for (int f = 0; f < FABRIC_FRAMES; f++) {
            for (int h = 1; h <= JIM_WAVE_HARMONICS; h++) {
                harmonic[h - 1] = (q15)fabric_harmonic(t, f, h);
            }
            jim_wave_build(waves + (t * FABRIC_FRAMES + f) * JIM_WAVE_LENGTH, harmonic, work);
        }
    }
}
