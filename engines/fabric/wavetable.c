/*
 * Fabric's wavetables: each frame summed from sines, its harmonics' levels from a recipe per table that changes
 * across the eight frames (x = frame / 7):
 *   grid    a saw whose even harmonics fade: saw to square
 *   twist   a saw under a bump that sweeps from the 1st harmonic to the 31st: a vowel opening
 *   zigzag  a saw through a comb whose notches sweep closer: phasing, hard-sync-like
 *   bands   drawbars: a flute (1, 2, 3) to a full organ (1, 2, 3, 4, 5, 6, 8, 10, 12)
 *   braid   a jagged spectrum, two random sets blended: digital
 * Each frame at seven band limits (the top 127, 64 ... 2 harmonics), all scaled by the full frame's peak to 90 % of
 * full scale, so a level change sounds the same loud.
 */
#include "wavetable.h"

#include "jim/dsp/osc_sine.h"

const uint8_t fabric_level_top[FABRIC_LEVELS] = { 127, 64, 32, 16, 8, 4, 2 };

static uint32_t hash(uint32_t x)
{
    x *= 0x9E3779B1u;
    x ^= x >> 15;
    x *= 0x85EBCA77u;
    x ^= x >> 13;
    return x;
}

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
        const int32_t a = (int32_t)(hash((uint32_t)h * 131u) & 0x7FFF), b = (int32_t)(hash((uint32_t)h * 977u + 7u) & 0x7FFF);
        return ((a + (((b - a) * x) >> 15)) * 3) / (3 + h);
    }
    }
}

void fabric_build(int16_t *tables, int32_t *work)
{
    for (int t = 0; t < FABRIC_TABLES; t++) {
        for (int f = 0; f < FABRIC_FRAMES; f++) {
            int32_t *top = work; /* level 0's sums; snapshots for the lower levels after */
            for (int i = 0; i < FABRIC_LENGTH; i++) {
                top[i] = 0;
            }
            for (int h = 1; h <= FABRIC_HARMONICS; h++) {
                const int32_t a = fabric_harmonic(t, f, h);
                if (a) {
                    for (int i = 0; i < FABRIC_LENGTH; i++) {
                        /* sin(2 pi h i / 256): the table's 512 points a turn */
                        top[i] += (a * jim_sine_table[(h * i * 2) & 511]) >> 15;
                    }
                }
                for (int l = 1; l < FABRIC_LEVELS; l++) { /* a level's band limit reached: keep its sums */
                    if (h == fabric_level_top[l]) {
                        int32_t *keep = work + l * FABRIC_LENGTH;
                        for (int i = 0; i < FABRIC_LENGTH; i++) {
                            keep[i] = top[i];
                        }
                    }
                }
            }
            int32_t peak = 1;
            for (int i = 0; i < FABRIC_LENGTH; i++) {
                const int32_t v = top[i] < 0 ? -top[i] : top[i];
                peak = v > peak ? v : peak;
            }
            /* 90 % of full scale over the full frame's peak, Q15; a sum is at most about 1.5 peaks (a level with fewer
             * harmonics can ring past the full one's), so a sum times it stays in 32 bits */
            peak = peak < 64 ? 64 : peak;
            const int32_t scale = (int32_t)((29491u << 15) / (uint32_t)peak);
            for (int l = 0; l < FABRIC_LEVELS; l++) {
                const int32_t *sums = work + l * FABRIC_LENGTH;
                int16_t *out = tables + (((t * FABRIC_FRAMES + f) * FABRIC_LEVELS + l) * FABRIC_LENGTH);
                for (int i = 0; i < FABRIC_LENGTH; i++) {
                    int32_t v = (sums[i] * scale) >> 15;
                    v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
                    out[i] = (int16_t)v;
                }
            }
        }
    }
}
