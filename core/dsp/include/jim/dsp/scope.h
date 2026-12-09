/*
 * A scope's capture (E212): the sound heard as a ring of columns, each the lowest and highest sample of a run of
 * frames, for a scrolling min/max waveform (the input pages' top row). Fed from process(), read by the drawing in the
 * main loop: a column is written whole before `head` moves past it, and a reader that races the writer sees at worst one
 * column half new, harmless in a picture.
 *
 * Exact semantics:
 *   jim_scope_init(s, frames)   every column 0, head 0, `frames` (1 or more) frames a column
 *   jim_scope_feed(s, l, r, n)  for each frame f in order: the column being gathered takes min and max of l[f] and r[f]
 *                               (a null l or r reads as 0, both channels); once it holds `frames` frames it is stored:
 *                               hi[head mod JIM_SCOPE_COLUMNS] = max >> 16, lo[...] = min >> 16 (arithmetic shift:
 *                               floor to Q15), then head += 1 and the next column starts empty.
 *   jim_scope_peak(s)           the largest |lo| or |hi| over the ring's columns (0..32768)
 * The result depends only on the frames fed, never on how they were split into calls (the frame count is in the state).
 * No arithmetic beyond compares and a shift.
 */
#ifndef JIM_DSP_SCOPE_H
#define JIM_DSP_SCOPE_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

#define JIM_SCOPE_COLUMNS 64u /* a power of two */

typedef struct jim_scope {
    int16_t lo[JIM_SCOPE_COLUMNS], hi[JIM_SCOPE_COLUMNS]; /* Q15: each column's lowest and highest sample */
    volatile uint32_t head; /* columns stored so far: the newest is (head - 1) mod JIM_SCOPE_COLUMNS */
    uint32_t frames;        /* frames a column */
    uint32_t count;         /* frames in the column being gathered */
    q31 min, max;           /* the column being gathered (valid once count > 0) */
} jim_scope;

static inline void jim_scope_init(jim_scope *s, uint32_t frames)
{
    for (uint32_t i = 0; i < JIM_SCOPE_COLUMNS; i++) {
        s->lo[i] = 0;
        s->hi[i] = 0;
    }
    s->head = 0;
    s->frames = frames ? frames : 1u;
    s->count = 0;
    s->min = 0;
    s->max = 0;
}

static inline void jim_scope_feed(jim_scope *s, const q31 *l, const q31 *r, uint32_t n)
{
    q31 lo = s->min, hi = s->max;
    uint32_t count = s->count;
    for (uint32_t f = 0; f < n; f++) {
        const q31 a = l ? l[f] : 0, b = r ? r[f] : 0;
        const q31 small = a < b ? a : b, big = a < b ? b : a;
        if (count == 0u) {
            lo = small;
            hi = big;
        } else {
            lo = small < lo ? small : lo;
            hi = big > hi ? big : hi;
        }
        if (++count == s->frames) {
            const uint32_t at = s->head & (JIM_SCOPE_COLUMNS - 1u);
            s->lo[at] = (int16_t)(lo >> 16);
            s->hi[at] = (int16_t)(hi >> 16);
            __asm__ volatile("" ::: "memory"); /* the column written before the head moves past it */
            s->head = s->head + 1u;
            count = 0;
        }
    }
    s->min = lo;
    s->max = hi;
    s->count = count;
}

static inline int32_t jim_scope_peak(const jim_scope *s)
{
    /* lo <= hi in every column, so the larger magnitude is max(-lo, hi): no abs (Blackfin GCC turned a 16-bit value's
     * abs into a saturating one, 32767 for -32768) */
    int32_t peak = 0;
    for (uint32_t i = 0; i < JIM_SCOPE_COLUMNS; i++) {
        const int32_t a = -(int32_t)s->lo[i], b = s->hi[i];
        peak = a > peak ? a : peak;
        peak = b > peak ? b : peak;
    }
    return peak;
}

#endif
