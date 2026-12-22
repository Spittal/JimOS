#include "jim/dsp/osc.h"

#include "tables.h"

#define LATE (JIM_OSC_POINTS / 2)

void jim_osc_tune(jim_osc *o, uint32_t increment)
{
    if (o->increment == increment) {
        return;
    }
    o->increment = increment;
    uint32_t v = increment < 1u << 14 ? 1u << 14 : increment, b = 0; /* b: its highest set bit, by halving */
    const uint32_t clamped = v;
    if (v >= 1u << 16) { v >>= 16; b += 16; }
    if (v >= 1u << 8) { v >>= 8; b += 8; }
    if (v >= 1u << 4) { v >>= 4; b += 4; }
    if (v >= 1u << 2) { v >>= 2; b += 2; }
    if (v >= 1u << 1) { b += 1; }
    o->shift = b - 14;
    o->recip = (int32_t)u32_div_u15(1u << 30, clamped >> o->shift);
}

/* How long ago, Q15 of a sample, for a phase (or a distance) under one increment. */
static uint32_t ago(const jim_osc *o, uint32_t past)
{
    const uint32_t late = ((past >> o->shift) * (uint32_t)o->recip) >> 15;
    return late > 32767u ? 32767u : late;
}

/* The correction for a step (or a corner) between at[LATE - 1] and at[LATE], `late` before at[LATE] (Q15 of a sample):
 * the table's two rows around it, crossfaded, times the height. */
static __attribute__((noinline)) void correct(q31 *restrict at, const int16_t *table, uint32_t late, q15 height)
{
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

/* The triangle's change of slope at a corner, / 2^17 (the table's scale). */
static q15 corner(const jim_osc *o, q15 half)
{
    return q31_to_q15(q31_mul_q15((q31)(o->increment >> 1), (q15)(2 * half)));
}

/* Stretches of a wave without a restart: the plain wave, and a correction at each of its own steps from sample `from`. */
static __attribute__((noinline)) void saw(q31 *restrict out, const jim_osc *o, jim_phase start, q15 half, uint32_t from,
                                          uint32_t frames)
{
    const uint32_t increment = o->increment;
    jim_phase p = start - 0x80000000u;
    for (uint32_t i = 0; i < frames; i++, p += increment) {
        out[LATE + i] = q31_add_sat(out[LATE + i], (q15)(p >> 16) * half);
    }
    for (uint32_t i = from; (i += next_wrap(start + i * increment, increment, frames - i)) < frames; i++) {
        correct(out + i, jim_osc_step_table, ago(o, start + i * increment), (q15)(-2 * half)); /* down by 2 */
    }
}

/* From the trough at phase 0 to the peak at half a cycle; it turns twice a cycle: its phase doubled wraps at each. */
static __attribute__((noinline)) void triangle(q31 *restrict out, const jim_osc *o, jim_phase start, q15 half, uint32_t from,
                                               uint32_t frames)
{
    const uint32_t increment = o->increment;
    const q15 turn = corner(o, half);
    jim_phase p = start;
    for (uint32_t i = 0; i < frames; i++, p += increment) {
        out[LATE + i] = q31_add_sat(out[LATE + i], (q15)((q31_abs_sat((q31)p) - 0x40000000) >> 15) * half);
    }
    for (uint32_t i = from; (i += next_wrap((start + i * increment) << 1, increment << 1, frames - i)) < frames; i++) {
        p = start + i * increment;
        correct(out + i, jim_osc_corner_table, ago(o, p & 0x7FFFFFFFu), (q31)p < 0 ? (q15)-turn : turn);
    }
}

/* The plain wave at a phase, Q15. */
static q15 plain(jim_phase p, int is_triangle)
{
    return is_triangle ? (q15)((q31_abs_sat((q31)p) - 0x40000000) >> 15) : (q15)((p - 0x80000000u) >> 16);
}

/* A wave restarted at each wrap of `master`: o's phase after `frames`. `start`: where in the wave o's phase 0 is. */
static __attribute__((noinline)) jim_phase synced(q31 *restrict out, const jim_osc *o, const jim_osc *master,
                                                  uint32_t start, q15 level, uint32_t frames, int is_triangle)
{
    const q15 half = (q15)(level / 2), turn = is_triangle ? corner(o, half) : 0;
    const uint32_t increment = o->increment;
    jim_phase p = o->phase + start;
    for (uint32_t at = 0, from = 0;; from = 1) { /* `from`: a stretch's first sample after a restart is done with */
        const uint32_t run = from + next_wrap(master->phase + (at + from) * master->increment, master->increment,
                                              frames - at - from);
        if (half && is_triangle) {
            triangle(out + at, o, p, half, from, run);
        } else if (half) {
            saw(out + at, o, p, half, from, run);
        }
        p += run * increment;
        at += run;
        if (at >= frames) {
            return p - start;
        }
        /* Restarted since the last sample: from `was`, the phase it got to, to `start`. */
        const uint32_t late = ago(master, master->phase + at * master->increment);
        const uint32_t since = (increment >> 15) * late;
        const jim_phase was = p - since;
        p = start + since;
        if (!half) {
            continue;
        }
        const int fell = is_triangle && (q31)was < 0;
        const uint32_t past = is_triangle ? was & 0x7FFFFFFFu : was;
        if (past < increment - since) { /* its own step came first, in the same sample */
            correct(out + at, is_triangle ? jim_osc_corner_table : jim_osc_step_table, late + ago(o, past),
                    !is_triangle ? (q15)(-2 * half) : fell ? (q15)-turn : turn);
        }
        correct(out + at, jim_osc_step_table, late,
                (q15)(((plain(start, is_triangle) - plain(was, is_triangle)) * half) >> 15));
        if (is_triangle && fell != ((q31)start < 0)) { /* it falls where it rose, or rises */
            correct(out + at, jim_osc_corner_table, late, fell ? turn : (q15)-turn);
        }
        if (is_triangle && ((start ^ p) >> 31)) { /* above 11 kHz: and has turned since */
            correct(out + at, jim_osc_corner_table, ago(o, p & 0x7FFFFFFFu), (q31)p < 0 ? (q15)-turn : turn);
        }
    }
}

void jim_saw_add(q31 *restrict out, const jim_osc *o, uint32_t offset, q15 level, uint32_t frames)
{
    if (level) {
        saw(out, o, o->phase + offset, (q15)(level / 2), 0, frames);
    }
}

void jim_triangle_add(q31 *restrict out, const jim_osc *o, uint32_t offset, q15 level, uint32_t frames)
{
    if (level) {
        triangle(out, o, o->phase + offset + 0x40000000u, (q15)(level / 2), 0, frames); /* 0 is halfway up */
    }
}

jim_phase jim_saw_sync_add(q31 *restrict out, const jim_osc *o, const jim_osc *master, uint32_t offset, q15 level,
                           uint32_t frames)
{
    return synced(out, o, master, offset, level, frames, 0);
}

jim_phase jim_triangle_sync_add(q31 *restrict out, const jim_osc *o, const jim_osc *master, uint32_t offset, q15 level,
                                uint32_t frames)
{
    return synced(out, o, master, offset + 0x40000000u, level, frames, 1);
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
