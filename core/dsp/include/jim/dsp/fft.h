/*
 * Fast Fourier transforms in fixed point, bit-exact on every platform: for analysers, spectral effects, convolution.
 *
 * Conventions
 *   - Sizes are powers of two given as `bits` (N = 2^bits). Complex transforms: 2..1024 points (bits 1..10). Real
 *     transforms: 4..2048 points (bits 2..11).
 *   - The forward transform is scaled by 1/N, so it can't overflow:  X[k] = (1/N) sum_n x[n] e^(-2 pi i k n / N).
 *     A full-scale real sine centred on bin k gives |X[k]| = 0.5. The inverse is unscaled, so inverse(forward(x))
 *     is x again (to within the rounding below).
 *   - Every product is q31_mul_q31 and every stage halves with an arithmetic shift, so results are exactly the same
 *     on the Mac and the Blackfin. Each stage adds at most a few LSB of error; tests/test_fft.c bounds it against a
 *     64-bit reference DFT.
 *   - Inputs whose complex samples have magnitude at most 1 never saturate. Beyond that the arithmetic saturates
 *     rather than wraps.
 *   - In place, no heap, no floating point. The caller owns the buffers.
 *
 * Cost (bench/bench_fft.c, simulator estimate): see docs/further-reading/experiments, E97.
 */
#ifndef JIM_DSP_FFT_H
#define JIM_DSP_FFT_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

#define JIM_FFT_COMPLEX_MAX_BITS 10u /* 1024 points */
#define JIM_FFT_REAL_MAX_BITS 11u    /* 2048 points */

typedef struct jim_complex {
    q31 re, im;
} jim_complex;

/* e^(-2 pi i k / 2^bits) for 0 <= k < 2^bits, bits <= JIM_FFT_REAL_MAX_BITS: the transforms' twiddle factors. */
jim_complex jim_fft_twiddle(uint32_t k, unsigned bits);

/* Forward complex transform of 2^bits points, in place, scaled by 1/N. */
void jim_fft(jim_complex *x, unsigned bits);

/* Inverse complex transform of 2^bits points, in place, unscaled: x[n] = sum_k X[k] e^(+2 pi i k n / N). */
void jim_ifft(jim_complex *x, unsigned bits);

/*
 * Forward transform of 2^bits real samples, in place, scaled by 1/N. `x` holds the samples packed in pairs
 * (x[n].re = sample 2n, x[n].im = sample 2n+1: a q31 array of 2^bits samples has this layout). On return x[k] is bin k
 * for 1 <= k < N/2; bin 0 (DC) is x[0].re and bin N/2 (Nyquist) is x[0].im, both real.
 */
void jim_fft_real(jim_complex *x, unsigned bits);

/* One stage of the forward (half: each product and sum halved) and of the inverse (full: unscaled, saturated)
 * transform, 2^stage points a group over n points, and their Blackfin kernels (src/bfin/fft_pass.S; E202): here for
 * tests/test_fft.c's bit-for-bit comparison. */
void jim_fft_stage_half_portable(jim_complex *x, uint32_t n, uint32_t stage);
void jim_fft_stage_full_portable(jim_complex *x, uint32_t n, uint32_t stage);
#if JIM_DSP_BFIN_FAST_PATHS
void jim_fft_stage_half_bfin(jim_complex *x, uint32_t n, uint32_t stage);
void jim_fft_stage_full_bfin(jim_complex *x, uint32_t n, uint32_t stage);
#endif

/* Multiply 2^bits real samples by a Hann window, in place (0 at the ends, 1 in the middle; coherent gain 1/2). */
void jim_fft_hann(q31 *samples, unsigned bits);

/*
 * A bin's level in 1/256 dB, relative to a bin of magnitude 0.5 (a full-scale sine, unwindowed): 10 log10(|X|^2 / 0.25).
 * Accurate to about 0.01 dB down to the last bits; a zero bin gives JIM_FFT_DB_FLOOR.
 */
#define JIM_FFT_DB_FLOOR (-200 * 256)
int32_t jim_fft_db(jim_complex bin);

#endif
