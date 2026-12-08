/*
 * The fixed-point FFTs (jim/dsp/fft.h) against a 64-bit reference DFT, on the host and in the Blackfin simulator.
 *
 * The reference sums exact 64-bit products of the same Q31 twiddles, each rounded down to Q31 (under one LSB each),
 * then scales by 1/N: within 1 LSB of the true scaled DFT. The bounds below are the FFT's measured worst error with
 * margin; they grow by about one LSB a stage.
 */
#include "jim/dsp/fft.h"
#include "support/test.h"

#ifdef JIM_TEST_HOST
#define MAX_REFERENCE_BITS 10u
#else
#define MAX_REFERENCE_BITS 8u /* the O(N^2) reference is slow in the simulator */
#endif

#define N_MAX 2048u
static jim_complex buffer[N_MAX];
static jim_complex input[N_MAX];
static jim_complex reference[N_MAX];

static uint32_t seed = 12345u;
static q31 random_q31(void) /* xorshift32, within +-1/sqrt(2): complex magnitudes stay under 1 */
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return q31_mul_q31((q31)seed, 0x5A82799A);
}

/* The scaled DFT of `input`, 2^bits points, in 64 bits. */
static void reference_dft(unsigned bits, int inverse)
{
    const uint32_t n = 1u << bits;
    for (uint32_t k = 0; k < n; k++) {
        int64_t re = 0, im = 0;
        for (uint32_t t = 0; t < n; t++) {
            jim_complex w = jim_fft_twiddle((k * t) & (n - 1u), bits);
            if (inverse) {
                w.im = -w.im;
            }
            const jim_complex x = input[t];
            re += ((int64_t)x.re * w.re - (int64_t)x.im * w.im) >> 31;
            im += ((int64_t)x.re * w.im + (int64_t)x.im * w.re) >> 31;
        }
        if (!inverse) {
            re >>= bits;
            im >>= bits;
        }
        reference[k] = (jim_complex){ (q31)re, (q31)im };
    }
}

static int32_t error_against_reference(uint32_t n)
{
    int32_t worst = 0;
    for (uint32_t k = 0; k < n; k++) {
        int32_t dr = buffer[k].re - reference[k].re, di = buffer[k].im - reference[k].im;
        dr = dr < 0 ? -dr : dr;
        di = di < 0 ? -di : di;
        worst = dr > worst ? dr : worst;
        worst = di > worst ? di : worst;
    }
    return worst;
}

static void report(const char *what, unsigned bits, int32_t error)
{
    test_print("     ");
    test_print(what);
    test_print(" bits ");
    test_print_int(bits);
    test_print(": worst error ");
    test_print_int(error);
    test_print(" LSB\n");
}

static void test_twiddles(void)
{
    jim_complex w = jim_fft_twiddle(0, 4);
    CHECK_EQ_I(w.re, Q31_MAX);
    CHECK_EQ_I(w.im, 0);
    w = jim_fft_twiddle(4, 4); /* a quarter turn: -i */
    CHECK_EQ_I(w.re, 0);
    CHECK_EQ_I(w.im, -Q31_MAX);
    w = jim_fft_twiddle(8, 4); /* half: -1 */
    CHECK_EQ_I(w.re, -Q31_MAX);
    CHECK_EQ_I(w.im, 0);
    w = jim_fft_twiddle(12, 4); /* three quarters: +i */
    CHECK_EQ_I(w.re, 0);
    CHECK_EQ_I(w.im, Q31_MAX);
    w = jim_fft_twiddle(1, 3); /* an eighth: (1 - i) / sqrt 2 */
    CHECK(w.re == -w.im && w.re > 0x5A827990 && w.re < 0x5A8279A0);
}

/* Random inputs, every size, against the reference. */
static void test_forward_against_reference(void)
{
    for (unsigned bits = 1; bits <= MAX_REFERENCE_BITS; bits++) {
        const uint32_t n = 1u << bits;
        for (uint32_t i = 0; i < n; i++) {
            input[i] = buffer[i] = (jim_complex){ random_q31(), random_q31() };
        }
        jim_fft(buffer, bits);
        reference_dft(bits, 0);
        int32_t error = error_against_reference(n);
        if (error > (int32_t)(2u * bits + 2u)) {
            report("forward", bits, error);
        }
        CHECK(error <= (int32_t)(2u * bits + 2u));
    }
}

