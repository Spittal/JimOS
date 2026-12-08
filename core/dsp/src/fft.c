/* Fixed-point FFTs: see jim/dsp/fft.h. Radix-2, decimation in time, after a bit-reversal permutation. */
#include "jim/dsp/fft.h"

#include "tables.h"

#define TURN_BITS 11u                  /* the twiddle table's circle: 2048 steps */
#define QUARTER (1u << (TURN_BITS - 2)) /* 512 */

jim_complex jim_fft_twiddle(uint32_t k, unsigned bits)
{
    uint32_t a = (k << (TURN_BITS - bits)) & ((1u << TURN_BITS) - 1u); /* the angle, in 1/2048 of a turn */
    uint32_t r = a & (QUARTER - 1u);
    q31 c, s; /* cos and sin of the angle */
    switch (a >> (TURN_BITS - 2)) {
    case 0: c = jim_fft_cos_table[r]; s = jim_fft_cos_table[QUARTER - r]; break;
    case 1: c = -jim_fft_cos_table[QUARTER - r]; s = jim_fft_cos_table[r]; break;
    case 2: c = -jim_fft_cos_table[r]; s = -jim_fft_cos_table[QUARTER - r]; break;
    default: c = jim_fft_cos_table[QUARTER - r]; s = -jim_fft_cos_table[r]; break;
    }
    return (jim_complex){ c, -s };
}

static void bit_reverse(jim_complex *x, unsigned bits)
{
    const uint32_t n = 1u << bits;
    for (uint32_t i = 0, j = 0; i < n; i++) {
        if (i < j) {
            jim_complex t = x[i];
            x[i] = x[j];
            x[j] = t;
        }
        uint32_t m = n >> 1; /* j counts in bit-reversed order */
        while (m != 0u && (j & m) != 0u) {
            j ^= m;
            m >>= 1;
        }
        j |= m;
    }
}

/* w b / 2: each product halved before the sum, so it can't overflow while |w| <= 1 and |b| <= sqrt 2. */
static inline jim_complex mul_half(jim_complex w, jim_complex b)
{
    return (jim_complex){ (q31_mul_q31(b.re, w.re) >> 1) - (q31_mul_q31(b.im, w.im) >> 1),
                          (q31_mul_q31(b.re, w.im) >> 1) + (q31_mul_q31(b.im, w.re) >> 1) };
}

/* w b, saturated. */
static inline jim_complex mul_full(jim_complex w, jim_complex b)
{
    return (jim_complex){ q31_sub_sat(q31_mul_q31(b.re, w.re), q31_mul_q31(b.im, w.im)),
                          q31_add_sat(q31_mul_q31(b.re, w.im), q31_mul_q31(b.im, w.re)) };
}

/* One stage of the forward transform (E202): for each twiddle w = jim_fft_twiddle(j, stage), j < half, and each
 * group's pair a = x[i], b = x[i + half] (i = j, j + len, ...): a, b = (a +- w b) / 2, every product halved before
 * the sum, the sums saturated. Every stage halves, so the whole transform is scaled by 1/N. The definition of
 * src/bfin/fft_pass.S's jim_fft_stage_half_bfin, which tests/test_fft.c compares with it bit for bit. */
void jim_fft_stage_half_portable(jim_complex *x, uint32_t n, uint32_t stage)
{
    const uint32_t len = 1u << stage, half = len >> 1;
    for (uint32_t j = 0; j < half; j++) {
        const jim_complex w = jim_fft_twiddle(j, stage);
        for (uint32_t i = j; i < n; i += len) {
            const jim_complex a = x[i], t = mul_half(w, x[i + half]);
            x[i] = (jim_complex){ q31_add_sat(a.re >> 1, t.re), q31_add_sat(a.im >> 1, t.im) };
            x[i + half] = (jim_complex){ q31_sub_sat(a.re >> 1, t.re), q31_sub_sat(a.im >> 1, t.im) };
        }
    }
}

/* One stage of the inverse: w the twiddle's conjugate (e^(+2 pi i j / len)), a, b = a +- w b, unscaled, saturated. */
void jim_fft_stage_full_portable(jim_complex *x, uint32_t n, uint32_t stage)
{
    const uint32_t len = 1u << stage, half = len >> 1;
    for (uint32_t j = 0; j < half; j++) {
        const jim_complex fw = jim_fft_twiddle(j, stage);
        const jim_complex w = { fw.re, -fw.im };
        for (uint32_t i = j; i < n; i += len) {
            const jim_complex a = x[i], t = mul_full(w, x[i + half]);
            x[i] = (jim_complex){ q31_add_sat(a.re, t.re), q31_add_sat(a.im, t.im) };
            x[i + half] = (jim_complex){ q31_sub_sat(a.re, t.re), q31_sub_sat(a.im, t.im) };
        }
    }
}

#if JIM_DSP_BFIN_FAST_PATHS
#define STAGE_HALF jim_fft_stage_half_bfin
#define STAGE_FULL jim_fft_stage_full_bfin
#else
#define STAGE_HALF jim_fft_stage_half_portable
#define STAGE_FULL jim_fft_stage_full_portable
#endif

void jim_fft(jim_complex *x, unsigned bits)
{
    bit_reverse(x, bits);
    for (unsigned stage = 1; stage <= bits; stage++) {
        STAGE_HALF(x, 1u << bits, stage);
    }
}

