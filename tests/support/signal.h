/*
 * The test signal: four seconds of stereo input for an effect's tests, the same bits on every machine.
 *
 * An effect's golden hash is this signal through the effect (the owner, 2026-12-12: no module's test links another
 * module). It is made for effects to have something to do, a section at a time:
 *
 *   frames            seconds   what                                                    peak
 *   0      .. 22050   0.0-0.5   a chord (C3 G3 C4 E4), three harmonics a note, spread   -9 dBFS
 *   22050  .. 44100   0.5-1.0   six bursts 83 ms apart, 46 ms each, left, right, both:  -6 dBFS
 *                               tones from C2 to C7, the last one noise (the echoes
 *                               and tails show in the gaps)
 *   44100  .. 66150   1.0-1.5   a quiet chord (A2 E3 A3 C4)                            -43 dBFS
 *   66150  .. 88200   1.5-2.0   loud: 55 Hz, 220 Hz and 1760 Hz together                -1 dBFS
 *   88200  .. 110250  2.0-2.5   a sweep, 110 Hz to 7 kHz: rising left, falling right   -10 dBFS
 *   110250 .. 132300  2.5-3.0   noise, each side its own, swelling and fading           -9 dBFS
 *   132300 .. 154350  3.0-3.5   a higher chord (F4 C5 F5 A5), spread the other way      -9 dBFS
 *   154350 .. 176400  3.5-4.0   silence
 *
 * and silence at every frame after those, for as long a tail as a test asks.
 *
 * Every frame is a function of its index alone (no state), so any block size and any starting place give the same
 * bits. Integer arithmetic only: 32-bit multiplies, shifts, the sine table and q31_mul_q15 (jim/dsp), whose results
 * are the same on the host and on the Blackfin; no division, no floating point, no 64-bit multiply. Nothing here
 * knows a module. tests/test_test_signal.c pins the signal's own hash: change the signal and every effect's golden
 * changes with it, so don't, unless that is the point.
 *
 * Header-only: each test program compiles its own copy.
 */
#ifndef JIM_TEST_SIGNAL_H
#define JIM_TEST_SIGNAL_H

#include <stdint.h>

#include "jim/dsp/fixed.h"
#include "jim/dsp/osc_sine.h"

#define JIM_TEST_SIGNAL_RATE 44100u
#define JIM_TEST_SIGNAL_SECTION 22050u                            /* each section: half a second */
#define JIM_TEST_SIGNAL_FRAMES (8u * JIM_TEST_SIGNAL_SECTION)     /* 4 s; silence after */

/* Where each section starts, for a test that measures one. */
#define JIM_TEST_SIGNAL_CHORD (0u * JIM_TEST_SIGNAL_SECTION)
#define JIM_TEST_SIGNAL_BURSTS (1u * JIM_TEST_SIGNAL_SECTION)
#define JIM_TEST_SIGNAL_QUIET (2u * JIM_TEST_SIGNAL_SECTION)
#define JIM_TEST_SIGNAL_LOUD (3u * JIM_TEST_SIGNAL_SECTION)
#define JIM_TEST_SIGNAL_SWEEP (4u * JIM_TEST_SIGNAL_SECTION)
#define JIM_TEST_SIGNAL_NOISE (5u * JIM_TEST_SIGNAL_SECTION)
#define JIM_TEST_SIGNAL_CHORD_HIGH (6u * JIM_TEST_SIGNAL_SECTION)
#define JIM_TEST_SIGNAL_SILENCE (7u * JIM_TEST_SIGNAL_SECTION)

#define JIM_TEST_SIGNAL_BURST_COUNT 6u
#define JIM_TEST_SIGNAL_BURST_SPACING 3675u /* 83 ms; six in the section */
#define JIM_TEST_SIGNAL_BURST_FRAMES 2048u  /* 46 ms */

/* A sustained section's level over its frames, Q15: up in 256 frames (5.8 ms), down in the last 1024 (23 ms). */
static inline q15 jim_test_signal_level(uint32_t m)
{
    if (m < 256u) {
        return (q15)(m << 7);
    }
    if (m > JIM_TEST_SIGNAL_SECTION - 1024u) {
        return (q15)((JIM_TEST_SIGNAL_SECTION - m) << 5);
    }
    return Q15_MAX;
}

/* A note's three harmonics at frame m, 1 + 1/2 + 1/3 (Q15 units, within +-60076). */
static inline int32_t jim_test_signal_voice(uint32_t increment, uint32_t m)
{
    uint32_t phase = increment * m;
    int32_t second = jim_sine_q15_at(phase * 2u), third = jim_sine_q15_at(phase * 3u);
    return jim_sine_q15_at(phase) + (second >> 1) + ((third * 10923) >> 15);
}

/* Four notes at frame m of a section, each with its level on either side (Q15); the two sides in Q31. The levels of a
 * side add up to 8920 at most: 60076 x 8920 is under 2^29, so the sum can't reach half of full scale. */
static inline void jim_test_signal_chord(const uint8_t notes[4], const int16_t level_l[4], const int16_t level_r[4],
                                         uint32_t m, q31 *left, q31 *right)
{
    int32_t l = 0, r = 0;
    for (int i = 0; i < 4; i++) {
        int32_t v = jim_test_signal_voice(jim_note_to_increment(notes[i]), m);
        l += v * level_l[i];
        r += v * level_r[i];
    }
    q15 level = jim_test_signal_level(m);
    *left = q31_mul_q15(l * 2, level);
    *right = q31_mul_q15(r * 2, level);
}

/* White noise from the frame's index alone, Q15: a 32-bit mixing function (multiply, shift, exclusive or), so any
 * frame's value is had without the ones before it. */
