/*
 * A ring of 32-bit words: a delay line in a module's memory (its bulk, SDRAM on the unit), read and written in bursts.
 *
 * The ring holds the last `length` words written. `head` is where the next one goes. A module reads a run of
 * consecutive words some way behind the head into fast memory, works there, and writes its results back as one run:
 * consecutive accesses keep an SDRAM row open, where a word at a time from several lines would open a row each time
 * (E103). Since E103 such bursts are only slow, never a danger to the picture.
 *
 * Exact semantics (no arithmetic on the words: they are copied, whatever they hold):
 *   jim_ring_get(r, back, out, count)   out[i] = data[(head - back + i) mod length], i < count
 *                                       requires 1 <= back <= length and count <= length. With count <= back, out[i]
 *                                       is the word written (back - i) writes ago (or 0, if never written: the ring
 *                                       starts as its memory does, zeroed by the host).
 *   jim_ring_put(r, in, count)          data[(head + i) mod length] = in[i], i < count; then head += count (mod length)
 *                                       requires count <= length.
 *
 * A delay of D whole frames, read for a block of n frames before that block is written, needs D >= n: then every word
 * it reads was written by an earlier block.
 * No division: the wrap is a compare.
 */
#ifndef JIM_DSP_RING_H
#define JIM_DSP_RING_H

#include "jim/dsp/fixed.h"

typedef struct jim_ring {
    int32_t *data;
    uint32_t length; /* words; at least 1 */
    uint32_t head;   /* 0..length-1: where the next word goes */
} jim_ring;

static inline void jim_ring_init(jim_ring *r, int32_t *data, uint32_t length)
{
    r->data = data;
    r->length = length;
    r->head = 0;
}

static inline void jim_ring_get(const jim_ring *r, uint32_t back, int32_t *out, uint32_t count)
{
    uint32_t at = r->head >= back ? r->head - back : r->head + r->length - back;
    uint32_t first = r->length - at; /* words before the wrap */
    first = count < first ? count : first;
    const int32_t *from = r->data + at;
#pragma GCC unroll 1 /* short runs (a sub-block): kept a hardware loop, not peeled into a chain of tests */
    for (uint32_t i = 0; i < first; i++) {
        out[i] = from[i];
    }
#pragma GCC unroll 1
    for (uint32_t i = first; i < count; i++) {
        out[i] = r->data[i - first];
    }
}

static inline void jim_ring_put(jim_ring *r, const int32_t *in, uint32_t count)
{
    uint32_t first = r->length - r->head;
    first = count < first ? count : first;
    int32_t *to = r->data + r->head;
#pragma GCC unroll 1
    for (uint32_t i = 0; i < first; i++) {
        to[i] = in[i];
    }
#pragma GCC unroll 1
    for (uint32_t i = first; i < count; i++) {
        r->data[i - first] = in[i];
    }
    uint32_t head = r->head + count;
    r->head = head >= r->length ? head - r->length : head;
}

/*
 * A delay that moves, or falls between two words: frames in Q12 (4096 a frame), a block of n frames at a time. The run
 * of words the block needs is read in one burst, then each frame's two are crossfaded:
 *
 *     jim_ring_span(&s->ring, delay[0] >> 12, delay[n - 1] >> 12, burst, n, BURST);
 *     for (uint32_t i = 0; i < n; i++) { out[i] = jim_ring_at(burst, delay[0] >> 12, delay[i], i); }
 *
 * The delay changes by less than a frame a frame, one way in a block. `burst` holds n + 1 words, and one more for each
 * frame the delay falls by; never more than `most` are read. A straight line between words dulls what is between them:
 * 2.4 dB at 10 kHz half way.
 */
static inline void jim_ring_span(const jim_ring *r, uint32_t first, uint32_t last, int32_t *burst, uint32_t n,
                                 uint32_t most)
{
    const uint32_t count = n + first - last + 1u;
    jim_ring_get(r, first + 1u, burst, count < most ? count : most);
}

JIM_INLINE q31 jim_ring_at(const int32_t *burst, uint32_t first, uint32_t delay, uint32_t i)
{
    const int32_t *older = burst + (first - (delay >> 12) + i);
    return q31_crossfade(older[1], older[0], (q31)((delay & 4095u) << 19));
}

#endif