/* The inverse, unscaled, on inputs small enough not to saturate (magnitudes under 1/N). */
static void test_inverse_against_reference(void)
{
    for (unsigned bits = 1; bits <= MAX_REFERENCE_BITS; bits++) {
        const uint32_t n = 1u << bits;
        for (uint32_t i = 0; i < n; i++) {
            input[i] = buffer[i] = (jim_complex){ random_q31() >> bits, random_q31() >> bits };
        }
        jim_ifft(buffer, bits);
        reference_dft(bits, 1);
        int32_t error = error_against_reference(n);
        if (error > (int32_t)(4u * n)) {
            report("inverse", bits, error);
        }
        CHECK(error <= (int32_t)(4u * n)); /* N products each a few LSB off, summed */
    }
}

/* An impulse at 0 transforms to 1/N in every bin, exactly; a full-scale complex exponential on bin 5 to one bin. */
static void test_impulse_and_tone(void)
{
    const unsigned bits = 10;
    const uint32_t n = 1u << bits;
    for (uint32_t i = 0; i < n; i++) {
        buffer[i] = (jim_complex){ i == 0 ? Q31_MAX : 0, 0 };
    }
    jim_fft(buffer, bits);
    for (uint32_t k = 0; k < n; k++) {
        CHECK_EQ_I(buffer[k].re, Q31_MAX >> bits);
        CHECK_EQ_I(buffer[k].im, 0);
    }
    for (uint32_t i = 0; i < n; i++) {
        jim_complex w = jim_fft_twiddle((5u * i) & (n - 1u), bits);
        buffer[i] = (jim_complex){ w.re, -w.im }; /* e^(+2 pi i 5 n / N) */
    }
    jim_fft(buffer, bits);
    for (uint32_t k = 0; k < n; k++) {
        int32_t want = k == 5 ? Q31_MAX : 0;
        int32_t d = buffer[k].re - want;
        CHECK(d <= 64 && d >= -64);
        CHECK(buffer[k].im <= 64 && buffer[k].im >= -64);
    }
}

/*
 * inverse(forward(x)) is x, to about 2.5 N LSB (N = 1024: 2615 LSB, -118 dB): the error is a bias, not noise. Each
 * forward stage floors its halving and q31_mul_q31 is 0-3 LSB below the true product (fixed.h), so every bin is a
 * little low, and the unscaled inverse sums N of them. Fine for analysers; a module that needs better (FFT
 * convolution at mastering quality) wants an unbiased rounding mode first.
 */
static void test_round_trip(void)
{
    for (unsigned bits = 1; bits <= JIM_FFT_COMPLEX_MAX_BITS; bits++) {
        const uint32_t n = 1u << bits;
        for (uint32_t i = 0; i < n; i++) {
            input[i] = buffer[i] = (jim_complex){ random_q31(), random_q31() };
        }
        jim_fft(buffer, bits);
        jim_ifft(buffer, bits);
        for (uint32_t i = 0; i < n; i++) {
            reference[i] = input[i];
        }
        int32_t error = error_against_reference(n);
        if (error > (int32_t)(3u * n + 16u)) {
            report("round trip", bits, error);
        }
        CHECK(error <= (int32_t)(3u * n + 16u));
    }
}

/* The real transform equals the complex transform of the same samples (imaginary parts 0). */
static void test_real_matches_complex(void)
{
    for (unsigned bits = 2; bits <= JIM_FFT_REAL_MAX_BITS; bits++) {
        const uint32_t n = 1u << bits;
        q31 *samples = (q31 *)buffer;
        for (uint32_t i = 0; i < n; i++) {
            samples[i] = random_q31();
        }
        /* input: the same samples as a complex signal, transformed. bits 11 is beyond the complex size: skip it. */
        if (bits > JIM_FFT_COMPLEX_MAX_BITS) {
            jim_fft_real(buffer, bits);
            continue;
        }
        for (uint32_t i = 0; i < n; i++) {
            input[i] = (jim_complex){ samples[i], 0 };
        }
        jim_fft(input, bits);
        jim_fft_real(buffer, bits);
        int32_t worst = 0;
        for (uint32_t k = 1; k < n / 2u; k++) {
            int32_t dr = buffer[k].re - input[k].re, di = buffer[k].im - input[k].im;
            dr = dr < 0 ? -dr : dr;
            di = di < 0 ? -di : di;
            worst = dr > worst ? dr : worst;
            worst = di > worst ? di : worst;
        }
        int32_t dc = buffer[0].re - input[0].re, nyquist = buffer[0].im - input[n / 2u].re;
        dc = dc < 0 ? -dc : dc;
        nyquist = nyquist < 0 ? -nyquist : nyquist;
        worst = dc > worst ? dc : worst;
        worst = nyquist > worst ? nyquist : worst;
        if (worst > (int32_t)(2u * bits + 4u)) {
            report("real vs complex", bits, worst);
        }
        CHECK(worst <= (int32_t)(2u * bits + 4u));
    }
}

