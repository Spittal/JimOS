/*
 * The envelope as a curve (docs/further-reading/plans/expression.md, decision 1; E292): level over time while a key is held, a point
 * where it waits for the release, level over time after it. The synth channel's expression holds one (the expression
 * service, jim/module.h); an expression module makes it from any maths it likes, off the audio path, and the shared
 * voice (jim/dsp/voice.h) plays it back, a step every control tick (JIM_CURVE_TICK frames, 1378.125 a second).
 *
 * The format: a short list of segments, the held ones first, then the released ones. A segment goes from wherever
 * the level is to its `target` (0..Q31_MAX), in one of four ways, `rate` saying how fast:
 *
 *   JIM_CURVE_LINE  a straight line, up or down: the level moves by `rate` a tick (JIM_CURVE_STEP_MIN..Q31_MAX: at once) and
 *                   the segment ends on the tick it reaches the target, the level then exactly the target.
 *   JIM_CURVE_FALL  an exponential fall: the distance above the target is multiplied by `rate` a tick (a Q31
 *                   factor, 0..JIM_CURVE_FACTOR_MAX); the segment ends, the level exactly the target, on the tick the
 *                   distance is below JIM_CURVE_FLOOR (-80 dB of full scale). A level at or below the target goes
 *                   straight to it.
 *   JIM_CURVE_EASE  the same from either side: a level below the target rises to it as one above falls (the charge
 *                   of a capacitor: a soft attack).
 *   JIM_CURVE_HOLD  the level stays where it is for `rate` ticks (1..JIM_CURVE_HOLD_MAX); `target` is not used.
 *
 * `held` segments (1..JIM_CURVE_SEGMENTS - 1) play in order from the note's start. After the last of them:
 *   loop 0       the level waits at that segment's target until the key is released (so it must not be a HOLD);
 *   loop 1..held the held part goes round again from segment `loop` (counted from 1), from the level it is at: an
 *                envelope that repeats while the key is down.
 * A release, at any moment, goes to the first of the `released` segments (1 or more; held + released at most
 * JIM_CURVE_SEGMENTS) from the level the voice is at, so nothing jumps; the last released segment's target must be 0
 * and the voice ends when it gets there. A new gate on a sounding voice (mono's retrigger, a note taking its own
 * releasing voice back) starts the held part again from the level it is at.
 *
 * Exact semantics (jim_curve_tick below is the definition; everything is integer and the same on every target). With
 * L the level and T, r the segment's target and rate:
 *   LINE  L < T: L = sat(L + r), done if L >= T.   L >= T: L = L - r, done if L <= T.    Done: L = T.
 *   FALL  d = q31_mul_q31(L - T, r); L = T + d; done if d < JIM_CURVE_FLOOR: L = T.
 *   EASE  as FALL on |L - T|, the sign put back.
 *   HOLD  done after r ticks.
 * "Done" moves the voice to the next segment (or the wait, the loop's segment, or silence) for the next tick. The
 * classic four-stage envelope (jim_curve_classic) is LINE to full, FALL to the sustain level, wait; FALL to 0: tick
 * for tick what jim/dsp/env.h's jim_adsr_tick does.
 *
 * Times. A LINE from 0 to full takes ceil(Q31_MAX / rate) ticks; a FALL takes ln(1000) / -ln(rate / 2^31) ticks to
 * fall 60 dB. jim_curve_line_step and jim_curve_fall_factor make a rate from a time; the *_knob forms make it from
 * a knob (0..Q15_MAX, exponential in time) by the tables every JimOS envelope page has used.
 *
 * A voice may play the curve faster or slower than written (velocity and key tracking, jim/dsp/voice.h): its
 * `speed` is how many of the curve's ticks pass each control tick, 1/16 to 4 times in steps of an eighth of an
 * octave (jim_curve_speed_q8). The steps are the same ones, taken more or less often: over any run of control ticks
 * a voice at speed s (Q8) has taken floor(n * s / 256) of them, counted on the curve's own clock
 * (jim_curve_play_tick, once a control tick), so nothing is kept for it in the voice.
 */
