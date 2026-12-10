/*
 * E326: per-note expression in an instrument on the shared voices (docs/modules.md, "Per-note expression"): a note
 * with an id, pressed, swells. For a module's own test: its state initialised as the test does (a sample recorded,
 * for one that plays samples), then jim_test_pressure_swells. Header-only, so each module's test program has it.
 */
#ifndef JIM_TEST_EXPRESSION_H
#define JIM_TEST_EXPRESSION_H

#include "jim/module.h"
#include "support/test.h"

#define JIM_TEST_EXPRESSION_BLOCK 32u

/* The loudest sample (either side) over `blocks` blocks of 32 frames. */
static inline q31 jim_test_expression_peak(const jim_module *m, void *state, unsigned blocks)
{
    q31 l[JIM_TEST_EXPRESSION_BLOCK], r[JIM_TEST_EXPRESSION_BLOCK], peak = 0;
    for (unsigned b = 0; b < blocks; b++) {
        m->process(state, 0, 0, l, r, JIM_TEST_EXPRESSION_BLOCK);
        for (unsigned i = 0; i < JIM_TEST_EXPRESSION_BLOCK; i++) {
            const q31 a = l[i] < 0 ? -(l[i] + 1) : l[i], b2 = r[i] < 0 ? -(r[i] + 1) : r[i];
            peak = a > peak ? a : peak;
            peak = b2 > peak ? b2 : peak;
        }
    }
    return peak;
}

static inline void jim_test_expression_send(const jim_module *m, void *state, uint8_t type, uint8_t note,
                                            uint8_t velocity, uint8_t param, q15 value)
{
    const jim_event e = { .type = type, .note = note, .velocity = velocity, .param = param, .value = value };
    m->handle_event(state, &e);
}

/* A note (id 7) held: its pressure at none, then full, then none again, each for 218 ms, the peak of each's
 * last 50 ms measured. With the play style's pressure at `level` (the default) a note's level goes from a quarter
 * to all of it (12 dB): the full one must be more than half again the louder unpressed one. The peaks
 * through `peaks` (none, full, none again) for the test to say. 1: it swells. */
static inline int jim_test_pressure_swells(const jim_module *m, void *state, uint8_t note, q31 peaks[3])
{
    enum { ID = 7, SETTLE = 300, MEASURE = 69 }; /* blocks: 218 ms, the last 50 ms of it measured */
    jim_test_expression_send(m, state, JIM_EVENT_NOTE_ON, note, 100, 0, ID);
    (void)jim_test_expression_peak(m, state, SETTLE); /* past the attack, into the decay */
    static const q15 pressure[3] = { 0, Q15_MAX, 0 };
    for (unsigned k = 0; k < 3u; k++) {
        jim_test_expression_send(m, state, JIM_EVENT_EXPRESSION, note, ID, JIM_EXPRESS_PRESSURE, pressure[k]);
        (void)jim_test_expression_peak(m, state, SETTLE - MEASURE);
        peaks[k] = jim_test_expression_peak(m, state, MEASURE);
    }
    jim_test_expression_send(m, state, JIM_EVENT_NOTE_OFF, note, 0, 0, ID);
    test_print(m->name);
    test_print(": a note's peak unpressed, pressed, unpressed (of 2^31): ");
    for (unsigned k = 0; k < 3u; k++) {
        test_print_int(peaks[k]);
        test_print(k < 2u ? ", " : "\n");
    }
    const q31 soft = peaks[0] > peaks[2] ? peaks[0] : peaks[2];
    return peaks[0] > 0 && peaks[1] > soft + soft / 2;
}

/* The sound's movement over `blocks` blocks: the sum of |x[n] - x[n-1]| of the left side, in 2^-16 of full scale
 * (more of it in a sound of the same level: brighter). */
static inline uint32_t jim_test_expression_motion(const jim_module *m, void *state, unsigned blocks)
{
    q31 l[JIM_TEST_EXPRESSION_BLOCK], r[JIM_TEST_EXPRESSION_BLOCK], last = 0;
    uint32_t sum = 0;
    for (unsigned b = 0; b < blocks; b++) {
        m->process(state, 0, 0, l, r, JIM_TEST_EXPRESSION_BLOCK);
        for (unsigned i = 0; i < JIM_TEST_EXPRESSION_BLOCK; i++) {
            const int32_t d = (l[i] >> 16) - (last >> 16);
            sum += (uint32_t)(d < 0 ? -d : d);
            last = l[i];
        }
    }
    return sum;
}

/* A note (id 7) held: its timbre (MPE's controller 74) at none, then all: an instrument that hears it as brightness
 * moves more at the second (more than half again). The two through `motion`. 1: brighter. */
static inline int jim_test_timbre_brightens(const jim_module *m, void *state, uint8_t note, uint32_t motion[2])
{
    enum { ID = 7, SETTLE = 300, MEASURE = 69 };
    jim_test_expression_send(m, state, JIM_EVENT_NOTE_ON, note, 100, 0, ID);
    (void)jim_test_expression_peak(m, state, SETTLE);
    static const q15 timbre[2] = { 0, Q15_MAX };
    for (unsigned k = 0; k < 2u; k++) {
        jim_test_expression_send(m, state, JIM_EVENT_EXPRESSION, note, ID, JIM_EXPRESS_TIMBRE, timbre[k]);
        (void)jim_test_expression_peak(m, state, SETTLE - MEASURE);
        motion[k] = jim_test_expression_motion(m, state, MEASURE);
    }
    jim_test_expression_send(m, state, JIM_EVENT_NOTE_OFF, note, 0, 0, ID);
    test_print(m->name);
    test_print(": a note's motion, timbre none and all: ");
    test_print_int(motion[0]);
    test_print(", ");
    test_print_int(motion[1]);
    test_print("\n");
    return motion[0] > 0 && motion[1] > motion[0] + motion[0] / 2;
}

#endif
