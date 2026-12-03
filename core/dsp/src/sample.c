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

/* ---- a region ---- */

void jim_sample_play_start(jim_sample_play *play, int32_t start, int32_t end, int32_t loop_start, uint8_t mode,
                           int reversed, int32_t cents)
{
    end = end > start ? end : start + 1;
    loop_start = loop_start < start ? start : loop_start >= end ? end - 1 : loop_start;
    play->start = start;
    play->end = end;
    play->loop_start = loop_start;
    play->mode = mode;
    jim_sample_step(&play->head, cents);
    play->head.index = reversed ? end - 1 : start;
    play->head.fraction = 0;
    play->head.gain = 0;
    play->head.gain_step = 0;
    if (reversed) {
        jim_sample_backwards(&play->head);
    }
}

int jim_sample_play_run(jim_sample_play *play, const int16_t *data, q31 *mix, uint32_t frames)
{
    jim_sample_head *h = &play->head;
    const int32_t loop_length = play->end - play->loop_start; /* >= 1 */
    uint32_t done = 0;
    while (done < frames) {
        const int forwards = h->step_whole >= 0;
        const int32_t limit = forwards ? play->end : play->mode == JIM_SAMPLE_ONCE ? play->start : play->loop_start;
        done += jim_sample_mix(h, data, limit, mix + done, frames - done);
        if (done >= frames) {
            break;
        }
        if (play->mode == JIM_SAMPLE_ONCE) {
            return 0;
        }
        /* at or past a loop end: how far past, in whole frames (the fraction stays) */
        const int32_t past = forwards ? h->index - play->end : play->loop_start - 1 - h->index;
        if (past >= loop_length) { /* a loop shorter than a step: back to its edge */
            h->index = forwards ? play->loop_start : play->end - 1;
            h->fraction = 0;
        } else if (play->mode == JIM_SAMPLE_LOOP) {
            h->index += forwards ? -loop_length : loop_length;
        } else { /* ping-pong: mirrored about the last frame (forwards) or the loop's start (backwards), then turned */
            const int32_t about = forwards ? 2 * (play->end - 1) : 2 * play->loop_start;
            h->index = about - h->index - (h->fraction != 0u ? 1 : 0);
            h->fraction = 0u - h->fraction;
            h->index = h->index < play->loop_start ? play->loop_start : h->index >= play->end ? play->end - 1 : h->index;
            jim_sample_backwards(h);
        }
    }
    return 1;
}

int32_t jim_sample_play_left(const jim_sample_play *play)
{
    const int32_t left = play->head.step_whole >= 0 ? play->end - play->head.index : play->head.index - play->start + 1;
    return left > 0 ? left : 0;
}

/* ---- recording ---- */

void jim_sample_record(jim_sample_recorder *rec, const q31 *left, const q31 *right, uint32_t frames)
{
    if (!left) {
        return;
    }
    right = right ? right : left;
    int32_t meter = rec->meter;
    uint8_t state = rec->state;
    const q31 gain = rec->gain;
    for (uint32_t n = 0; n < frames; n++) {
        const q31 mono = (left[n] >> 1) + (right[n] >> 1);
        q31 y = q31_mul_q31(mono, gain);
        y = y > (1 << 27) - 1 ? (1 << 27) - 1 : y < -(1 << 27) ? -(1 << 27) : y;
        const int32_t s = q31_add_sat((q31)((uint32_t)y << 4), 0x8000) >> 16;
        const int32_t a = s < 0 ? -s : s;
        meter = a > meter ? a : meter;
        if (state == JIM_SAMPLE_REC_WAITING && a >= rec->threshold) {
            state = JIM_SAMPLE_REC_ON;
        }
        if (state == JIM_SAMPLE_REC_ON) {
            const uint32_t at = rec->frames;
            rec->data[at] = (int16_t)s;
            rec->peak = a > rec->peak ? a : rec->peak;
            rec->frames = at + 1u;
            if ((rec->frames & (JIM_SAMPLE_PEAK_FRAMES - 1u)) == 0u) {
                const int32_t p = rec->peak >> 7;
                rec->peaks[at >> JIM_SAMPLE_PEAK_SHIFT] = (uint8_t)(p > 255 ? 255 : p);
                rec->peak = 0;
            }
            if (rec->frames >= rec->capacity) {
                state = JIM_SAMPLE_REC_FULL;
            }
        }
    }
    rec->meter = meter;
    rec->state = state;
}

uint32_t jim_sample_record_end(jim_sample_recorder *rec)
{
    const uint32_t length = rec->state == JIM_SAMPLE_REC_OFF ? 0u : rec->frames;
    if (length & (JIM_SAMPLE_PEAK_FRAMES - 1u)) {
        const int32_t p = rec->peak >> 7;
        rec->peaks[length >> JIM_SAMPLE_PEAK_SHIFT] = (uint8_t)(p > 255 ? 255 : p);
    }
    if (rec->data) {
        rec->data[length] = length ? rec->data[length - 1u] : 0;
    }
    rec->peak = 0;
    rec->state = JIM_SAMPLE_REC_OFF;
    return length;
}

q31 jim_sample_gain_db(int32_t db)
{
    static const int32_t gains[25] = { /* 10^(db/20) x 2^27 */
        134217728, 150594768, 168970108, 189587580, 212720763, 238676622, 267799575, 300476065, 337139690,
        378276954, 424433723, 476222470, 534330399, 599528569, 672682118, 754761750, 846856612, 950188747,
        1066129310, 1196216760, 1342177280, 1505947677, 1689701085, 1895875800, 2127207634,
    };
    return gains[db < 0 ? 0 : db > 24 ? 24 : db];
}