#ifndef JIM_DSP_CURVE_H
#define JIM_DSP_CURVE_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

#define JIM_CURVE_TICK 32u            /* frames a step */
#define JIM_CURVE_SEGMENTS 8u         /* held and released together */
#define JIM_CURVE_FLOOR ((q31)214748) /* 10^-4 of full scale: where an exponential segment ends */
#define JIM_CURVE_FACTOR_MAX ((q31)2147304254) /* a FALL or EASE of 60 s to -60 dB: the slowest allowed */
#define JIM_CURVE_STEP_MIN ((q31)25971)         /* a LINE crossing full scale in 60 s: the slowest allowed */
#define JIM_CURVE_HOLD_MAX 65535      /* ticks: 47.5 s */
/* A voice's speed: 0 as written; else 1..JIM_CURVE_SPEEDS, 2^((speed - JIM_CURVE_SPEED_UNITY) / 8) times it. */
#define JIM_CURVE_SPEED_ONE 0u
#define JIM_CURVE_SPEED_UNITY 33u
#define JIM_CURVE_SPEEDS 49u          /* 1: 1/16; 49: 4 times */
extern const uint16_t jim_curve_speed_q8[JIM_CURVE_SPEEDS + 1u]; /* ticks of the curve a control tick, Q8 */
/* The speed for 2^(octaves / 65536) times as written, to the nearest eighth of an octave, kept within the range. */
unsigned jim_curve_speed_for(int32_t octaves_q16);

typedef enum jim_curve_kind {
    JIM_CURVE_LINE = 1,
    JIM_CURVE_FALL = 2,
    JIM_CURVE_EASE = 3,
    JIM_CURVE_HOLD = 4,
} jim_curve_kind;

typedef struct jim_curve_segment {
    q31 target;      /* 0..Q31_MAX (HOLD: 0) */
    q31 rate;        /* LINE: the step a tick; FALL, EASE: the factor a tick; HOLD: ticks */
    uint8_t kind;    /* jim_curve_kind */
    uint8_t zero[3]; /* 0 */
} jim_curve_segment;

/* What an expression module supplies (100 bytes). */
typedef struct jim_curve {
    jim_curve_segment segment[JIM_CURVE_SEGMENTS]; /* the held ones, then the released ones; the rest zero */
    uint8_t held;
    uint8_t released;
    uint8_t loop;
    uint8_t zero; /* 0 */
} jim_curve;

/* Whether `c` is a curve the voice can play: the counts, each kind, each target and rate in its range, the wait not
 * on a HOLD, the last segment not a HOLD and its target 0, the unused segments and bytes 0. The core asks this of every curve a module supplies and keeps the old one when it isn't. */
int jim_curve_ok(const jim_curve *c);
/* 1 if the two say the same. */
int jim_curve_same(const jim_curve *a, const jim_curve *b);

/* Rates from times. A LINE's step to cross full scale in `us` microseconds (1 tick .. 60 s); a FALL's or EASE's
 * factor to fall 60 dB in `us` (5 ms .. 60 s; found on the knob's table, so within 1 % of the time). A HOLD's ticks
 * for `us` (at least 1). */
q31 jim_curve_line_step(uint32_t us);
q31 jim_curve_fall_factor(uint32_t us);
q31 jim_curve_hold_ticks(uint32_t us);
/* The same from a knob (0..Q15_MAX; below 0 counts as 0), exponential in time: a LINE's step for 1 ms .. 10 s, a
 * FALL's factor for 5 ms .. 10 s to -60 dB. Tables of 129 points, interpolated exactly (jim_curve_knob_interp). */
