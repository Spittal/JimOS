/*
 * Animation helpers (issue #114): easing curves, a tween and a critically damped spring, all driven by time in
 * milliseconds (jim_ui_time(), docs/drawing.md 7: time, never frames). Header only (static inline, no export: the
 * module ABI is untouched), 32-bit integer throughout: no floating point, and no 64-bit multiply (the export table
 * has no __muldi3).
 *
 * Amounts are Q14: JIM_ANIM_ONE is 1. A tween or a spring holds no pointers, so it may live in a module's state,
 * which can be moved between calls. A module's draw() only reads its state, so advance a spring in idle() (or in
 * handle_event) and say `animating` while jim_tween_moving or jim_spring_moving is true: a still screen draws
 * nothing.
 *
 * Which to use (docs/ui-guidelines.md, "Motion"):
 *   - a tween: from here to there in a set time, along a curve (a panel sliding in, a page's name fading);
 *   - a spring: a value that follows a target that keeps changing (a needle following a level, a picture's part
 *     following a parameter), settled without overshoot by `settle_ms`, and carrying its speed when the target moves
 *     again.
 */
#ifndef JIM_ANIM_H
#define JIM_ANIM_H

#include <stdint.h>

#define JIM_ANIM_SHIFT 14
#define JIM_ANIM_ONE (1 << JIM_ANIM_SHIFT) /* 1.0 in Q14 */

/* a * b / JIM_ANIM_ONE rounded to the nearest (a half up), exactly, without a 64-bit product: for |a| < 2^29 and
 * |b| <= 2^15 (an amount up to 2). */
static inline int32_t jim_anim_mul(int32_t a, int32_t b)
{
    return (a >> JIM_ANIM_SHIFT) * b + (((a & (JIM_ANIM_ONE - 1)) * b + JIM_ANIM_ONE / 2) >> JIM_ANIM_SHIFT);
}

/* `from` moved `amount` (Q14) of the way to `to`: from at 0, to at JIM_ANIM_ONE. |to - from| < 2^29. */
static inline int32_t jim_anim_mix(int32_t from, int32_t to, int32_t amount)
{
    return from + jim_anim_mul(to - from, amount);
}

/* How far through `duration_ms` the time is, `start_ms` to `now_ms` (Q14, 0..JIM_ANIM_ONE): 0 before it starts, ONE
 * once it is over (or for a duration of 0). The clock may wrap: only now - start counts. */
static inline int32_t jim_anim_progress(uint32_t now_ms, uint32_t start_ms, uint32_t duration_ms)
{
    uint32_t elapsed = now_ms - start_ms;
    if (elapsed >= duration_ms || elapsed > 0x80000000u) { /* over, or `start` still ahead (a wrapped negative) */
        return elapsed > 0x80000000u && duration_ms ? 0 : JIM_ANIM_ONE;
    }
    while (duration_ms >= (1u << 17)) { /* elapsed << 14 stays within 32 bits */
        elapsed >>= 1;
        duration_ms >>= 1;
    }
    return (int32_t)((elapsed << JIM_ANIM_SHIFT) / duration_ms);
}

/* The curves: how progress becomes an amount, both Q14, 0 to ONE, never past either end. */
typedef enum jim_ease_curve {
    JIM_EASE_LINEAR, /* even speed */
    JIM_EASE_IN,     /* starts slow, ends fast: something leaving (cubic) */
    JIM_EASE_OUT,    /* starts fast, ends slow: something arriving (cubic); the default for a UI */
    JIM_EASE_IN_OUT, /* slow at both ends: something moving from one place to another (cubic) */
} jim_ease_curve;

/* t^3 * 2^k, Q14, for t in 0..ONE (k 0..2), rounded. */
static inline int32_t jim_anim_cube(int32_t t, int k)
{
    const int32_t t2 = (t * t + JIM_ANIM_ONE / 2) >> JIM_ANIM_SHIFT;
    return (t2 * t + (1 << (JIM_ANIM_SHIFT - k - 1))) >> (JIM_ANIM_SHIFT - k);
}