/* A full-scale real sine on bin 64 of 1024 reads 0 dB; at -60 dB, -60; Hann-windowed, -6.02 (coherent gain 1/2). */
static void test_levels(void)
{
    const unsigned bits = 10;
    const uint32_t n = 1u << bits;
    q31 *samples = (q31 *)buffer;
    static const struct { q31 amplitude; int32_t want; } cases[] = {
        { Q31_MAX, 0 },
        { 0x0020C49C, -60 * 256 }, /* 10^-3 */
        { 0x000053E3, -100 * 256 }, /* 10^-5 */
    };
    for (unsigned c = 0; c < sizeof cases / sizeof cases[0]; c++) {
        for (uint32_t i = 0; i < n; i++) {
            samples[i] = q31_mul_q31(jim_fft_twiddle((64u * i) & (n - 1u), bits).re, cases[c].amplitude);
        }
        jim_fft_real(buffer, bits);
        int32_t db = jim_fft_db(buffer[64]);
        if (db - cases[c].want > 8 || db - cases[c].want < -8) {
            test_print("     level ");
            test_print_int(db);
            test_print("/256 dB\n");
        }
        CHECK(db - cases[c].want <= 8 && db - cases[c].want >= -8); /* within 0.03 dB */
    }
    for (uint32_t i = 0; i < n; i++) {
        samples[i] = jim_fft_twiddle((64u * i) & (n - 1u), bits).re;
    }
    jim_fft_hann(samples, bits);
    jim_fft_real(buffer, bits);
    int32_t db = jim_fft_db(buffer[64]);
    CHECK(db > -1541 - 8 && db < -1541 + 8); /* -6.02 dB */
    CHECK_EQ_I(jim_fft_db((jim_complex){ 0, 0 }), JIM_FFT_DB_FLOOR);
    CHECK(jim_fft_db((jim_complex){ Q31_MIN, Q31_MIN }) > 0); /* the largest possible bin: about +9 dB */
}


/* E202: src/bfin/fft_pass.S's stages against jim_fft_stage_half_portable and jim_fft_stage_full_portable, bit for bit,
 * on random values at every scale and the extremes (Q31_MIN, Q31_MAX, 0), every stage of every size. On the
 * Mac there is no kernel: nothing to compare. */
#if JIM_DSP_BFIN_FAST_PATHS
static uint32_t raw(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static q31 wild(void)
{
    const uint32_t r = raw();
    switch (r & 7u) {
    case 0: return Q31_MIN;
    case 1: return Q31_MAX;
    case 2: return 0;
    case 3: return (q31)(raw() >> (r >> 27)); /* small */
    default: return (q31)raw();
    }
}

#endif

static void test_pass_kernels(void)
{
#if JIM_DSP_BFIN_FAST_PATHS
    static jim_complex fast[1024], slow[1024];
    unsigned differed = 0;
    for (unsigned bits = 1; bits <= JIM_FFT_COMPLEX_MAX_BITS; bits++) {
        const uint32_t n = 1u << bits;
        for (uint32_t stage = 1; stage <= bits; stage++) {
            for (int full = 0; full < 2; full++) {
                for (uint32_t i = 0; i < n; i++) {
                    fast[i] = slow[i] = (jim_complex){ wild(), wild() };
                }
                if (full) {
                    jim_fft_stage_full_bfin(fast, n, stage);
                    jim_fft_stage_full_portable(slow, n, stage);
                } else {
                    jim_fft_stage_half_bfin(fast, n, stage);
                    jim_fft_stage_half_portable(slow, n, stage);
                }
                for (uint32_t i = 0; i < n; i++) {
                    differed += fast[i].re != slow[i].re || fast[i].im != slow[i].im;
                }
            }
        }
    }
    CHECK_EQ_I(differed, 0);
#else
    CHECK(1);
#endif
}

int main(void)
{
    test_print("test_fft\n");
    RUN(test_twiddles);
    RUN(test_forward_against_reference);
    RUN(test_inverse_against_reference);
    RUN(test_impulse_and_tone);
    RUN(test_round_trip);
    RUN(test_real_matches_complex);
    RUN(test_levels);
    RUN(test_pass_kernels);
    return test_summary();
}
