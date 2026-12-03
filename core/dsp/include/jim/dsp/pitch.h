/*
 * Pitch to phase increment, in 1/256 semitone steps.
 *
 * A pitch is a MIDI note times 256 plus a fraction: 60 * 256 is middle C, and one step is 0.39 cents. It is the
 * unit the state-variable filter's cutoff uses too (jim_svf_design). Glide, bend, unison detune and a sampler's
 * transposition all land here.
 *
 * Exact definition: with p clamped to 0..JIM_PITCH_MAX, n = p >> 8, k = p & 255, inc = jim_note_increment[n] (the
 * note table, A4 = 440 Hz) and F = jim_pitch_fraction[k] = round(2^(k/3072) * 2^15),
 *     jim_pitch_increment(p) = ((inc >> 16) * F << 1) + (((inc & 0xFFFF) * F) >> 15)
 * which is floor(inc * F / 2^15) exactly, in 32-bit arithmetic (tests/test_voice.c sweeps every pitch against the
 * 64-bit product, and checks the result is within 0.03 cents of 440 * 2^((p/256 - 69)/12)).
 */
#ifndef JIM_DSP_PITCH_H
#define JIM_DSP_PITCH_H

#include <stdint.h>

#define JIM_PITCH_SEMITONE 256
#define JIM_PITCH_MAX (127 * JIM_PITCH_SEMITONE) /* G9, about 12.5 kHz: the note table's top */

uint32_t jim_pitch_increment(int32_t pitch);

#endif
