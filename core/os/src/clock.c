/*
 * The clock's tick counting (clock.h; docs/plans/m5-time.md; ADR 0009).
 *
 * A tick lasts 60 * 44100 / (BPM * 96) frames = 264,600,000 / (bpm_x100 * 96), held in Q16.16. The main loop does that
 * division when the tempo changes; the audio path only adds and compares, and turns its exact position into the
 * published fraction with one multiply by a reciprocal the main loop also made.
 */
#include "clock.h"

#include "jim/dsp/tick.h"

#define FRAMES_X100_A_MINUTE 264600000u /* 60 s * 44100 frames * 100 */

static uint16_t clamp_bpm(uint32_t bpm_x100)
{
    return (uint16_t)(bpm_x100 < JIM_CLOCK_BPM_MIN ? JIM_CLOCK_BPM_MIN
                      : bpm_x100 > JIM_CLOCK_BPM_MAX ? JIM_CLOCK_BPM_MAX : bpm_x100);
}

JIM_COLD jim_clock_rate jim_clock_rate_for(uint16_t bpm_x100)
{
    jim_clock_rate r;
    r.bpm_x100 = clamp_bpm(bpm_x100);
    const uint32_t d = (uint32_t)r.bpm_x100 * JIM_PPQN; /* at most 2,880,000 */
    uint32_t q = FRAMES_X100_A_MINUTE / d, rem = FRAMES_X100_A_MINUTE - q * d;
    /* 17 more bits of the quotient, one at a time (rem < d < 2^22: no overflow), the last for rounding */
    for (int i = 0; i < 17; i++) {
        rem <<= 1;
        q <<= 1;
        if (rem >= d) {
            rem -= d;
            q |= 1u;
        }
    }
    r.frames_per_tick_q16 = (q + 1u) >> 1;
    /* 2^54 / frames_per_tick, by long division: at 300 BPM (the shortest tick, 2^22.5) it is under 2^32 */
    const uint32_t f = r.frames_per_tick_q16;
    uint32_t recip = 0, part = 0;
    for (int bit = 54; bit >= 0; bit--) {
        part = (part << 1) | (bit == 54 ? 1u : 0u);
        if (part >= f) {
            part -= f;
            recip |= bit < 32 ? 1u << bit : 0u;
        }
    }
    r.recip = recip;
    return r;
}

/* The fraction of the tick `phase` stands for, 0..2^32-1, such that jim_tick_phase gives `phase` back: the error of
 * the reciprocal and of the shifts is under a fifth of a Q16 step at 40 BPM, the longest tick (tests/test_clock.c). */
static uint32_t fraction_of(uint32_t phase, const jim_clock_rate *r)
{
    return jim_tick_mul_hi(phase << 6, r->recip) << 4;
}

JIM_COLD void jim_clock_init(jim_clock_counter *c, uint16_t bpm_x100, uint8_t beats_per_bar)
{
    c->tick = 0;
    c->phase = 0;
    c->rate = jim_clock_rate_for(bpm_x100);
    c->posted[0] = c->posted[1] = c->rate;
    c->posted_seq = 0;
    c->applied_seq = 0;
    c->beats_per_bar = beats_per_bar >= 1u && beats_per_bar <= 16u ? beats_per_bar : 4u;
    c->running = 0;
    c->followed_bpm = c->rate.bpm_x100;
    jim_clock_publish(c);
}

JIM_COLD void jim_clock_set_tempo(jim_clock_counter *c, uint16_t bpm_x100)
{
    const uint32_t seq = c->posted_seq + 1u;
    c->posted[seq & 1u] = jim_clock_rate_for(bpm_x100);
    __asm__ volatile("" ::: "memory"); /* the slot is written before the audio path can see its number */
    c->posted_seq = seq;
    c->followed_bpm = clamp_bpm(bpm_x100);
}

JIM_COLD void jim_clock_follow(jim_clock_counter *c, const jim_clock *wanted)
{
    if (!wanted) {
        return;
    }
    if (wanted->bpm_x100 && clamp_bpm(wanted->bpm_x100) != c->followed_bpm) {
        jim_clock_set_tempo(c, wanted->bpm_x100);
    }
    c->beats_per_bar = wanted->beats_per_bar >= 1u && wanted->beats_per_bar <= 16u ? wanted->beats_per_bar : 4u;
    c->running = wanted->running ? 1u : 0u;
}

const jim_clock *jim_clock_publish(jim_clock_counter *c)
{
    const uint32_t seq = c->posted_seq;
    if (seq != c->applied_seq) { /* a new tempo: the same fraction of the tick, at the new length */
        const jim_clock_rate *next = &c->posted[seq & 1u];
        const uint32_t fraction = fraction_of(c->phase, &c->rate);
        c->rate = *next;
        uint32_t phase = jim_tick_phase(fraction, c->rate.frames_per_tick_q16);
        c->phase = phase < c->rate.frames_per_tick_q16 ? phase : c->rate.frames_per_tick_q16 - 1u;
        c->applied_seq = seq;
    }
    c->pub.tick = c->tick;
    c->pub.tick_fraction = fraction_of(c->phase, &c->rate);
    c->pub.frames_per_tick_q16 = c->rate.frames_per_tick_q16;
    c->pub.bpm_x100 = c->rate.bpm_x100;
    c->pub.beats_per_bar = c->beats_per_bar;
    c->pub.running = c->running;
    return &c->pub;
}

void jim_clock_advance(jim_clock_counter *c, uint32_t frames)
{
    const uint32_t length = c->rate.frames_per_tick_q16;
    if (!length) {
        return; /* not started (jim_clock_init): no ticks, rather than no end */
    }
    while (frames) {
        const uint32_t n = frames < 4096u ? frames : 4096u; /* n << 16 stays under 2^32 with the phase */
        frames -= n;
        uint32_t phase = c->phase + (n << 16);
        while (phase >= length) {
            phase -= length;
            c->tick++;
        }
        c->phase = phase;
    }
}

/* Where tick `tick` starts, in Q8 frames: tick x the tick's length, in two parts so nothing passes 2^32 (tick x length
 * is about frames x 2^16, under 2^40 for JIM_CLOCK_LOCATE_MAX; its top part, x 2^-8, under 2^32). */
static uint32_t start_q8(uint32_t tick, uint32_t length)
{
    return tick * (length >> 8) + ((tick * (length & 0xFFu)) >> 8);
}

void jim_clock_locate(jim_clock_counter *c, uint32_t frames)
{
    const uint32_t length = c->rate.frames_per_tick_q16;
    if (!length || frames > JIM_CLOCK_LOCATE_MAX) {
        return;
    }
    /* frames x 2^16 / length = frames x recip / 2^38 (recip = 2^54 / length): near, then the exact tick by
     * comparing starts (one step either way at most) */
    uint32_t tick = jim_tick_mul_hi(frames << 6, c->rate.recip) >> 12;
    const uint32_t at = frames << 8;
    for (int k = 0; k < 4; k++) {
        const uint32_t start = start_q8(tick, length);
        if (start > at && tick) {
            tick--;
        } else if (start_q8(tick + 1u, length) <= at) {
            tick++;
        } else {
            const uint32_t phase = (at - start) << 8;
            c->tick = tick;
            c->phase = phase < length ? phase : length - 1u;
            return;
        }
    }
}
