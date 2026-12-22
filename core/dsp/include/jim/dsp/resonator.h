/*
 * A resonator: one mode of something struck, a sine that dies away by itself. A bar, a bell, a skin or a glass is a few of
 * them at its own ratios; feed them the same knock.
 *
 * It is a point turned round and drawn in a little each sample (two states, four products), so its pitch and its decay
 * are exact and don't move each other, and both may change while it rings without a click.
 *
 *     a note    c = jim_resonator_design(increment, loss);
 *     a sample  y = jim_resonator_step(&mode, &c, knock);     a single sample of `knock` rings from that level
 *
 * It dies to the arithmetic's last bits, a faint tone at -96 dB (a 20 s decay) to -120 dB: stop a voice that has faded.
 * A steady sound at its pitch builds up to 1 / (2 loss) of itself: scale what isn't a knock.
 */
#ifndef JIM_DSP_RESONATOR_H
#define JIM_DSP_RESONATOR_H

#include "jim/dsp/fixed.h"

typedef struct jim_resonator {
    q31 x, y;
} jim_resonator;

typedef struct jim_resonator_coefs {
    q31 c, s;
} jim_resonator_coefs;

/* The loss a sample, Q31, that takes `ms` milliseconds to -60 dB (from 5 ms). */
#define JIM_RESONATOR_LOSS(ms) (336379000 / (ms))

/* For a phase increment (up to a quarter of the rate, 11 kHz; above, that) and a loss. */
jim_resonator_coefs jim_resonator_design(uint32_t increment, q31 loss);

JIM_INLINE q31 jim_resonator_step(jim_resonator *r, const jim_resonator_coefs *c, q31 in)
{
    const q31 x = q31_mul2(r->x, c->c, r->y, -c->s), y = q31_mul2(r->x, c->s, r->y, c->c);
    r->x = q31_add_sat(x, in);
    return r->y = y;
}

#endif
