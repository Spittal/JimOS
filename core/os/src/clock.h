/*
 * The clock's tick counting (ADR 0009; docs/plans/m5-time.md): what the audio path keeps so every module reads one
 * tempo (jim_clock, jim/module.h). 96 ticks a beat (JIM_PPQN).
 *
 * The counter keeps the position inside the current tick exactly, in Q16 frames, and a tick lasts
 * `frames_per_tick_q16`: at 120 BPM 229.6875 frames, exactly, so a 4/4 bar is 88,200 frames, the tape's bar today.
 * At other tempos the tick's length is rounded to 1/65536 of a frame (a tempo off by under 10^-7); every module
 * reads the same length, so nothing drifts against anything else.
 *
 * Who calls what:
 *   main loop    jim_clock_init once; jim_clock_follow every pass with the state's tempo and rate (ADR 0012): a new
 *                tempo's or rate's divisions are done here and posted to the audio path.
 *   audio path   before each chunk (at most JIM_CLOCK_CHUNK_MAX frames), jim_clock_publish: it takes a posted tempo
 *                and fills the jim_clock the state's transport carries (meter and running set by the caller from the
 *                state first); after the chunk, jim_clock_advance by its frames. No division, no 64-bit arithmetic.
 *
 * Heard and grid (ADR 0012, the owner's OP-1 rule): ticks run at the tempo times the rate (the tape's speed), so the
 * click and the sequencers follow the tape; the grid is the tempo's tick at rate 1, in frames as recorded: where the
 * tape's bars are, and what jim_clock_locate counts in.
 *
 * A tempo change keeps the position inside the tick (as a fraction) and the tick count: the beat never jumps.
 */
#ifndef JIM_OS_CLOCK_H
#define JIM_OS_CLOCK_H

#include <stdint.h>

#include "jim/module.h"

#define JIM_CLOCK_BPM_MIN 4000u  /* 40 BPM, x100 (the owner, ADR 0009) */
#define JIM_CLOCK_BPM_MAX 30000u /* 300 BPM: a tick is 91.875 frames, so a chunk of 64 holds at most one tick's start */
#define JIM_CLOCK_BPM_START 12000u
#define JIM_CLOCK_CHUNK_MAX 64u  /* frames between publishes for the one-tick promise (audio.c's CHUNK) */

typedef struct jim_clock_rate {
    uint32_t frames_per_tick_q16; /* heard */
    uint32_t recip; /* 2^54 / frames_per_tick_q16, for the published fraction by a multiply */
    uint16_t bpm_x100; /* heard */
    uint32_t grid_q16; /* the tempo's tick at rate 1 */
    uint32_t grid_recip; /* 2^54 / grid_q16 */
} jim_clock_rate;

typedef struct jim_clock_counter {
    jim_clock pub;       /* what modules read: filled by jim_clock_publish */
    uint32_t tick;
    uint32_t phase;      /* Q16 frames into the tick: 0 <= phase < rate.frames_per_tick_q16 */
    jim_clock_rate rate; /* the audio path's */
    /* The main loop's posts: it writes posted[(seq + 1) & 1], then seq; the audio path reads posted[seq & 1]. Two
     * slots, so a post never overwrites the one the audio path may be reading (it interrupts the main loop). */
    jim_clock_rate posted[2];
    volatile uint32_t posted_seq;
    uint32_t applied_seq;
    volatile uint8_t beats_per_bar, running;
    uint16_t followed_tempo; /* the last tempo and rate the main loop posted */
    uint32_t followed_rate;
} jim_clock_counter;

/* Main loop. */
void jim_clock_init(jim_clock_counter *c, uint16_t bpm_x100, uint8_t beats_per_bar);
/* A new tempo (clamped to 40-300 BPM) at rate 1, taken by the audio path at its next publish. */
void jim_clock_set_tempo(jim_clock_counter *c, uint16_t bpm_x100);
/* The state's tempo and rate (Q16, 32768-131072), posted if either changed: heard at tempo x rate. Every main-loop
 * pass. */
void jim_clock_follow(jim_clock_counter *c, uint16_t tempo_x100, uint32_t rate_q16);
/* The rate for a tempo, as jim_clock_set_tempo posts it: the division, done here. */
jim_clock_rate jim_clock_rate_for(uint16_t bpm_x100);
/* Heard at tempo x rate, the grid at the tempo. */
jim_clock_rate jim_clock_rate_at(uint16_t tempo_x100, uint32_t rate_q16);

/* Audio path. */
const jim_clock *jim_clock_publish(jim_clock_counter *c);
void jim_clock_advance(jim_clock_counter *c, uint32_t frames);
/* The clock moved to `frames` (at rate 1: as recorded) from its start, on the grid: the tick that frame is in, and as
 * far into it, to a 256th of a frame (a LOCATE: the tape's head). Before a publish. Multiplies only; `frames` up to
 * JIM_CLOCK_LOCATE_MAX (the tape's six minutes are 15,876,000), past it nothing changes. */
#define JIM_CLOCK_LOCATE_MAX 16000000u
void jim_clock_locate(jim_clock_counter *c, uint32_t frames);

/* The counter's published clock (copied into the state's transport by the audio path): valid for its life. */
static inline const jim_clock *jim_clock_public(const jim_clock_counter *c)
{
    return &c->pub;
}

#endif
