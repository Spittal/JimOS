/*
 * Groove: the feel of the song's sixteenths, timing and velocity (ADR 0014; docs/further-reading/plans/groove.md).
 *
 * The core holds one groove for the song, in the transport service's state (its `groove`, ADR 0020): a type and an
 * amount, resolved into a table over two beats of sixteenths. A sequencer reads it for each step it plays: how many ticks late
 * the step sounds and how its velocity is scaled. Accents are grooves too: a groove may move only velocity.
 *
 * The groove is the song's, not a sequencer's: a step's place is its tick on the song's clock (the sixteenth it falls
 * in, the beat's place in the bar), so two sequencers started at different moments groove together.
 *
 * Semantics (exact; tests/test_groove.c checks them against a reference):
 *   - A step at tick T is in sixteenth k = floor(T / 24) (96 ticks a beat). Its place in the table is
 *     4 x (the beat's place in the bar, mod 2) + (k mod 4): two beats, so a backbeat is the bar's 2nd and 4th beat.
 *   - delay[i] = round(base_delay[i] x |amount| / 100), base_delay the type's for amount > 0; for amount < 0 the
 *     type's mirrored: max(base_delay) - base_delay[i] (the other steps late: the opposite feel, nothing early).
 *   - scale[i] = 128 - round((128 - base_scale[i]) x |amount| / 100), base_scale mirrored for amount < 0 as
 *     128 + min(base_scale) - base_scale[i] (the weak steps strong). 128 leaves a velocity as it is.
 *   - "human" adds a jitter seeded by k (the same every time a song plays it): up to `human_ticks` later and up to
 *     `human_velocity` softer (both scaled by |amount| / 100).
 *   - A delay is at most JIM_GROOVE_DELAY_MAX ticks, and a step never sounds before the one before it.
 *   - A velocity v (1-127) becomes clamp(round(v x scale / 128) - jitter, 1, 127).
 *
 * No division anywhere (the reducer runs on the audio path): / 100 is a multiply and a shift, checked exact.
 */
#ifndef JIM_DSP_GROOVE_H
#define JIM_DSP_GROOVE_H

#include <stdint.h>

#include "jim/dsp/tick.h"

enum {
    JIM_GROOVE_SWING16,   /* the odd sixteenths late: 2:1 at 100 */
    JIM_GROOVE_SWING8,    /* the off eighths late: 2:1 at 100 */
    JIM_GROOVE_LAID_BACK, /* behind the beat, the backbeat most */
    JIM_GROOVE_ACCENT,    /* velocity only: the beat strong, the sixteenths between weak */
    JIM_GROOVE_HUMAN,     /* a seeded wobble in timing and velocity */
    JIM_GROOVE_TYPES
};

#define JIM_GROOVE_SLOTS 8u        /* two beats of sixteenths */
#define JIM_GROOVE_DELAY_MAX 23u   /* ticks: under a sixteenth */
#define JIM_GROOVE_UNITY 128u      /* a velocity scale that changes nothing */

/* The song's groove, resolved (jim_groove_resolve): 20 bytes in the shared state. */
typedef struct jim_groove {
    uint8_t type;            /* JIM_GROOVE_* */
    int8_t amount;           /* -100..100: 0 none; < 0 the opposite feel */
    uint8_t human_ticks;     /* the jitter's most, ticks late */
    uint8_t human_velocity;  /* the jitter's most, velocity softer */
    uint8_t delay[JIM_GROOVE_SLOTS]; /* ticks late */
    uint8_t scale[JIM_GROOVE_SLOTS]; /* velocity x scale / 128 */
} jim_groove;

/* What the groove does to a step. */
typedef struct jim_groove_hit {
    uint8_t delay;    /* ticks late, 0..JIM_GROOVE_DELAY_MAX */
    uint8_t scale;    /* x / 128 */
    uint8_t soften;   /* subtracted after the scale (human) */
} jim_groove_hit;

/* The groove of `type` at `amount` (clamped to -100..100; an unknown type: none). */
void jim_groove_resolve(jim_groove *g, uint8_t type, int32_t amount);

/* round(x / 100) for 0 <= x <= 12,800: (x x 5243 + 2^18) >> 19, checked against division over the whole range. */
static inline uint32_t jim_groove_percent(uint32_t x)
{
    return (x * 5243u + 262144u) >> 19;
}

