/*
 * The oscillators: saw, triangle, sine and, as two saws, square and pulse, each added to a buffer. They are as an ideal
 * band-limited oscillator would be: every harmonic at its level to 16 kHz, and what isn't a harmonic 80 dB or more
 * below them (tests/test_osc.c).
 *
 * A plain saw or triangle is exact but where it jumps or turns, and those are what alias. So the plain wave is written, a
 * sum a sample, and around each jump (or corner) a correction is added: a band-limited step (or its integral) less the
 * plain one, 32 samples long, from a table. A low note costs hardly more than its ramp; each step costs about 160 cycles.
 *
 * The correction starts 16 samples before its step, so everything is written 16 samples late (0.36 ms), and a buffer
 * has JIM_OSC_TAIL samples past its end, which the next one starts with:
 *
 *     q31 buffer[FRAMES + JIM_OSC_TAIL];
 *     jim_osc_begin(buffer, tail, frames);             the last block's unfinished samples (0 at a note's start), then 0
 *     jim_saw_add(buffer, &osc, 0, level, frames);     a saw
 *     jim_saw_add(buffer, &osc, 0, level, frames);     a pulse: the saw, and
 *     jim_saw_add(buffer, &osc, width, -level, frames);   a second, `width` of a cycle on, taken away
 *     jim_osc_advance(&osc, frames);
 *     jim_osc_end(tail, buffer, frames);               buffer[0] to buffer[frames - 1] are finished; the rest kept
 *
 * `level` is -Q15_MAX to Q15_MAX, a quarter of full scale at the top, so oscillators can be summed. The output doesn't depend
 * on how the frames are split into calls.
 */
#ifndef JIM_DSP_OSC_H
#define JIM_DSP_OSC_H

#include "jim/dsp/fixed.h"
#include "jim/dsp/osc_sine.h" /* jim_phase */

#define JIM_OSC_TAIL 32

typedef struct jim_osc {
    jim_phase phase;
    uint32_t increment; /* 2^14 (0.17 Hz) to below 2^31 (half the sample rate) */
    uint32_t shift;     /* increment >> shift lies in [2^14, 2^15) */
    int32_t recip;      /* 2^30 / (increment >> shift), at most 2^16 */
} jim_osc;

/* Costs nothing when the increment hasn't changed. */
void jim_osc_tune(jim_osc *o, uint32_t increment);

static inline void jim_osc_advance(jim_osc *o, uint32_t frames)
{
    o->phase += o->increment * frames;
}

static inline void jim_osc_begin(q31 *restrict buffer, const q31 *restrict tail, uint32_t frames)
{
    for (uint32_t i = 0; i < JIM_OSC_TAIL; i++) {
        buffer[i] = tail[i];
    }
    for (uint32_t i = 0; i < frames; i++) {
        buffer[JIM_OSC_TAIL + i] = 0;
    }
}

static inline void jim_osc_end(q31 *restrict tail, const q31 *restrict buffer, uint32_t frames)
{
    for (uint32_t i = 0; i < JIM_OSC_TAIL; i++) {
        tail[i] = buffer[frames + i];
    }
}

/* `offset`: how far on in its cycle than the phase. The saw: -1 at 0 rising to +1. */
void jim_saw_add(q31 *restrict out, const jim_osc *o, uint32_t offset, q15 level, uint32_t frames);

/* In phase with each other: 0 at 0, +1 at a quarter, -1 at three quarters. */
void jim_triangle_add(q31 *restrict out, const jim_osc *o, uint32_t offset, q15 level, uint32_t frames);
void jim_sine_add(q31 *restrict out, const jim_osc *o, q15 level, uint32_t frames);

/*
 * Hard sync: the same waves, started again from phase 0 each time `master` starts a cycle, wherever they were. Each
 * restart is one more step (and, for the triangle, one more corner), as pure as the others. They return the phase after
 * the frames, the same from each, so that waves can be summed before it is kept:
 *
 *     jim_saw_sync_add(buffer, &slave, &master, 0, level, frames);
 *     slave.phase = jim_saw_sync_add(buffer, &slave, &master, width, -level, frames);   a synced pulse
 *     jim_osc_advance(&master, frames);
 */
jim_phase jim_saw_sync_add(q31 *restrict out, const jim_osc *o, const jim_osc *master, uint32_t offset, q15 level,
                           uint32_t frames);
jim_phase jim_triangle_sync_add(q31 *restrict out, const jim_osc *o, const jim_osc *master, uint32_t offset, q15 level,
                                uint32_t frames);

#endif
