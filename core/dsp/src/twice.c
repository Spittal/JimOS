#include "jim/dsp/twice.h"

/* The half-band's all-pass coefficients, Q31: an elliptic low-pass at a quarter of the high rate, split in two chains. */
#define A1 171511844
#define A2 1171138048
#define B1 609518877
#define B2 1791885893

/* Two first-order all-pass sections, y = x1 + c (x - y1): a section's last output is the next one's last input. */
JIM_INLINE q31 chain(q31 s[3], q31 x, q31 c1, q31 c2)
{
    const q31 middle = q31_add_sat(s[0], q31_mul_q31(q31_sub_sat(x, s[1]), c1));
    const q31 y = q31_add_sat(s[1], q31_mul_q31(q31_sub_sat(middle, s[2]), c2));
    s[0] = x;
    s[1] = middle;
    s[2] = y;
    return y;
}

/* What a pass does with the samples: the signal is a quarter of full scale inside, so a clipped wave's jumps fit in a
 * chain's differences. */
enum { SCALE_DOWN, FIRST, SECOND, ALONE };

/* One chain over every `in_by`-th sample: a pass each, so its values stay in registers. */
JIM_INLINE void run(q31 state[3], const q31 *restrict in, uint32_t in_by, q31 *restrict out, uint32_t out_by,
                    uint32_t frames, int pass, q31 c1, q31 c2)
{
    q31 s[3] = { state[0], state[1], state[2] };
    for (uint32_t i = 0; i < frames; i++) {
        q31 y = chain(s, pass == SCALE_DOWN ? *in >> 2 : *in, c1, c2);
        if (pass == SECOND || pass == ALONE) { /* the two chains' sum, or one alone twice: half scale */
            y = q31_add_sat(y, pass == SECOND ? *out : y);
        }
        *out = y;
        in += in_by;
        out += out_by;
    }
    state[0] = s[0];
    state[1] = s[1];
    state[2] = s[2];
}

void jim_twice_up(jim_twice *t, const q31 *restrict in, q31 *restrict two, uint32_t frames)
{
    run(t->up[0], in, 1, two, 2, frames, SCALE_DOWN, A1, A2);
    run(t->up[1], in, 1, two + 1, 2, frames, SCALE_DOWN, B1, B2);
}

void jim_twice_down(jim_twice *t, const q31 *restrict two, q31 *restrict out, uint32_t frames)
{
    run(t->down[0], two + 1, 2, out, 1, frames, FIRST, A1, A2);
    run(t->down[1], two, 2, out, 1, frames, SECOND, B1, B2);
}

void jim_twice_dry(jim_twice *t, const q31 *restrict two, q31 *restrict out, uint32_t frames)
{
    run(t->dry, two, 2, out, 1, frames, ALONE, B1, B2);
}
