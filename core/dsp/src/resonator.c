#include "jim/dsp/resonator.h"

jim_resonator_coefs jim_resonator_design(uint32_t increment, q31 loss)
{
    /* sin and cos of u quarter turns, halved: their series, right to 2^-28. The sine table's 2^-14 would be
     * cents at a low pitch, and a decay of its own. */
    static const q31 series[2][7] = {
        { 1686629713, 693598668, 85569306, 5026995, 172272, 3864, 61 }, /* (pi/2)^n / n! / 2, n = 1, 3 .. 13 */
        { 1324675879, 272375560, 22401992, 987048, 27060, 506, 7 },    /* 2, 4 .. 14 */
    };
    const q31 u = increment < 1u << 30 ? (q31)(increment << 1) : Q31_MAX, u2 = q31_mul_q31(u, u);
    q31 sum[2] = { 0, 0 };
    for (unsigned k = 0; k < 2; k++) {
        for (int i = 6; i >= 0; i--) {
            sum[k] = series[k][i] - q31_mul_q31(sum[k], u2);
        }
    }
    const q31 keep = Q31_MAX - loss;
    jim_resonator_coefs c;
    c.s = q31_mul_q31(q31_shl_sat(q31_mul_q31(sum[0], u), 1), keep);
    c.c = q31_mul_q31(q31_shl_sat(0x40000000 - q31_mul_q31(sum[1], u2), 1), keep);
    return c;
}
