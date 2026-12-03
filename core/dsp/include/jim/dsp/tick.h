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

#endif
