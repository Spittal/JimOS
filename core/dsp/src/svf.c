#include "jim/dsp/ladder.h"
#include "jim/dsp/svf.h"

#include "tables.h"

/* 1.96 * 2^28 / 2^15, so k falls from 2.0 to 0.04 over the resonance range. */
#define DAMPING_PER_STEP 16056

q31 jim_svf_damping(q15 resonance)
{
    int32_t r = resonance < 0 ? 0 : resonance;
    return (q31)((2 << 28) - r * DAMPING_PER_STEP);
}

/* tan(pi f / 44100) for a pitch, Q28. */
static q31 warped(int32_t pitch)
{
    pitch = pitch < 0 ? 0 : pitch > JIM_SVF_PITCH_MAX ? JIM_SVF_PITCH_MAX : pitch;
    int32_t index = pitch >> 8;
    int32_t fraction = pitch & 0xFF;
    q31 g0 = jim_svf_g_table[index];
    q31 g1 = jim_svf_g_table[index + 1];
    return g0 + ((g1 - g0) >> 8) * fraction;
}

/* 1 / d, Q31, for d in Q25 from 1 to under 8. A Newton step after the division: its 12 bits are too few for a low
 * cutoff (E474). */
static q31 one_over(q31 d)
{
    const q31 a = (q31)(u32_div_u15(0x7FFFFFFFu, (uint32_t)(d >> 13)) << 12);
    return q31_add_sat(a, q31_mul_q31(a, ((1 << 25) - q31_mul_q31(d, a)) * 64));
}

jim_svf_coefs jim_svf_design(int32_t pitch, q31 damping)
{
    const q31 g = warped(pitch);
    /* 1 + g (g + k): Q28 x Q28 through q31_mul_q31 is Q25. */
    jim_svf_coefs c;
    c.a1 = one_over((1 << 25) + q31_mul_q31(g, g + damping));
    c.a2 = (q31)((uint32_t)q31_mul_q31(g, c.a1) << 3);  /* Q28 -> Q31 */
    c.a3 = (q31)((uint32_t)q31_mul_q31(g, c.a2) << 3);
    return c;
}

jim_ladder_coefs jim_ladder_design(int32_t pitch, q31 k)
{
    const q31 rest = one_over((1 << 25) + (warped(pitch) >> 3)); /* 1 / (1 + g) */
    const q31 g = Q31_MAX - rest, g2 = q31_mul_q31(g, g);
    const q31 loop = one_over((1 << 25) + (q31_mul_q31(k, q31_mul_q31(g2, g2)) >> 3)); /* 1 / (1 + k g^4) */
    jim_ladder_coefs c;
    c.g = g;
    /* an eighth, for the sums' room (the step's shift by 3), and the 2/3 that makes the clip's slope 1 */
    c.in = q31_mul_q31(loop, 178956971);
    /* k the same, twice over: the stages are at half scale. Q28 to Q31 is the eighth. And the step's share. */
    c.back = q31_mul_q31(q31_mul_q31(q31_mul_q31(k, loop), 1431655765), rest) * 2;
    return c;
}
