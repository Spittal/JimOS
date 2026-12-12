/*
 * Sine oscillator: 32-bit phase accumulator, 512-point Q15 table, linear
 * interpolation. Error against true sine is below 2^-14 (about -84 dBFS).
 *
 * Everything per-sample here is static inline so engines compile it into
 * their own loops. The block functions take and return the phase by value,
 * so it stays in a register and the compiler can turn the loop into a
 * Blackfin hardware loop.
 */
#ifndef JIM_DSP_OSC_SINE_H
#define JIM_DSP_OSC_SINE_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

/* One full cycle is 2^32 phase units; the phase wraps for free. */
typedef uint32_t jim_phase;

#define JIM_SINE_TABLE_BITS 9
#define JIM_SINE_TABLE_SIZE ((1 << JIM_SINE_TABLE_BITS) + 1)

/* Used by the inline functions below; call those, not this. */
extern const q15 jim_sine_table[JIM_SINE_TABLE_SIZE];

#define JIM_SINE_FRACTION_BITS 16
#define JIM_SINE_INDEX_SHIFT (32 - JIM_SINE_TABLE_BITS)
#define JIM_SINE_FRACTION_SHIFT (JIM_SINE_INDEX_SHIFT - JIM_SINE_FRACTION_BITS)

/* sin(2*pi*phase/2^32) in Q31. */
static inline q31 jim_sine_at(jim_phase phase)
{
    uint32_t index = phase >> JIM_SINE_INDEX_SHIFT;
    int32_t fraction = (int32_t)((phase >> JIM_SINE_FRACTION_SHIFT) & 0xFFFFu);
    int32_t a = jim_sine_table[index];
    int32_t b = jim_sine_table[index + 1];
    /* |b - a| <= 403 for this table, so the product fits 32 bits. */
    return (q31)(a * 65536 + (b - a) * fraction);
}

/*
 * q31_to_q15(jim_sine_at(phase)), computed directly.
 *
 * jim_sine_at is a*2^16 + d*f with |a| <= 32767, so adding the rounding
 * constant never saturates, and a*2^16 passes through the shift unchanged:
 * (a*2^16 + d*f + 2^15) >> 16 == a + ((d*f + 2^15) >> 16).
 * tests/test_osc_sine.c checks the identity on a sweep of every segment.
 */
static inline q15 jim_sine_q15_at(jim_phase phase)
{
    uint32_t index = phase >> JIM_SINE_INDEX_SHIFT;
    int32_t fraction = (int32_t)((phase >> JIM_SINE_FRACTION_SHIFT) & 0xFFFFu);
    int32_t a = jim_sine_table[index];
    int32_t b = jim_sine_table[index + 1];
    return (q15)(a + (((b - a) * fraction + 0x8000) >> 16));
}

/* Phase increment per sample for a MIDI note at 44.1 kHz (A4 = 440 Hz). */
uint32_t jim_note_to_increment(uint8_t note);

#endif
