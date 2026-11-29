/*
 * Sine oscillator: 32-bit phase accumulator, 512-point Q15 table, linear
 * interpolation. Error against true sine is below 2^-14 (about -84 dBFS).
 */
#ifndef JIM_DSP_OSC_SINE_H
#define JIM_DSP_OSC_SINE_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

/* One full cycle is 2^32 phase units; the phase wraps for free. */
typedef uint32_t jim_phase;

/* sin(2*pi*phase/2^32) in Q31. */
q31 jim_sine_at(jim_phase phase);

/* Phase increment per sample for a MIDI note at 44.1 kHz (A4 = 440 Hz). */
uint32_t jim_note_to_increment(uint8_t note);

#endif
