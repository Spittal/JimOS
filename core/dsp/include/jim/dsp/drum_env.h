/*
 * The dynamic envelope (the OP-1 guide v2.2, 6.4, p. 14; docs/further-reading/plans/drum-envelope.md): drum mode's T2, a gain over
 * each hit's own length. The core keeps the four settings (the drum channel's expression; ADR 0020, section 3) and a
 * drum reads them from the expression service (jim/module.h; jim_drum_env_follow); the engine keeps a jim_drum_env_shape in its state and a jim_drum_env in each voice,
 * starts it on a hit with the hit's length, and at every control tick multiplies its voice's gain target by the level
 * jim_drum_env_tick returns (unless the shape is flat), ramping to it over the tick as it already does.
 *
 * The settings (blue, green, white, orange), Q15 0..Q15_MAX:
 *   0 attack   the level at the hit's start (linear amplitude)
 *   1 middle   the plateau's level (the guide's "mid part")
 *   2 release  the level at the hit's end, held after it
 *   3 region   where the plateau sits: it starts at region x 2/3 of the hit and lasts a third
 * Initially the three levels are full and region is in the middle: the shape is flat, and an engine skips the
 * multiply, so it sounds exactly as without the envelope.
 *
 * Exact semantics. Positions over a hit are Q16 (65536: the hit's length). From the settings:
 *     p0 = (region * 43691) >> 15             0..43689: the plateau's start
 *     p1 = p0 + 21845                         its end
 *     k_rise = p0 ? floor(2^31 / p0) : 0      k_fall = floor(2^31 / (65536 - p1))
 *     flat = attack, middle and release all Q15_MAX
 * The level at phase phi (Q32 over the hit), x = phi >> 16, curve(u) = ((32768 - u)^2) >> 15:
 *     phi == 0xFFFFFFFF   release (the hit's length has passed)
 *     x < p0              middle + (((attack - middle) * curve((x * k_rise) >> 16)) >> 15)
 *     x < p1              middle
 *     otherwise           release + (((middle - release) * curve(((x - p1) * k_fall) >> 16)) >> 15)
 * (>> on a negative value is floor.) Each curve leaves its first level steeply and lands on the next one flat,
 * (1 - u)^2, as the guide draws it. A hit of `length` output frames (at most 2^26) ticked every `tick` frames (at
 * most 32) steps
 *     step = floor(0xFFFFFFFF * tick / length), or 0xFFFFFFFF when length <= tick
 * and tick n reads phi = min(n * step, 0xFFFFFFFF): the phase reaches the end at the hit's length, within a tick and
 * the step's rounding (a share 1 / step of it: 3e-5 for a 48 s hit). All 32-bit integer arithmetic; bit-exact on every target
 * (tests/test_drum_env.c checks it against a 64-bit reference).
 */
#ifndef JIM_DSP_DRUM_ENV_H
#define JIM_DSP_DRUM_ENV_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

typedef enum jim_drum_env_setting {
    JIM_DRUM_ENV_ATTACK,
    JIM_DRUM_ENV_MIDDLE,
    JIM_DRUM_ENV_RELEASE,
    JIM_DRUM_ENV_REGION,
    JIM_DRUM_ENV_SETTINGS
} jim_drum_env_setting;

/* The initial settings, as the host's 0..100 grid sends them (100: Q15_MAX, 50: 16383). */
#define JIM_DRUM_ENV_INITIAL_LEVEL Q15_MAX
#define JIM_DRUM_ENV_INITIAL_REGION ((q15)16383)

#define JIM_DRUM_ENV_PLATEAU 21845u   /* a third of the hit, Q16 */
#define JIM_DRUM_ENV_TRAVEL 43691u    /* the plateau's start at full region: two thirds, Q16 (rounded up) */
#define JIM_DRUM_ENV_DONE 0xFFFFFFFFu /* a phase past the hit's end */
#define JIM_DRUM_ENV_LENGTH_MAX (1u << 26) /* frames (25 minutes): longer hits are taken as this long */
#define JIM_DRUM_ENV_TICK_MAX 32u