q31 jim_curve_line_step_knob(q15 knob);
q31 jim_curve_fall_factor_knob(q15 knob);
/* What those knobs mean, for a page to show: microseconds. */
uint32_t jim_curve_line_knob_us(q15 knob);
uint32_t jim_curve_fall_knob_us(q15 knob);
/* base_us * 2^(log2_ratio_q16 / 65536 * knob / Q15_MAX): a knob that is exponential in time, shown (within 0.02 %). */
uint32_t jim_curve_knob_us(uint32_t base_us, uint32_t log2_ratio_q16, q15 knob);
/* 2^(x / 65536) * 65536 for x < 2^20: a cubic for the fraction, within 0.02 %, the same on every target. */
uint32_t jim_curve_exp2_q16(uint32_t x);
/* The knob value v (0..Q15_MAX; below 0 counts as 0) on a 129-point table whose neighbours differ by less than 2^31:
 * t[i] + floor((t[i + 1] - t[i]) * f / 256) at v = i * 256 + f, exact, 32-bit. */
int32_t jim_curve_knob_interp(const int32_t *table, q15 v);

/* The classic four-stage envelope from four knobs: a LINE to full in the rise knob's time, a FALL to `level`
 * (linear, 0..1) at the fall knob's rate, the wait; released, a FALL to nothing at the end knob's rate. */
void jim_curve_classic(jim_curve *out, q15 rise, q15 fall, q15 level, q15 end);
/* The classic curve's knobs every channel starts with, on a page's grid of 0..100: 17 (4.8 ms), 81 (2.4 s), 70 %,
 * 77 (1.7 s). */
#define JIM_CURVE_BAR(n) ((q15)(((n) * 32767 + 50) / 100))
#define JIM_CURVE_INITIAL_RISE JIM_CURVE_BAR(17)
#define JIM_CURVE_INITIAL_FALL JIM_CURVE_BAR(81)
#define JIM_CURVE_INITIAL_LEVEL JIM_CURVE_BAR(70)
#define JIM_CURVE_INITIAL_END JIM_CURVE_BAR(77)

/* ---- playing it ---- */

/* The curve as the voices read it: a stage is 0 (silent), 1..held (the held segments), held + 1 (the wait), then the
 * released segments; a voice played at another speed is at its stage + JIM_CURVE_STAGES, where every kind is
 * JIM_CURVE_PACED. Made by jim_curve_play_set, never by hand. */
#define JIM_CURVE_STAGES (JIM_CURVE_SEGMENTS + 2u)
enum { JIM_CURVE_SILENT = 0, JIM_CURVE_WAIT = 5, JIM_CURVE_PACED = 6 }; /* stage kinds beside jim_curve_kind */
typedef struct jim_curve_play {
    q31 target[JIM_CURVE_STAGES];
    q31 rate[JIM_CURVE_STAGES];
    uint8_t kind[2u * JIM_CURVE_STAGES];
    uint8_t next[JIM_CURVE_STAGES]; /* the stage after this one's end */
    uint8_t held, released;         /* the curve's */
    uint16_t clock;                 /* control ticks, for the voices at another speed (jim_curve_play_tick) */
} jim_curve_play;

/* Where one voice is on it (8 bytes). */
typedef struct jim_curve_at {
    q31 level;
    uint8_t stage;  /* 0: silent */
    uint8_t speed;  /* JIM_CURVE_SPEED_ONE, or 1..JIM_CURVE_SPEEDS */
    uint16_t count; /* ticks in a HOLD */
} jim_curve_at;

/* Once a control tick, before the voices' ticks. */
static inline void jim_curve_play_tick(jim_curve_play *p)
{
    p->clock++;
}

/* `c` (which jim_curve_ok passed) made ready to play. */
void jim_curve_play_set(jim_curve_play *p, const jim_curve *c);
/* The classic curve (jim_curve_classic) made ready to play, without a jim_curve between: the same as
 * jim_curve_play_set of it. */
