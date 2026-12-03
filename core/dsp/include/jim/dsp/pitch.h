/*
 * Pitch to phase increment, in 1/256 semitone steps.
 *
 * A pitch is a MIDI note times 256 plus a fraction: 60 * 256 is middle C, and one step is 0.39 cents. It is the
 * unit the state-variable filter's cutoff uses too (jim_svf_design). Glide, bend, unison detune and a sampler's
 * transposition all land here.
 *
 * Exact definition: with p clamped to 0..JIM_PITCH_MAX, n = p >> 8, k = p & 255, inc = jim_note_increment[n] (the
 * note table, A4 = 440 Hz), C = jim_pitch_coarse[k >> 4] = round(2^((k >> 4)/192) * 2^15),
 * D = jim_pitch_fine[k & 15] = round(2^((k & 15)/3072) * 2^15) and F = (C * D + 2^14) >> 15,
 *     jim_pitch_increment(p) = ((inc >> 16) * F << 1) + (((inc & 0xFFFF) * F) >> 15)
 * which is floor(inc * F / 2^15) exactly, in 32-bit arithmetic (tests/test_voice.c sweeps every pitch against the
 * 64-bit product, and checks the result is within 0.1 cent of 440 * 2^((p/256 - 69)/12)). Two 16-entry tables
 * rather than one of 256: 64 bytes of L1 instead of 512.
 */
#ifndef JIM_DSP_PITCH_H
#define JIM_DSP_PITCH_H

#include <stdint.h>

#define JIM_PITCH_SEMITONE 256
#define JIM_PITCH_MAX (127 * JIM_PITCH_SEMITONE) /* G9, about 12.5 kHz: the note table's top */

/* The tables it reads (generated, tools/gen_tables.py): declared here so the function inlines on the control path. */
extern const uint32_t jim_note_increment[128];
extern const uint16_t jim_pitch_coarse[16];
extern const uint16_t jim_pitch_fine[16];

static inline uint32_t jim_pitch_increment(int32_t pitch)
{
    if (pitch < 0) {
        pitch = 0;
    } else if (pitch > JIM_PITCH_MAX) {
        pitch = JIM_PITCH_MAX;
    }
    const uint32_t inc = jim_note_increment[(uint32_t)pitch >> 8];
    const uint32_t f = ((uint32_t)jim_pitch_coarse[((uint32_t)pitch >> 4) & 15u] * jim_pitch_fine[(uint32_t)pitch & 15u]
                        + (1u << 14)) >> 15;
    /* inc < 2^31 (note 127 is 1.22e9), so (inc >> 16) * f < 2^15 * 2^16 and the doubling fits. */
    return (((inc >> 16) * f) << 1) + (((inc & 0xFFFFu) * f) >> 15);
}

#endif