typedef struct jim_drum_env_shape {
    q15 settings[JIM_DRUM_ENV_SETTINGS];
    uint16_t p0, p1;         /* the plateau, Q16 */
    uint32_t k_rise, k_fall; /* 2^31 over the curves' lengths */
    uint8_t flat;            /* all three levels full: the envelope is 1 throughout */
} jim_drum_env_shape;

typedef struct jim_drum_env {
    uint32_t phase; /* Q32 over the hit; JIM_DRUM_ENV_DONE past its end */
    uint32_t step;  /* per tick */
} jim_drum_env;

/* The initial (flat) shape. */
void jim_drum_env_init(jim_drum_env_shape *shape);
/* The settings as the expression service's state has them (`settings`, JIM_DRUM_ENV_SETTINGS of them): each one that
 * differs from the shape's is set. */
void jim_drum_env_follow(jim_drum_env_shape *shape, const q15 *settings);
/* Setting `index` (0-3; others are ignored) to `value` (clamped to 0..Q15_MAX); the shape follows. */
void jim_drum_env_set(jim_drum_env_shape *shape, unsigned index, q15 value);
/* A hit of `length` output frames, ticked every `tick` frames: from its start. */
void jim_drum_env_start(jim_drum_env *env, uint32_t length, uint32_t tick);
/* A hit's length in output frames for `frames` of a source played at `speed_q16` (65536: as recorded; 2048..2^22):
 * floor((min(frames, 2^22 - 1) << 10) / (speed_q16 >> 6)). */
uint32_t jim_drum_env_length(uint32_t frames, uint32_t speed_q16);

/* (32768 - u)^2 >> 15 for u in 0..32768: the curve, 32768 at u = 0 down to 0. */
JIM_INLINE int32_t jim_drum_env_curve(uint32_t u)
{
    const int32_t w = 32768 - (int32_t)u;
    return (w * w) >> 15;
}

/* The level at `phase`, Q15 (0..Q15_MAX): the definition above. */
JIM_INLINE q15 jim_drum_env_level(const jim_drum_env_shape *s, uint32_t phase)
{
    const int32_t attack = s->settings[JIM_DRUM_ENV_ATTACK], middle = s->settings[JIM_DRUM_ENV_MIDDLE];
    const int32_t release = s->settings[JIM_DRUM_ENV_RELEASE];
    if (phase == JIM_DRUM_ENV_DONE) {
        return (q15)release;
    }
    const uint32_t x = phase >> 16;
    if (x < s->p0) {
        return (q15)(middle + (((attack - middle) * jim_drum_env_curve((x * s->k_rise) >> 16)) >> 15));
    }
    if (x < s->p1) {
        return (q15)middle;
    }
    return (q15)(release + (((middle - release) * jim_drum_env_curve(((x - s->p1) * s->k_fall) >> 16)) >> 15));
}

/* The phase on a tick, saturating at the end. */
JIM_INLINE void jim_drum_env_advance(jim_drum_env *env)
{
    const uint32_t next = env->phase + env->step;
    env->phase = next < env->phase ? JIM_DRUM_ENV_DONE : next;
}

/* A control tick: the level at the phase now, then the phase moves on a tick. */
JIM_INLINE q15 jim_drum_env_tick(jim_drum_env *env, const jim_drum_env_shape *s)
{
    const q15 level = jim_drum_env_level(s, env->phase);
    jim_drum_env_advance(env);
    return level;
}

/* What an engine does at its tick: `target` times the level, or (a flat shape) `target` itself, untouched, the phase
 * moving on either way (a shape turned mid-hit takes over where the hit is). */
JIM_INLINE q31 jim_drum_env_apply(jim_drum_env *env, const jim_drum_env_shape *s, q31 target)
{
    if (s->flat) {
        jim_drum_env_advance(env);
        return target;
    }
    return q31_mul_q15(target, jim_drum_env_tick(env, s));
}

#endif