void jim_ifft(jim_complex *x, unsigned bits)
{
    bit_reverse(x, bits);
    for (unsigned stage = 1; stage <= bits; stage++) {
        STAGE_FULL(x, 1u << bits, stage);
    }
}

/*
 * A real transform of N = 2^bits samples through a complex one of M = N/2 points: with Z the transform of the packed
 * pairs (scaled by 1/M), E = (Z[k] + conj Z[M-k]) / 2 is the even samples' transform and O = -i (Z[k] - conj Z[M-k]) / 2
 * the odd ones', and X[k] / N = (E + W^k O) / 2 and X[M-k] / N = conj(E - W^k O) / 2, W = e^(-2 pi i / N).
 */
void jim_fft_real(jim_complex *x, unsigned bits)
{
    const unsigned half_bits = bits - 1u;
    const uint32_t m = 1u << half_bits;
    jim_fft(x, half_bits);
    const jim_complex z = x[0];
    x[0] = (jim_complex){ (z.re >> 1) + (z.im >> 1), (z.re >> 1) - (z.im >> 1) }; /* DC, Nyquist */
    for (uint32_t k = 1; k <= m / 2u; k++) {
        const jim_complex p = x[k], q = x[m - k];
        const jim_complex e = { (p.re >> 1) + (q.re >> 1), (p.im >> 1) - (q.im >> 1) };
        const jim_complex d = { (p.re >> 1) - (q.re >> 1), (p.im >> 1) + (q.im >> 1) }; /* (p - conj q) / 2 */
        const jim_complex o = { d.im, q31_sub_sat(0, d.re) };                           /* -i d */
        const jim_complex g = mul_full(jim_fft_twiddle(k, bits), o);
        x[k] = (jim_complex){ (e.re >> 1) + (g.re >> 1), (e.im >> 1) + (g.im >> 1) };
        if (k != m - k) {
            x[m - k] = (jim_complex){ (e.re >> 1) - (g.re >> 1), (g.im >> 1) - (e.im >> 1) };
        }
    }
}

void jim_fft_hann(q31 *samples, unsigned bits)
{
    const uint32_t n = 1u << bits;
    for (uint32_t i = 0; i < n; i++) {
        /* (1 - cos) / 2; at the middle cos is -1 and the window 1, saturated to Q31_MAX. */
        q31 w = q31_sub_sat(0x40000000, jim_fft_twiddle(i, bits).re >> 1);
        samples[i] = q31_mul_q31(samples[i], w);
    }
}

static unsigned leading_zeros(uint32_t v) /* v != 0 */
{
    unsigned n = 0;
    if (v <= 0x0000FFFFu) { n += 16; v <<= 16; }
    if (v <= 0x00FFFFFFu) { n += 8; v <<= 8; }
    if (v <= 0x0FFFFFFFu) { n += 4; v <<= 4; }
    if (v <= 0x3FFFFFFFu) { n += 2; v <<= 2; }
    if (v <= 0x7FFFFFFFu) { n += 1; }
    return n;
}

int32_t jim_fft_db(jim_complex bin)
{
    uint32_t re = bin.re < 0 ? (uint32_t)0 - (uint32_t)bin.re : (uint32_t)bin.re; /* |Q31_MIN| fits unsigned */
    uint32_t im = bin.im < 0 ? (uint32_t)0 - (uint32_t)bin.im : (uint32_t)bin.im;
    uint32_t m = re | im;
    if (m == 0u) {
        return JIM_FFT_DB_FLOOR;
    }
    /* Normalise so the larger part is in [2^30, 2^31): squaring keeps its precision at any level. */
    int shift = (int)leading_zeros(m) - 1;
    if (shift < 0) { /* a part of exactly 2^31 (Q31_MIN's magnitude) */
        re >>= 1;
        im >>= 1;
        shift = 0; /* and one octave of power is added back below */
    }
    q31 r = (q31)(re << shift), i = (q31)(im << shift);
    uint32_t p = (uint32_t)(q31_mul_q31(r, r) >> 1) + (uint32_t)(q31_mul_q31(i, i) >> 1); /* in [2^28, 2^31) */
    /* log2(|X|^2) = log2(p / 2^31) + 1 - 2 shift (+ 2 if halved above), Q16. */
    unsigned top = 31u - leading_zeros(p); /* 28..30 */
    uint32_t mantissa = p << (31u - top);  /* 1.f in [2^31, 2^32) */
    uint32_t index = (mantissa >> 26) & 31u, fraction = (mantissa >> 10) & 0xFFFFu;
    int32_t frac_log = jim_log2_fraction[index] +
                       (int32_t)(((uint32_t)(jim_log2_fraction[index + 1u] - jim_log2_fraction[index]) * fraction) >> 16);
    int32_t log2_power = (((int32_t)top - 31 + 1 - 2 * shift + (m > 0x7FFFFFFFu ? 2 : 0)) * 65536) + frac_log;
    /* dB re 0.25 = 10 log10(2) (log2 + 2); 10 log10(2) = 12330 / 4096; Q16 -> 1/256 dB. */
    return (((log2_power + 2 * 65536) >> 6) * 12330) >> 14;
}
