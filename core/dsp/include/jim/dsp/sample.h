/*
 * A sample reader (the Sampler lane, ADR 0009): a head moving through 16-bit mono audio at any speed, forwards or
 * backwards, its output linearly interpolated, times a gain ramp, added into a Q31 mix. One copy for every engine that
 * plays recordings (the sampler, the drum sampler), so the audio path's L1 holds it once.
 *
 * The head's position is index + fraction / 2^32 frames, its step per output frame step_whole + step_fraction / 2^32
 * (negative steps have a negative step_whole and a fraction counting up from it: -1.25 is -2 + 0.75). No 64-bit
 * arithmetic: the fraction's carry goes into the index.
 *
 * Exact semantics of one output frame, at index i and fraction f (tests/test_sample.c checks them against a 64-bit
 * reference, on the host and in the Blackfin simulator):
 *     x   = data[i] + floor((data[i+1] - data[i]) * (f >> 17) / 2^15)     an int16: between the two samples
 *     g   = gain >> 16                                                     Q15
 *     mix = q31_add_sat(mix, q15_mul_q31(x, g))
 *     gain += gain_step; (index, fraction) += (step_whole, step_fraction)
 * A frame is made only while the head is inside its limit: forwards (step_whole >= 0) while index < limit, backwards
 * while index >= limit. The caller keeps data[index + 1] readable for every frame made (a guard sample after the end).
 * The interpolation uses 15 bits of the fraction; the output has the source's 16 bits. The gain ramp must not
 * overflow over the frames asked for (the caller ramps between two levels in range).
 */
#ifndef JIM_DSP_SAMPLE_H
#define JIM_DSP_SAMPLE_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

typedef struct jim_sample_head {
    int32_t index;          /* whole frames */
    uint32_t fraction;      /* Q32 */
    int32_t step_whole;     /* per output frame; negative: backwards */
    uint32_t step_fraction; /* Q32, added to `fraction` */
    q31 gain;               /* now; its top 16 bits scale the sample */
    q31 gain_step;          /* added per frame */
} jim_sample_head;

/* Up to `frames` frames into `mix` (added); returns how many were made: fewer once the head reached `limit`. */
uint32_t jim_sample_mix(jim_sample_head *head, const int16_t *data, int32_t limit, q31 *mix, uint32_t frames);

/* The step for a pitch of `cents` (hundredths of a semitone, -4800..+4800: four octaves either way), forwards:
 * 2^(cents / 1200) as step_whole + step_fraction / 2^32, within 2^-14 of it (0 cents: exactly 1; whole octaves: exactly
 * a power of two). Flip it with jim_sample_backwards. */
void jim_sample_step(jim_sample_head *head, int32_t cents);

/* The same speed, the other way: step becomes -step, exactly. */
void jim_sample_backwards(jim_sample_head *head);

/*
 * Playing a region: a head between `start` and `end` (frames, start < end), once, looping between `loop_start` and
 * `end`, or back and forth between them (ping-pong). Reversed, the head starts at end - 1 going backwards: once, it
 * stops at `start`; looping, it wraps from `loop_start` to the end. The caller sets the head's gain and gain_step
 * (its envelope) before each run and keeps data[end] readable (a guard sample).
 */
enum { JIM_SAMPLE_ONCE, JIM_SAMPLE_LOOP, JIM_SAMPLE_PINGPONG };

typedef struct jim_sample_play {
    jim_sample_head head;
    int32_t start, end, loop_start;
    uint8_t mode; /* JIM_SAMPLE_ONCE, _LOOP, _PINGPONG */
} jim_sample_play;

/* From the region's beginning (its end, reversed) at a pitch in cents (jim_sample_step), gain 0. */
void jim_sample_play_start(jim_sample_play *play, int32_t start, int32_t end, int32_t loop_start, uint8_t mode,
                           int reversed, int32_t cents);
/* `frames` frames into `mix` (added), wrapping or turning at the loop's ends; 0 once a ONCE region has ended (the
 * frames after its end untouched), 1 otherwise. */
int jim_sample_play_run(jim_sample_play *play, const int16_t *data, q31 *mix, uint32_t frames);
/* Source frames left before a ONCE region's end in the head's direction (0 at or past it). */
int32_t jim_sample_play_left(const jim_sample_play *play);

/*
 * Recording: the input, mono, through a gain, as 16-bit samples, waiting first for it to cross a threshold. A peak
 * byte per JIM_SAMPLE_PEAK_FRAMES frames goes to `peaks`, for drawing the recording without reading it back.
 * Exact semantics, per input frame:
 *     mono = (left >> 1) + (right >> 1)           (right null: left)
 *     y    = clamp(q31_mul_q31(mono, gain), -2^27, 2^27 - 1) << 4      gain Q27: 1.0 is 2^27, up to 16 (+24 dB)
 *     s    = q31_add_sat(y, 0x8000) >> 16         an int16, rounded
 *     waiting: if |s| >= threshold the recording starts with this frame
 *     recording: data[frames++] = s; at capacity it is full and stops
 */
#define JIM_SAMPLE_PEAK_SHIFT 8u
#define JIM_SAMPLE_PEAK_FRAMES (1u << JIM_SAMPLE_PEAK_SHIFT)
enum { JIM_SAMPLE_REC_OFF, JIM_SAMPLE_REC_WAITING, JIM_SAMPLE_REC_ON, JIM_SAMPLE_REC_FULL };

typedef struct jim_sample_recorder {
    int16_t *data;      /* capacity + 1 samples (the guard) */
    uint8_t *peaks;     /* (capacity >> JIM_SAMPLE_PEAK_SHIFT) + 1 bytes: |s| >> 7 at most in each stretch */
    uint32_t capacity;  /* frames */
    uint32_t frames;    /* recorded so far */
    q31 gain;           /* Q27 */
    int32_t threshold;  /* 0..32767: |s| that starts it */
    int32_t peak;       /* the stretch's so far */
    int32_t meter;      /* the loudest |s| since the caller last cleared it, recording or not (for a meter) */
    uint8_t state;      /* JIM_SAMPLE_REC_* */
} jim_sample_recorder;

/* Reads `frames` input frames (null left: silence); records while waiting or on. */
void jim_sample_record(jim_sample_recorder *rec, const q31 *left, const q31 *right, uint32_t frames);
/* Ends a recording (on, waiting or full): writes the last peak and the guard sample (the last sample, or 0), and
 * returns its length in frames (0 if it never started). The recorder is then off. */
uint32_t jim_sample_record_end(jim_sample_recorder *rec);
/* +0 dB to +24 dB as a Q27 gain (clamped). */
q31 jim_sample_gain_db(int32_t db);

#endif