static inline int32_t jim_ease(int curve, int32_t t)
{
    t = t < 0 ? 0 : t > JIM_ANIM_ONE ? JIM_ANIM_ONE : t;
    switch (curve) {
    case JIM_EASE_IN:
        return jim_anim_cube(t, 0);
    case JIM_EASE_OUT:
        return JIM_ANIM_ONE - jim_anim_cube(JIM_ANIM_ONE - t, 0);
    case JIM_EASE_IN_OUT:
        return t < JIM_ANIM_ONE / 2 ? jim_anim_cube(t, 2)                           /* 4 t^3 */
                                    : JIM_ANIM_ONE - jim_anim_cube(JIM_ANIM_ONE - t, 2); /* 1 - (2 - 2t)^3 / 2 */
    default:
        return t;
    }
}

/*
 * A tween: a value going from one place to another over a time, along a curve.
 *
 *   jim_tween_set(&s->x, 0);                                         at init: still, at 0
 *   jim_tween_to(&s->x, jim_ui_time(), 120, 250, JIM_EASE_OUT);      on a key: to 120 over 250 ms
 *   jim_tween_value(&s->x, jim_ui_time())                            in draw(): where it is now
 *   jim_tween_moving(&s->x, jim_ui_time())                           in animating()
 *
 * A new jim_tween_to while it moves starts from where it is then, so the value never jumps (its speed may).
 */
typedef struct jim_tween {
    int32_t from, to;
    uint32_t start_ms, duration_ms;
    uint8_t curve;
} jim_tween;

/* Still, at `value`. */
static inline void jim_tween_set(jim_tween *t, int32_t value)
{
    t->from = t->to = value;
    t->start_ms = 0;
    t->duration_ms = 0;
    t->curve = JIM_EASE_LINEAR;
}

static inline int32_t jim_tween_value(const jim_tween *t, uint32_t now_ms)
{
    return jim_anim_mix(t->from, t->to, jim_ease(t->curve, jim_anim_progress(now_ms, t->start_ms, t->duration_ms)));
}

static inline int jim_tween_moving(const jim_tween *t, uint32_t now_ms)
{
    return t->from != t->to && jim_anim_progress(now_ms, t->start_ms, t->duration_ms) < JIM_ANIM_ONE;
}

/* From where it is at `now_ms` to `to`, over `duration_ms`, along `curve` (jim_ease_curve). */
static inline void jim_tween_to(jim_tween *t, uint32_t now_ms, int32_t to, uint32_t duration_ms, int curve)
{
    t->from = jim_tween_value(t, now_ms);
    t->to = to;
    t->start_ms = now_ms;
    t->duration_ms = duration_ms;
    t->curve = (uint8_t)curve;
}

/*
 * A spring: a value following a target, critically damped (as fast as it can go without overshooting), within 2 % of
 * a step by `settle_ms` (omega = 6 / settle_ms: 1 - (1 + 6) e^-6), and keeping its speed when the target moves on.
 * exp(-x) by its rational approximation 1 / (1 + x + 0.48 x^2 + 0.235 x^3).
 *
 *   jim_spring_set(&s->level, jim_ui_time(), 0);              at init
 *   s->level.target = new_level;                              whenever it changes
 *   jim_spring_step(&s->level, jim_ui_time(), 200);           in idle(): advanced to now, settled in 200 ms
 *   s->level.value                                            in draw()
 *   jim_spring_moving(&s->level)                              in animating()
 *
 * Ranges: value and target within +-2^17 (JIM_SPRING_RANGE: Q15 amounts, JIM_SUB coordinates, an angle within a turn
 * of 65536 all fit); settle_ms 48 to 12000, the same every step (its speed is kept in units of it). A step
 * longer than a second counts as a second (the screen was away).
 */
#define JIM_SPRING_RANGE (1 << 17)
#define JIM_SPRING_FRAC 8 /* the fraction kept below a unit, so a slow spring still creeps in */

