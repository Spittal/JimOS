#include "jim/dsp/math.h"

#include "tables.h"

uint32_t jim_exp2(int32_t x)
{
    if (x < 0) {
        return 0;
    }
    if (x >= 32 << 16) {
        return UINT32_MAX;
    }
    /* a table's step of 1/32 octave, and e^r - 1 = r + r^2 / 2 for the rest, r under 0.022 */
    const q31 step = jim_exp2_table[(x >> 11) & 31], r = (x & 2047) * 22713; /* Q30, 1..2; ln 2 in Q15, r in Q31 */
    const uint32_t v = (uint32_t)(step + q31_mul_q31(step, r + (q31_mul_q31(r, r) >> 1))), octave = (uint32_t)x >> 16;
    return octave > 30u ? v << 1 : v >> (30u - octave);
}

int32_t jim_log2(uint32_t x)
{
    if (!x) {
        return 0;
    }
    const uint32_t octave = u32_top_bit(x), f = (x << (31u - octave) << 1) >> 16; /* past the top bit, Q16 */
    const int32_t *t = jim_log2_table + (f >> 11);
    return (int32_t)(octave << 16) + ((t[0] + (((t[1] - t[0]) >> 5) * (int32_t)(f & 2047u) >> 6) + 4096) >> 13);
}
