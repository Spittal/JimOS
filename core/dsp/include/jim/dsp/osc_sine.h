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

/*
 * out[n] = jim_sine_q15_at(phase + n * increment) for n < frames.
 * Returns the phase after the block.
 */
static inline jim_phase jim_sine_block_q15(q15 *restrict out, jim_phase phase,
                                           uint32_t increment, uint32_t frames)
{
    for (uint32_t n = 0; n < frames; n++) {
        out[n] = jim_sine_q15_at(phase);
        phase += increment;
    }
    return phase;
}

/*
 * Mix a sine at a constant gain into an accumulator:
 *   acc[n] += q15_mul_q31(jim_sine_q15_at(phase + n * increment), gain) >> shift
 * for n < frames, with shift in 0..31. The addition wraps; the caller
 * provides headroom with `shift`. Returns the phase after the block.
 *
 * jim_sine_mix_block_portable is the specification. On Blackfin,
 * jim_sine_mix_block calls a hand-scheduled kernel (src/bfin/sine_mix.S)
 * that tests/test_osc_sine.c proves equal to it, in the simulator.
 */
static inline jim_phase jim_sine_mix_block_portable(q31 *restrict acc, jim_phase phase,
                                                    uint32_t increment, q15 gain,
                                                    unsigned shift, uint32_t frames)
{
    jim_phase p = phase;
    for (uint32_t n = 0; n < frames; n++) {
        q31 sample = q15_mul_q31(jim_sine_q15_at(p), gain) >> shift;
        acc[n] = (q31)((uint32_t)acc[n] + (uint32_t)sample);
        p += increment;
    }
    /* Computed, not carried out of the loop: keeps GCC from adding a counter. */
    return phase + increment * frames;
}

#if JIM_DSP_BFIN_FAST_PATHS
jim_phase jim_sine_mix_block_bfin(q31 *acc, jim_phase phase, uint32_t increment, q15 gain,
                                  unsigned shift, uint32_t frames);
#endif

static inline jim_phase jim_sine_mix_block(q31 *restrict acc, jim_phase phase, uint32_t increment,
                                           q15 gain, unsigned shift, uint32_t frames)
{
#if JIM_DSP_BFIN_FAST_PATHS
    return jim_sine_mix_block_bfin(acc, phase, increment, gain, shift, frames);
#else
    return jim_sine_mix_block_portable(acc, phase, increment, gain, shift, frames);
#endif
}

/* Phase increment per sample for a MIDI note at 44.1 kHz (A4 = 440 Hz). */
uint32_t jim_note_to_increment(uint8_t note);

#endif
