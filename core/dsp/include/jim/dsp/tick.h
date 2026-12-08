/*
 * Reading the host's clock (jim_clock, jim/module.h, ADR 0009) inside a block: where the next tick starts.
 *
 * The clock is published between blocks as the tick the block's first frame is in, how far into that tick
 * (`tick_fraction`, 0..2^32-1) and the tick's length in frames (`frames_per_tick_q16`, Q16.16). The core's counter
 * (core/os/src/clock.c) keeps the position inside the tick exactly, in Q16 frames, and publishes the fraction so that
 * jim_tick_phase gives that position back exactly (tests/test_clock.c checks it at every tempo it allows). A frame
 * belongs to tick T + 1 once its position reaches the tick's length, so the first frame of the next tick is
 *
 *     ceil((frames_per_tick - phase) / 2^16)    frames after the block's first, at least 1
 *
 * and a module that asks this at the start of each block, and counts the tick in the next block's `tick` as already
 * started at frame 0, sees every tick at the same frame whatever the host's block size.
 *
 * Multiplies only (the Time lane's rule: no division in the audio path), 32-bit, no 64-bit arithmetic.
 */
#ifndef JIM_DSP_TICK_H
#define JIM_DSP_TICK_H

#include <stdint.h>

/* (a * b + 2^31) >> 32: the high word of the product, rounded, from four 16 x 16 multiplies. */
static inline uint32_t jim_tick_mul_hi_round(uint32_t a, uint32_t b)
{
    const uint32_t al = a & 0xFFFFu, ah = a >> 16, bl = b & 0xFFFFu, bh = b >> 16;
    const uint32_t ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
    const uint32_t mid = (ll >> 16) + (lh & 0xFFFFu) + (hl & 0xFFFFu) + 0x8000u;
    return hh + (lh >> 16) + (hl >> 16) + (mid >> 16);
}

/* (a * b) >> 32, truncated. */
static inline uint32_t jim_tick_mul_hi(uint32_t a, uint32_t b)
{
    const uint32_t al = a & 0xFFFFu, ah = a >> 16, bl = b & 0xFFFFu, bh = b >> 16;
    const uint32_t ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
    const uint32_t mid = (ll >> 16) + (lh & 0xFFFFu) + (hl & 0xFFFFu);
    return hh + (lh >> 16) + (hl >> 16) + (mid >> 16);
}

/* How far into its tick the block's first frame is, in Q16 frames. */
static inline uint32_t jim_tick_phase(uint32_t tick_fraction, uint32_t frames_per_tick_q16)
{
    return jim_tick_mul_hi_round(tick_fraction, frames_per_tick_q16);
}

/* Frames from the block's first to the first frame of the next tick: 1 or more. It falls inside a block of `n` frames
 * when the result is below `n`. */
static inline uint32_t jim_tick_frames_to_next(uint32_t tick_fraction, uint32_t frames_per_tick_q16)
{
    const uint32_t phase = jim_tick_phase(tick_fraction, frames_per_tick_q16);
    const uint32_t left = phase < frames_per_tick_q16 ? frames_per_tick_q16 - phase : 1u;
    return (left + 0xFFFFu) >> 16;
}

/*
 * A module's reader of the clock, for a sequencer: the ticks that start in each block, at their frames, each reported
 * once whatever the block sizes. Without a host clock (config.clock null: no clock slot yet) it keeps its own, at 120
 * BPM, so a module plays the same before the clock slot exists.
 */
#define JIM_TICK_OWN_LENGTH 15052800u /* 120 BPM: 229.6875 frames a tick, Q16 */
typedef struct jim_tick_reader {
    uint32_t seen;      /* the last tick reported */
    uint32_t own_tick;  /* its own clock: the tick and the Q16 frames into it */
    uint32_t own_phase;
    uint8_t primed;     /* seen holds a tick */
} jim_tick_reader;