void jim_curve_play_classic(jim_curve_play *p, q15 rise, q15 fall, q15 level, q15 end);
/* A voice at `e` on a curve of `was_held` held and `was_released` released segments, put at the same place on `p`:
 * the same segment where there is one, else the wait (or the loop's segment), or the last released segment. */
void jim_curve_play_moved(jim_curve_at *e, const jim_curve_play *p, unsigned was_held, unsigned was_released);
/* A voice at another speed: its control tick. Returns the level. A voice that has come to the wait has nothing to
 * pace: it waits at the plain stage, at the plain tick's cost, and its release is paced again (its `speed` says). */
q31 jim_curve_tick_paced(jim_curve_at *e, const jim_curve_play *p);

static inline int jim_curve_silent(const jim_curve_at *e)
{
    return e->stage == 0;
}

/* The gate opens: the held part from its start, from the level the voice is at. `speed`: JIM_CURVE_SPEED_ONE, or
 * 1..JIM_CURVE_SPEEDS. */
static inline void jim_curve_gate_on(jim_curve_at *e, unsigned speed)
{
    e->stage = (uint8_t)(speed == JIM_CURVE_SPEED_ONE ? 1u : 1u + JIM_CURVE_STAGES);
    e->count = 0;
    e->speed = (uint8_t)speed;
}

/* The gate closes: the released part, from the level the voice is at. A silent voice stays silent. */
static inline void jim_curve_gate_off(jim_curve_at *e, const jim_curve_play *p)
{
    if (e->stage != 0) {
        e->stage = (uint8_t)(p->held + 2u + (e->speed != JIM_CURVE_SPEED_ONE ? JIM_CURVE_STAGES : 0u));
        e->count = 0;
    }
}

/* One tick of the curve as written. `paced` is a constant: 1 where a voice at another speed may come (its stage's
 * kind sends it to jim_curve_tick_paced), 0 inside that function, whose stages are the plain ones. */
static inline q31 jim_curve_step(jim_curve_at *e, const jim_curve_play *p, int paced)
{
    const uint32_t s = e->stage;
    q31 level = e->level;
    switch (p->kind[s]) {
    case JIM_CURVE_LINE: {
        const q31 target = p->target[s];
        if (level < target) {
            level = q31_add_sat(level, p->rate[s]);
            if (level < target) {
                break;
            }
        } else {
            level -= p->rate[s]; /* both 0..Q31_MAX: it fits */
            if (level > target) {
                break;
            }
        }
        level = target;
        e->stage = p->next[s];
        e->count = 0;
        break;
    }
    case JIM_CURVE_FALL: {
        const q31 target = p->target[s];
        const q31 above = q31_mul_q31(level - target, p->rate[s]);
        level = target + above;
        if (above < JIM_CURVE_FLOOR) {
            level = target;
            e->stage = p->next[s];
            e->count = 0;
        }
        break;
    }
    case JIM_CURVE_WAIT: level = p->target[s]; break;
    case JIM_CURVE_EASE: {
        const q31 target = p->target[s];
        const q31 d = level - target;
        const q31 left = q31_mul_q31(d < 0 ? -d : d, p->rate[s]);
        level = d < 0 ? target - left : target + left;
        if (left < JIM_CURVE_FLOOR) {
            level = target;
            e->stage = p->next[s];
            e->count = 0;
        }
        break;
    }
    case JIM_CURVE_HOLD:
        if (++e->count >= (uint32_t)p->rate[s]) {
            e->stage = p->next[s];
            e->count = 0;
        }
        break;
    case JIM_CURVE_PACED:
        if (paced) {
            return jim_curve_tick_paced(e, p);
        }
        level = 0;
        break;
    default: level = 0; break;
    }
    e->level = level;
    return level;
}

/* One control tick; returns the new level. */
static inline q31 jim_curve_tick(jim_curve_at *e, const jim_curve_play *p)
{
    return jim_curve_step(e, p, 1);
}

#endif
