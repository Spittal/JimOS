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
 *     q31 buffer[FRAMES + JIM_OSC_TAIL];               the first JIM_OSC_TAIL from the last block (0 at a note's start),
 *                                                      the rest 0
 *     jim_saw_add(buffer, &osc, 0, level, frames);     a saw
 *     jim_saw_add(buffer, &osc, 0, level, frames);     a pulse: the saw, and
 *     jim_saw_add(buffer, &osc, width, -level, frames);   a second, `width` of a cycle on, taken away
 *     jim_osc_advance(&osc, frames);
 *     ... buffer[0] to buffer[frames - 1] are finished; keep the JIM_OSC_TAIL after them ...
 *
 * `level` is -Q15_MAX to Q15_MAX, a quarter of full scale at the top, so oscillators can be summed. The output doesn't depend
 * on how the frames are split into calls.
 */
#ifndef JIM_DSP_OSC_H
#define JIM_DSP_OSC_H

#include "jim/dsp/osc_blep.h" /* jim_blep_norm */

#define JIM_OSC_TAIL 32

typedef struct jim_osc {
    jim_phase phase;
    uint32_t increment; /* 2^14 (0.17 Hz) to below 2^31 (half the sample rate) */
    jim_blep_norm norm; /* 1 / increment */
} jim_osc;

static inline void jim_osc_tune(jim_osc *o, uint32_t increment)
{
    o->increment = increment;
    o->norm = jim_blep_norm_for(increment);
}

static inline void jim_osc_advance(jim_osc *o, uint32_t frames)
{
    o->phase += o->increment * frames;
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
