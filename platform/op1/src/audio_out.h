/*
 * The audio interrupt's output loop (audio_op1.c's render), by itself so a benchmark and a test reach it (E388):
 * arithmetic on memory only, no register of any chip.
 */
#ifndef JIM_OP1_AUDIO_OUT_H
#define JIM_OP1_AUDIO_OUT_H

#include <stdint.h>

#include "jim/dsp/fixed.h"
#include "jim/platform/op1_audio.h"

#if defined(__GNUC__) && !defined(__clang__)
#define JIM_OP1_AUDIO_ONCE __attribute__((noinline, noclone)) /* one copy in L1, not one a caller or a constant */
#else
#define JIM_OP1_AUDIO_ONCE __attribute__((noinline))
#endif

/* q31_mul_q15 for a gain of 0 to 32767. Its only overflow (Q31_MIN by Q15_MIN) cannot happen, so the compare of both
 * and the subtraction that corrects it are left out; and each product is of two 16-bit numbers (the sample's high half
 * signed, its low half unsigned, the gain either), which is one instruction here where a 32-bit multiply is three
 * cycles (PRM rev 2.2 p15-47, p15-66). The same bits for every sample. */
JIM_INLINE uint32_t jim_op1_audio_scaled(q31 a, int32_t gain)
{
    const int32_t high = (int32_t)(int16_t)(a >> 16) * (int16_t)gain;
    const uint32_t low = (uint32_t)(uint16_t)a * (uint16_t)gain; /* under 2^31 */
    return (uint32_t)high * 2u + ((low + (1u << 14)) >> 15);
}

/* One side: a half's samples of `in` scaled into every other word of `out` by the volume's gain, Q15, which goes
 * from the low half of `ramp` to its high half across them in equal steps, each 0 to 32767; the side's magnitude,
 * Q31. A side at a time, so the loop's values all have a register (both sides in one loop: 38 instructions a frame, a
 * third of them moves); its own function, so L1 holds its loops once; three arguments, so none goes by the stack
 * (the interrupt's stack is short: docs/further-reading/plans/audio-stack.md). */
JIM_OP1_AUDIO_ONCE static uint32_t jim_op1_audio_side(uint32_t *out, const q31 *in, uint32_t ramp)
{
    const int32_t from = (int32_t)(ramp & 0xFFFFu), to = (int32_t)(ramp >> 16);
    q31 hi = 0, lo = 0;
    if (from == to) { /* the knob at rest: every block but those of a turn */
        for (uint32_t i = 0; i < JIM_OP1_AUDIO_HALF; i++) {
            const q31 x = in[i];
            out[2u * i] = jim_op1_audio_scaled(x, from);
            hi = x > hi ? x : hi;
            lo = x < lo ? x : lo;
        }
    } else {
        const int32_t step = (to - from) * 256 / (int32_t)JIM_OP1_AUDIO_HALF; /* Q15 << 8 a frame */
        int32_t g = from * 256;
        for (uint32_t i = 0; i < JIM_OP1_AUDIO_HALF; i++) {
            const q31 x = in[i];
            g += step;
            out[2u * i] = jim_op1_audio_scaled(x, g >> 8); /* between `from` and `to` */
            hi = x > hi ? x : hi;
            lo = x < lo ? x : lo;
        }
    }
    lo = ~lo;
    return (uint32_t)(hi > lo ? hi : lo);
}

/* A half (JIM_OP1_AUDIO_HALF frames) of left and right scaled into `out` (stereo words, left first) by the volume's
 * gain, Q15, which goes from `from` to `to` across it in equal steps (E65: a turn of the knob never steps); both 0 to
 * 32767. And the two meters, of the sound before the volume: *peak raised to the left's largest magnitude, *heard to
 * the larger of both sides' (a negative sample's magnitude is its complement: -2^31 reads 2^31 - 1).
 *
 * E388. The magnitudes are taken as core/os's peak_of takes them, from each side's largest and smallest sample (two
 * compares a sample, no magnitude), and compared with the meters once, after the loops: the same numbers. */
JIM_INLINE void jim_op1_audio_out(uint32_t *out, const q31 *left, const q31 *right, int32_t from, int32_t to,
                                  uint32_t *peak, uint32_t *heard)
{
    const uint32_t ramp = (uint32_t)from | (uint32_t)to << 16;
    const uint32_t l = jim_op1_audio_side(out, left, ramp);
    const uint32_t r = jim_op1_audio_side(out + 1, right, ramp);
    const uint32_t both = l > r ? l : r;
    *peak = l > *peak ? l : *peak;
    *heard = both > *heard ? both : *heard;
}

#endif
