#include "jim/dsp/svf.h"

#include "tables.h"

/* 1.96 * 2^28 / 2^15, so k falls from 2.0 to 0.04 over the resonance range. */
#define DAMPING_PER_STEP 16056

q31 jim_svf_damping(q15 resonance)
{
    int32_t r = resonance < 0 ? 0 : resonance;
    return (q31)((2 << 28) - r * DAMPING_PER_STEP);
}

jim_svf_coefs jim_svf_design(int32_t pitch, q31 damping)
{
    pitch = pitch < 0 ? 0 : pitch > JIM_SVF_PITCH_MAX ? JIM_SVF_PITCH_MAX : pitch;
    int32_t index = pitch >> 8;
    int32_t fraction = pitch & 0xFF;
    q31 g0 = jim_svf_g_table[index];
    q31 g1 = jim_svf_g_table[index + 1];
    q31 g = g0 + ((g1 - g0) >> 8) * fraction; /* Q28 */

    /* 1 + g (g + k): Q28 x Q28 through q31_mul_q31 is Q25. */
    q31 denominator = (1 << 25) + q31_mul_q31(g, g + damping);
    int32_t denominator_q12 = denominator >> 13; /* 4096 to about 24000 */
    jim_svf_coefs c;
    c.a1 = (q31)(u32_div_u15(0x7FFFFFFFu, (uint32_t)denominator_q12) << 12);
    /* A Newton step, a1 += a1 (1 - a1 denominator): 12 bits are too few for a low cutoff's damping, g k (E474). */
    c.a1 = q31_add_sat(c.a1, q31_mul_q31(c.a1, ((1 << 25) - q31_mul_q31(denominator, c.a1)) * 64));
    c.a2 = (q31)((uint32_t)q31_mul_q31(g, c.a1) << 3);  /* Q28 -> Q31 */
    c.a3 = (q31)((uint32_t)q31_mul_q31(g, c.a2) << 3);
    return c;
}
