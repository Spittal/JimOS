#include "jim/dsp/osc.h"

#include "tables.h"

#define LATE (JIM_OSC_POINTS / 2)

/* The correction for a step between at[LATE - 1] and at[LATE], `phase` past it by at[LATE]: the table's two rows
 * around that fraction of a sample, crossfaded, times the height. */
static __attribute__((noinline)) void correct(q31 *restrict at, const int16_t *table, const jim_osc *o, jim_phase phase,
                                              q15 height)
{
    uint32_t late = ((phase >> o->norm.shift) * (uint32_t)o->norm.recip) >> 15; /* phase / increment, Q15 */
    late = late > 32767u ? 32767u : late;
    const int16_t *a = table + (late >> 10) * JIM_OSC_POINTS, *b = a + JIM_OSC_POINTS;
    const q15 of_b = (q15)((height * (int32_t)((late & 1023u) << 5)) >> 15), of_a = (q15)(height - of_b);
#if JIM_DSP_BFIN_FAST_PATHS
    /* two points a turn, both rows' in one dual multiply each; every load rides with the arithmetic */
    const q31 *from = at;
    const uint32_t of = (uint16_t)of_a | (uint32_t)(uint16_t)of_b << 16;
    int32_t pa, pb, x, y, sum;
    __asm__ volatile("%3 = [%6++];\n\t%4 = [%7++];\n\t"
            "LSETUP (1f, 2f) LC0 = %10;\n"
            "1:\tA1 = %3.H * %9.L, A0 = %3.L * %9.L (IS) || %5 = [%0++] || NOP;\n\t"
            "%2 = (A1 += %4.H * %9.H), %1 = (A0 += %4.L * %9.H) (IS) || %3 = [%6++] || NOP;\n\t"
            "%1 = %1 + %5 (S) || %5 = [%0++] || NOP;\n\t"
            "%2 = %2 + %5 (S) || %4 = [%7++] || NOP;\n\t"
            "[%8++] = %1;\n"
            "2:\t[%8++] = %2;\n"
            : "+b"(from), "=&q0"(x), "=&q1"(y), "=&d"(pa), "=&d"(pb), "=&d"(sum), "+b"(a), "+b"(b), "+a"(at)
            : "d"(of), "a"(JIM_OSC_POINTS / 2)
            : "A0", "A1", "LC0", "LT0", "LB0", "memory");
#else
    for (uint32_t i = 0; i < JIM_OSC_POINTS; i++) {
        at[i] = q31_add_sat(at[i], a[i] * of_a + b[i] * of_b);
    }
#endif
}

/* Samples until the first at which `p` has just wrapped (0: this one), `frames` if none has. */
static uint32_t next_wrap(jim_phase p, uint32_t increment, uint32_t frames)
{
    if (p >= increment && (p >> 16) + ((increment >> 16) + 1u) * frames < 65536u) {
        return frames; /* nowhere near: most blocks of a low note */
    }
    uint32_t i = 0;
    for (; i < frames && p >= increment; i++) {
        p += increment;
    }
    return i;
}

void jim_saw_add(q31 *restrict out, const jim_osc *o, uint32_t offset, q15 level, uint32_t frames)
{
    if (!level) {
        return;
    }
    const q15 half = (q15)(level / 2);
    const uint32_t increment = o->increment;
    const jim_phase start = o->phase + offset;
    uint32_t v = start - 0x80000000u;
    for (uint32_t i = 0; i < frames; i++, v += increment) {
        out[LATE + i] = q31_add_sat(out[LATE + i], (q15)(v >> 16) * half);
    }
    for (uint32_t i = 0; (i += next_wrap(start + i * increment, increment, frames - i)) < frames; i++) {
        correct(out + i, jim_osc_step_table, o, start + i * increment, (q15)(-2 * half)); /* down by 2 */
    }
}

void jim_triangle_add(q31 *restrict out, const jim_osc *o, q15 level, uint32_t frames)
{
    if (!level) {
        return;
    }
    const q15 half = (q15)(level / 2);
    const uint32_t increment = o->increment;
    const q15 turn = q31_to_q15(q31_mul_q15((q31)(increment >> 1), (q15)(2 * half))); /* the slope's change, / 2^17 */
    const jim_phase start = o->phase + 0x40000000u; /* from the trough; the peak is half a cycle on */
    jim_phase p = start;
    for (uint32_t i = 0; i < frames; i++, p += increment) {
        out[LATE + i] = q31_add_sat(out[LATE + i], (q15)((q31_abs_sat((q31)p) - 0x40000000) >> 15) * half);
    }
    for (uint32_t i = 0; (i += next_wrap((start + i * increment) << 1, increment << 1, frames - i)) < frames; i++) {
        p = start + i * increment;
        correct(out + i, jim_osc_corner_table, o, p & 0x7FFFFFFFu, (q31)p < 0 ? (q15)-turn : turn);
    }
}

void jim_sine_add(q31 *restrict out, const jim_osc *o, q15 level, uint32_t frames)
{
    if (!level) {
        return;
    }
    const q15 half = (q15)(level / 2);
    const uint32_t increment = o->increment;
    jim_phase p = o->phase;
    for (uint32_t i = frames; i; i--, p += increment, out++) {
        out[LATE] = q31_add_sat(out[LATE], jim_sine_q15_at(p) * half);
    }
}
