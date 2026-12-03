/* The sample reader (jim/dsp/sample.h): its semantics are written there. */
#include "jim/dsp/sample.h"

/* The loop, with the head in locals (through the pointer, every store to `mix` might change it). `forwards` is a
 * constant at each call, so each direction is its own loop with one comparison. */
JIM_INLINE uint32_t run(jim_sample_head *head, const int16_t *data, int32_t limit, q31 *restrict mix, uint32_t frames,
                        int forwards)
{
    int32_t index = head->index;
    uint32_t fraction = head->fraction;
    q31 gain = head->gain;
    const int32_t step_whole = head->step_whole;
    const uint32_t step_fraction = head->step_fraction;
    const q31 gain_step = head->gain_step;
    uint32_t n = 0;
    for (; n < frames && (forwards ? index < limit : index >= limit); n++) {
        const int32_t s0 = data[index], s1 = data[index + 1];
        const int32_t x = s0 + (((s1 - s0) * (int32_t)(fraction >> 17)) >> 15);
        mix[n] = q31_add_sat(mix[n], q15_mul_q31((q15)x, (q15)(gain >> 16)));
        gain += gain_step;
        const uint32_t sum = fraction + step_fraction;
        index += step_whole + (int32_t)(sum < fraction); /* the fraction's carry */
        fraction = sum;
    }
    head->index = index;
    head->fraction = fraction;
    head->gain = gain;
    return n;
}

uint32_t jim_sample_mix(jim_sample_head *head, const int16_t *data, int32_t limit, q31 *mix, uint32_t frames)
{
    return head->step_whole >= 0 ? run(head, data, limit, mix, frames, 1) : run(head, data, limit, mix, frames, 0);
}

/* 2^(k/32) x 2^30 for k = 0..32 (rounded; the ends exact). */
static const uint32_t exp2_table[33] = {
    1073741824, 1097253708, 1121280436, 1145833280, 1170923762, 1196563654, 1222764986, 1249540052, 1276901417,
    1304861917, 1333434672, 1362633090, 1392470869, 1422962010, 1454120821, 1485961921, 1518500250, 1551751076,
    1585730000, 1620452965, 1655936265, 1692196547, 1729250827, 1767116489, 1805811301, 1845353420, 1885761398,
    1927054196, 1969251188, 2012372174, 2056437387, 2101467502, 2147483648u,
};

void jim_sample_step(jim_sample_head *head, int32_t cents)
{
    cents = cents < -4800 ? -4800 : cents > 4800 ? 4800 : cents;
    /* octaves as Q16: cents x 65536 / 1200, with the whole octaves exact */
    int32_t octaves = 0;
    while (cents < 0) {
        cents += 1200;
        octaves--;
    }
    while (cents >= 1200) {
        cents -= 1200;
        octaves++;
    }
    /* the fraction of an octave, Q16: cents x 65536 / 1200 as a multiply (x 54.6133), 0..65481; no division */
    const uint32_t f = ((uint32_t)cents * 3579139u) >> 16;
    const uint32_t i = f >> 11, r = f & 2047u;
    const uint32_t m = exp2_table[i] + ((((exp2_table[i + 1u] - exp2_table[i]) >> 5) * r) >> 6); /* 2^f x 2^30 */
    /* the ratio is m x 2^(octaves - 30); as Q32 that is m shifted by octaves + 2, split into whole and fraction */
    const int32_t shift = octaves + 2; /* -2..6 */
    if (shift > 0) {
        head->step_whole = (int32_t)(m >> (32 - shift));
        head->step_fraction = m << shift;
    } else if (shift == 0) {
        head->step_whole = 0;
        head->step_fraction = m;
    } else {
        head->step_whole = 0;
        head->step_fraction = m >> -shift;
    }
}

void jim_sample_backwards(jim_sample_head *head)
{
    /* -(w + f / 2^32) = (-w - 1) + (2^32 - f) / 2^32, or -w when f is 0 */
    if (head->step_fraction == 0u) {
        head->step_whole = -head->step_whole;
    } else {
        head->step_whole = -head->step_whole - 1;
        head->step_fraction = 0u - head->step_fraction;
    }
}
