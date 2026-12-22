#include "jim/dsp/wave.h"

#include "jim/dsp/fft.h"

/* One limit's cycle, 2^bits samples, by an inverse transform of half as many points: its even samples come out real and
 * its odd ones imaginary, so harmonic h goes in as its sine for the even plus i times the same, half a step on, for the
 * odd. `up`: the levels' shift, so that all of them together don't overflow. */
static void cycle_of(jim_complex *x, unsigned bits, const q15 *harmonic, uint32_t harmonics, unsigned up)
{
    const uint32_t points = 1u << (bits - 1u);
    for (uint32_t i = 0; i < points; i++) {
        x[i] = (jim_complex){ 0, 0 };
    }
    for (uint32_t h = 1; h <= harmonics; h++) {
        const q31 half = (q31)((uint32_t)harmonic[h - 1u] << up);
        const jim_complex w = jim_fft_twiddle(h, bits);
        const q31 c = q31_mul_q31(half, w.re), s = -q31_mul_q31(half, w.im);
        x[h] = (jim_complex){ c, s - half };
        x[points - h] = (jim_complex){ -c, s + half };
    }
    jim_ifft(x, bits - 1u);
}

void jim_wave_build(int16_t *restrict wave, const q15 *restrict harmonic, int32_t *restrict work)
{
    jim_complex *const x = (jim_complex *)(void *)work;
    uint32_t sum = 1;
    for (uint32_t h = 0; h < JIM_WAVE_HARMONICS; h++) {
        sum += (uint32_t)(harmonic[h] < 0 ? -harmonic[h] : harmonic[h]); /* at most 2^23 */
    }
    const unsigned up = 28u - u32_top_bit(sum);
    int shift = 0;
    q31 gain = 0;
    for (unsigned l = 0; l < JIM_WAVE_LIMITS; l++) {
        const unsigned bits = jim_wave_bits(l);
        const uint32_t length = 1u << bits;
        cycle_of(x, bits, harmonic, (uint32_t)JIM_WAVE_HARMONICS >> l, up);
        if (l == 0) { /* the whole wave's peak to 90 % of full scale, and the others by as much */
            uint32_t peak = 1u << 14;
            for (uint32_t i = 0; i < length; i++) {
                const uint32_t a = (uint32_t)q31_abs_sat(work[i]);
                peak = a > peak ? a : peak;
            }
            shift = 29 - u32_top_bit(peak);
            gain = (q31)((29491u << 15) / ((peak << shift) >> 16)) << 8;
        }
        int16_t *const out = wave + (jim_wave_cycle(wave, l) - wave);
        for (uint32_t i = 0; i < length; i++) {
            out[i] = q31_to_q15(q31_shl_sat(q31_mul_q31(q31_shl_sat(work[i], shift), gain), 8));
        }
        out[length] = out[0];
    }
}