/* ceil(2^32 / b), b 1..16: floor(x / b) as the high word of x times it, exact for x < 2^26 (a beat count). */
extern const uint32_t jim_groove_over[17];

/* The groove for a step at song tick `tick`, in a bar of `beats_per_bar` (1-16). A null groove: none. */
static inline jim_groove_hit jim_groove_at(const jim_groove *g, uint32_t tick, uint32_t beats_per_bar)
{
    jim_groove_hit h = { 0, JIM_GROOVE_UNITY, 0 };
    if (!g || !g->amount) {
        return h;
    }
    const uint32_t beat = jim_tick_mul_hi(tick, 0xAAAAAAABu) >> 6;              /* tick / 96 */
    const uint32_t in_beat = (((tick - beat * 96u) * 2731u) >> 16);              /* (tick mod 96) / 24 */
    const uint32_t b = beats_per_bar >= 1u && beats_per_bar <= 16u ? beats_per_bar : 4u;
    const uint32_t place = b == 1u ? 0u : beat - jim_tick_mul_hi(beat, jim_groove_over[b]) * b;
    const uint32_t i = ((place & 1u) << 2) | in_beat;
    uint32_t delay = g->delay[i];
    h.scale = g->scale[i];
    if (g->human_ticks || g->human_velocity) {
        uint32_t x = (beat << 2 | in_beat) * 2654435761u; /* the song's sixteenth, hashed */
        x ^= x >> 15;
        x *= 2246822519u;
        x ^= x >> 13;
        delay += ((x & 0xFFFFu) * (g->human_ticks + 1u)) >> 16;
        h.soften = (uint8_t)(((x >> 16) * (g->human_velocity + 1u)) >> 16);
    }
    h.delay = (uint8_t)(delay > JIM_GROOVE_DELAY_MAX ? JIM_GROOVE_DELAY_MAX : delay);
    return h;
}

/* A velocity (1-127) as the groove plays it. */
static inline uint8_t jim_groove_velocity(uint8_t velocity, jim_groove_hit h)
{
    const int32_t v = (int32_t)((velocity * (uint32_t)h.scale + 64u) >> 7) - (int32_t)h.soften;
    return (uint8_t)(v < 1 ? 1 : v > 127 ? 127 : v);
}

/*
 * A sequencer's steps, held back by the groove: push each step on the tick it was due, then take every step whose
 * time has come, in order, on each tick (including the one just pushed: no delay plays it at once). Steps keep their
 * order: one never sounds before the step pushed before it.
 */
#define JIM_GROOVE_QUEUE 4u
typedef struct jim_groove_queue {
    uint32_t due[JIM_GROOVE_QUEUE];
    jim_groove_hit hit[JIM_GROOVE_QUEUE];
    uint8_t count;
} jim_groove_queue;

/* Queues a step due at `tick`. Full (a step every tick with the most delay): the step goes at once, as `*now`. */
static inline int jim_groove_push(jim_groove_queue *q, const jim_groove *g, uint32_t tick, uint32_t beats_per_bar,
                                  jim_groove_hit *now)
{
    const jim_groove_hit h = jim_groove_at(g, tick, beats_per_bar);
    uint32_t due = tick + h.delay;
    if (q->count && (int32_t)(due - q->due[q->count - 1u]) < 0) {
        due = q->due[q->count - 1u]; /* never before the step before it */
    }
    if (q->count == JIM_GROOVE_QUEUE) {
        *now = h;
        return 0;
    }
    q->due[q->count] = due;
    q->hit[q->count++] = h;
    return 1;
}

/* The next step whose time has come by `tick`: 1 and its hit, or 0. */
static inline int jim_groove_take(jim_groove_queue *q, uint32_t tick, jim_groove_hit *out)
{
    if (!q->count || (int32_t)(tick - q->due[0]) < 0) {
        return 0;
    }
    *out = q->hit[0];
    for (uint32_t i = 1; i < q->count; i++) {
        q->due[i - 1u] = q->due[i];
        q->hit[i - 1u] = q->hit[i];
    }
    q->count--;
    return 1;
}

static inline void jim_groove_clear(jim_groove_queue *q)
{
    q->count = 0;
}

extern const char *const jim_groove_names[JIM_GROOVE_TYPES + 1];

#endif