/* The ticks starting in this block of `frames` frames, given the clock at its first frame (the tick, and the Q16
 * frames into it: jim_tick_phase), up to `max`: their numbers in `ticks`, their frames (0..frames-1) in `at`, in
 * order. The first read reports nothing at frame 0 (the module wasn't listening when that tick began). Blocks up to
 * 15 ticks long (1,378 frames at 300 BPM); the host's are at most 512. */
static inline uint32_t jim_tick_read_at(jim_tick_reader *r, uint32_t tick, uint32_t phase, uint32_t length,
                                        uint32_t frames, uint32_t *ticks, uint32_t *at, uint32_t max)
{
    uint32_t n = 0;
    if (!r->primed) {
        r->primed = 1;
        r->seen = tick;
    }
    if (tick != r->seen && n < max) { /* a tick began between the last block's end and this block's first frame */
        ticks[n] = tick;
        at[n++] = 0;
        r->seen = tick;
    }
    for (uint32_t k = 1; n < max && k < 16u; k++) {
        const uint32_t left = k * length - phase; /* Q16 frames to tick + k: under 2^30 */
        const uint32_t frame = (left + 0xFFFFu) >> 16;
        if (frame >= frames) {
            break;
        }
        ticks[n] = tick + k;
        at[n++] = frame;
        r->seen = tick + k;
    }
    return n;
}

/* The same from the host's published clock (jim_clock's tick, tick_fraction and frames_per_tick_q16). */
static inline uint32_t jim_tick_read(jim_tick_reader *r, uint32_t tick, uint32_t tick_fraction,
                                     uint32_t frames_per_tick_q16, uint32_t frames, uint32_t *ticks, uint32_t *at,
                                     uint32_t max)
{
    return jim_tick_read_at(r, tick, jim_tick_phase(tick_fraction, frames_per_tick_q16), frames_per_tick_q16, frames,
                            ticks, at, max);
}

/* The same from its own 120 BPM clock, which it then moves on by `frames`. */
static inline uint32_t jim_tick_read_own(jim_tick_reader *r, uint32_t frames, uint32_t *ticks, uint32_t *at,
                                         uint32_t max)
{
    const uint32_t n = jim_tick_read_at(r, r->own_tick, r->own_phase, JIM_TICK_OWN_LENGTH, frames, ticks, at, max);
    for (uint32_t left = frames; left;) {
        const uint32_t step = left < 4096u ? left : 4096u;
        left -= step;
        r->own_phase += step << 16;
        while (r->own_phase >= JIM_TICK_OWN_LENGTH) {
            r->own_phase -= JIM_TICK_OWN_LENGTH;
            r->own_tick++;
        }
    }
    return n;
}

/* Where `tick` is on a sequencer's grid of swing pairs, so a sequence starting there is locked to the clock (the guide
 * 7.4: steps "related to the bars in tape mode"): `*pair_tick` the ticks into its pair (0 .. pair - 1), counted from
 * the bar's start, and the result the grid steps from the bar's start to the next step due at or after `tick` (a pair
 * is two steps: the first at its tick 0, the second at `swung`, 0 < swung < pair). `pair` divides 384, a 4/4 bar at 96
 * ticks a beat (every step length the sequencers have does: 2 x 96, 64, 48, 32, 24, 16, 12, 8): tick % 384 by a
 * multiply, then at most 24 subtractions; no division. */
static inline uint32_t jim_tick_grid_place(uint32_t tick, uint32_t pair, uint32_t swung, uint32_t *pair_tick)
{
    uint32_t pt = tick - (jim_tick_mul_hi(tick, 0xAAAAAAABu) >> 8) * 384u; /* tick / 3 / 128 */
    uint32_t steps = 0;
    while (pt >= pair) {
        pt -= pair;
        steps += 2u;
    }
    *pair_tick = pt;
    return steps + (pt == 0u ? 0u : pt <= swung ? 1u : 2u);
}

#endif