static inline int32_t jim_test_signal_noise(uint32_t index)
{
    uint32_t h = index * 2654435761u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    h *= 3266489917u;
    h ^= h >> 16;
    return (int32_t)h >> 16;
}

/* One frame of the signal. */
static inline void jim_test_signal_frame(uint32_t n, q31 *left, q31 *right)
{
    static const uint8_t chord[4] = { 48, 55, 60, 64 };
    static const uint8_t quiet[4] = { 45, 52, 57, 60 };
    static const uint8_t high[4] = { 65, 72, 77, 81 };
    static const int16_t wide_a[4] = { 3570, 2400, 1440, 640 }, wide_b[4] = { 640, 1440, 2400, 3570 };
    static const int16_t soft_a[4] = { 70, 50, 30, 20 }, soft_b[4] = { 20, 30, 50, 70 };
    /* The bursts: a note (0: noise) and which sides. */
    static const uint8_t burst_note[JIM_TEST_SIGNAL_BURST_COUNT] = { 36, 96, 60, 84, 48, 0 };
    static const uint8_t burst_side[JIM_TEST_SIGNAL_BURST_COUNT] = { 1, 2, 3, 2, 1, 3 }; /* 1 left, 2 right */

    *left = *right = 0;
    if (n >= JIM_TEST_SIGNAL_SILENCE) {
        return;
    }
    if (n < JIM_TEST_SIGNAL_BURSTS) {
        jim_test_signal_chord(chord, wide_a, wide_b, n, left, right);
    } else if (n < JIM_TEST_SIGNAL_QUIET) {
        uint32_t m = n - JIM_TEST_SIGNAL_BURSTS, burst = 0;
        while (m >= JIM_TEST_SIGNAL_BURST_SPACING) {
            m -= JIM_TEST_SIGNAL_BURST_SPACING;
            burst++;
        }
        if (m < JIM_TEST_SIGNAL_BURST_FRAMES) {
            /* The level falls as a square from a half to nothing: (2048 - m)^2 / 256, at most 16384. */
            int32_t fall = (int32_t)(JIM_TEST_SIGNAL_BURST_FRAMES - m);
            int32_t level = (fall * fall) >> 8;
            q31 l, r;
            if (burst_note[burst] != 0) {
                l = r = jim_sine_q15_at(jim_note_to_increment(burst_note[burst]) * m) * level * 2;
            } else {
                l = jim_test_signal_noise(2u * n) * level; /* noise peaks at a quarter */
                r = jim_test_signal_noise(2u * n + 1u) * level;
            }
            *left = (burst_side[burst] & 1u) ? l : 0;
            *right = (burst_side[burst] & 2u) ? r : 0;
        }
    } else if (n < JIM_TEST_SIGNAL_LOUD) {
        jim_test_signal_chord(quiet, soft_a, soft_b, n - JIM_TEST_SIGNAL_QUIET, left, right);
    } else if (n < JIM_TEST_SIGNAL_SWEEP) {
        /* 55 Hz at 0.6, then 0.25 and 0.12 of 220 Hz and 1760 Hz, the other way round on the right: 0.97 at most. */
        uint32_t m = n - JIM_TEST_SIGNAL_LOUD;
        int32_t low = jim_sine_q15_at(jim_note_to_increment(33) * m);
        int32_t mid = jim_sine_q15_at(jim_note_to_increment(57) * m);
        int32_t top = jim_sine_q15_at(jim_note_to_increment(93) * m);
        q15 level = jim_test_signal_level(m);
        *left = q31_mul_q15((low * 19661 + mid * 8192 + top * 3932) * 2, level);
        *right = q31_mul_q15((low * 19661 + mid * 3932 + top * 8192) * 2, level);
    } else if (n < JIM_TEST_SIGNAL_NOISE) {
        /* A linear sweep: the phase after m frames is first x m + step x m (m - 1) / 2, in 2^-32 of a cycle (it wraps,
         * as a phase does). 110 Hz at the start, 30610 more a frame: 7040 Hz at the end. */
        uint32_t m = n - JIM_TEST_SIGNAL_SWEEP;
        uint32_t back = JIM_TEST_SIGNAL_SECTION - 1u - m;
        q15 level = jim_test_signal_level(m);
        int32_t up = jim_sine_q15_at(10713378u * m + 15305u * (m * (m - 1u)));
        int32_t down = jim_sine_q15_at(10713378u * back + 15305u * (back * (back - 1u)));
        *left = q31_mul_q15(up * 9830 * 2, level); /* 0.3 */
        *right = q31_mul_q15(down * 9830 * 2, level);
    } else if (n < JIM_TEST_SIGNAL_CHORD_HIGH) {
        /* The level rises to 11025 / 32768 at the middle and falls again. */
        uint32_t m = n - JIM_TEST_SIGNAL_NOISE;
        int32_t level = (int32_t)(m < JIM_TEST_SIGNAL_SECTION / 2u ? m : JIM_TEST_SIGNAL_SECTION - m);
        *left = jim_test_signal_noise(2u * n) * level * 2;
        *right = jim_test_signal_noise(2u * n + 1u) * level * 2;
    } else {
        jim_test_signal_chord(high, wide_b, wide_a, n - JIM_TEST_SIGNAL_CHORD_HIGH, left, right);
    }
}

/* `frames` frames of the signal from frame `position` on, into left and right. */
static inline void jim_test_signal(uint32_t position, q31 *left, q31 *right, uint32_t frames)
{
    for (uint32_t n = 0; n < frames; n++) {
        jim_test_signal_frame(position + n, &left[n], &right[n]);
    }
}

#endif