typedef struct jim_spring {
    int32_t value;  /* where it is, as last stepped: read this */
    int32_t target; /* where it goes: write this */
    int32_t pos;    /* the value, in 1/256 units */
    int32_t speed;  /* its speed, 1/256 units each sixth of `settle_ms` (the velocity over omega) */
    uint32_t at_ms; /* the time it was stepped to */
} jim_spring;

static inline int32_t jim_anim_clamp(int32_t v, int32_t limit)
{
    return v > limit ? limit : v < -limit ? -limit : v;
}

/* Still at `value`, its target the same, at `now_ms`. */
static inline void jim_spring_set(jim_spring *s, uint32_t now_ms, int32_t value)
{
    value = jim_anim_clamp(value, JIM_SPRING_RANGE);
    s->value = s->target = value;
    s->pos = value * (1 << JIM_SPRING_FRAC);
    s->speed = 0;
    s->at_ms = now_ms;
}

static inline int jim_spring_moving(const jim_spring *s)
{
    return s->speed != 0 || s->pos != s->target * (1 << JIM_SPRING_FRAC);
}

/* One step: x = omega dt (Q14), at most 1. */
static inline void jim_spring_step_once(jim_spring *s, int32_t x)
{
    const int32_t x2 = (x * x) >> JIM_ANIM_SHIFT;
    const int32_t x3 = (x2 * x) >> JIM_ANIM_SHIFT;
    const int32_t den = JIM_ANIM_ONE + x + ((x2 * 31457 + 32768) >> 16) + ((x3 * 15401 + 32768) >> 16);
    const int32_t decay = (int32_t)(((1u << (2 * JIM_ANIM_SHIFT)) + (uint32_t)den / 2u) / (uint32_t)den); /* exp(-x) */
    const int32_t goal = s->target * (1 << JIM_SPRING_FRAC);
    const int32_t change = s->pos - goal;
    const int32_t temp = jim_anim_mul(s->speed + change, x); /* (v + omega change) dt, over omega */
    int32_t speed = jim_anim_mul(s->speed - temp, decay);
    int32_t pos = goal + jim_anim_mul(change + temp, decay);
    if ((change < 0 && pos > goal) || (change > 0 && pos < goal)) { /* critically damped never passes it */
        pos = goal;
        speed = 0;
    }
    s->pos = pos;
    s->speed = jim_anim_clamp(speed, 1 << 26);
}

/* Advance to `now_ms`, settled by `settle_ms` after the target moved; returns the value. Within a unit of its target
 * and nearly still, it rests there exactly (jim_spring_moving: 0). */
static inline int32_t jim_spring_step(jim_spring *s, uint32_t now_ms, int32_t settle_ms)
{
    uint32_t dt = now_ms - s->at_ms;
    s->at_ms = now_ms;
    if (dt > 0x80000000u) { /* the clock went back: nothing to do */
        return s->value;
    }
    settle_ms = settle_ms < 48 ? 48 : settle_ms > 12000 ? 12000 : settle_ms;
    s->target = jim_anim_clamp(s->target, JIM_SPRING_RANGE);
    dt = dt > 1000u ? 1000u : dt;
    const uint32_t most = (uint32_t)settle_ms / 6u < 250u ? (uint32_t)settle_ms / 6u : 250u; /* x at most 1 */
    while (dt > 0u) {
        const uint32_t step = dt < most ? dt : most;
        jim_spring_step_once(s, (int32_t)((step * 6u * JIM_ANIM_ONE + (uint32_t)settle_ms / 2u) / (uint32_t)settle_ms));
        dt -= step;
    }
    const int32_t unit = 1 << JIM_SPRING_FRAC;
    const int32_t off = s->pos - s->target * unit;
    if (off >= -unit && off <= unit && s->speed >= -unit && s->speed <= unit) {
        s->pos = s->target * unit;
        s->speed = 0;
    }
    s->value = (s->pos + unit / 2) >> JIM_SPRING_FRAC;
    return s->value;
}

#endif
