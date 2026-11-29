/*
 * ADSR envelope evaluated at control rate.
 *
 * jim_adsr_tick advances one control period (an engine-chosen number of
 * frames; the shape's constants are per period). Engines interpolate the
 * level linearly between ticks, so the per-sample cost is one add.
 *
 * Attack is linear; decay and release are exponential (one multiply per
 * tick); release ends at JIM_ADSR_FLOOR (-80 dBFS), where the envelope goes
 * idle and its voice can stop rendering.
 */
#ifndef JIM_DSP_ENV_H
#define JIM_DSP_ENV_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

enum { JIM_ADSR_IDLE, JIM_ADSR_ATTACK, JIM_ADSR_DECAY, JIM_ADSR_SUSTAIN, JIM_ADSR_RELEASE };

#define JIM_ADSR_FLOOR ((q31)214748) /* 10^-4 of full scale */

typedef struct jim_adsr_shape {
    q31 attack_step;  /* added per tick */
    q31 decay_coef;   /* distance to sustain is multiplied by this per tick */
    q31 sustain;      /* 0..Q31_MAX */
    q31 release_coef; /* level is multiplied by this per tick */
} jim_adsr_shape;

typedef struct jim_adsr {
    q31 level;
    uint32_t stage;
} jim_adsr;

static inline void jim_adsr_gate_on(jim_adsr *e)
{
    e->stage = JIM_ADSR_ATTACK; /* from the current level: retriggers do not click */
}

static inline void jim_adsr_gate_off(jim_adsr *e)
{
    if (e->stage != JIM_ADSR_IDLE) {
        e->stage = JIM_ADSR_RELEASE;
    }
}

/* Advance one tick; returns the new level. */
static inline q31 jim_adsr_tick(jim_adsr *e, const jim_adsr_shape *s)
{
    switch (e->stage) {
    case JIM_ADSR_ATTACK:
        e->level = q31_add_sat(e->level, s->attack_step);
        if (e->level == Q31_MAX) {
            e->stage = JIM_ADSR_DECAY;
        }
        break;
    case JIM_ADSR_DECAY: {
        q31 above = e->level - s->sustain; /* >= 0: level only falls towards sustain */
        above = q31_mul_q31(above, s->decay_coef);
        e->level = s->sustain + above;
        if (above < JIM_ADSR_FLOOR) {
            e->level = s->sustain;
            e->stage = JIM_ADSR_SUSTAIN;
        }
        break;
    }
    case JIM_ADSR_SUSTAIN:
        e->level = s->sustain;
        break;
    case JIM_ADSR_RELEASE:
        e->level = q31_mul_q31(e->level, s->release_coef);
        if (e->level < JIM_ADSR_FLOOR) {
            e->level = 0;
            e->stage = JIM_ADSR_IDLE;
        }
        break;
    default:
        e->level = 0;
        break;
    }
    return e->level;
}

#endif
