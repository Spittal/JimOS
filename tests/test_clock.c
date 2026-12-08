/*
 * The clock's tick counting (core/os/src/clock.c) and the module side's reading of it (jim/dsp/tick.h), against a
 * 64-bit reference: a frame j is at Q16 position j * 2^16, in tick floor(j * 2^16 / L) where L is the tick's length.
 */
#include "../core/os/src/clock.h"
#include "jim/dsp/tick.h"
#include "support/test.h"

#define FRAMES_X100_A_MINUTE 264600000ull

static uint32_t lcg_state = 12345u;
static uint32_t lcg(void)
{
    lcg_state = lcg_state * 1664525u + 1013904223u;
    return lcg_state;
}

/* The tick's length and reciprocal, against the reference. */
static void test_rates(void)
{
    CHECK_EQ_I(jim_clock_rate_for(12000).frames_per_tick_q16, 15052800); /* 229.6875 frames, exactly */
    CHECK_EQ_I(jim_clock_rate_for(100).bpm_x100, JIM_CLOCK_BPM_MIN);
    CHECK_EQ_I(jim_clock_rate_for(65000).bpm_x100, JIM_CLOCK_BPM_MAX);
    for (uint32_t bpm = JIM_CLOCK_BPM_MIN; bpm <= JIM_CLOCK_BPM_MAX; bpm++) {
        const jim_clock_rate r = jim_clock_rate_for((uint16_t)bpm);
        const uint64_t d = (uint64_t)bpm * JIM_PPQN;
        const uint64_t want = (FRAMES_X100_A_MINUTE * 65536u * 2u / d + 1u) / 2u; /* rounded */
        if (r.frames_per_tick_q16 != want || r.recip != (uint32_t)((1ull << 54) / want)) {
            CHECK_EQ_I(r.frames_per_tick_q16, want);
            CHECK_EQ_I(r.recip, (1ull << 54) / want);
            return;
        }
    }
}

/* The published fraction gives the exact position back (jim_tick_phase), at every tempo, at the tick's ends and at
 * random places in it. */
static void test_fraction_round_trip(void)
{
    int failures = 0;
    for (uint32_t bpm = JIM_CLOCK_BPM_MIN; bpm <= JIM_CLOCK_BPM_MAX && failures < 3; bpm += 7u) {
        jim_clock_counter c;
        jim_clock_init(&c, (uint16_t)bpm, 4);
        const uint32_t length = c.rate.frames_per_tick_q16;
        for (int i = 0; i < 200 && failures < 3; i++) {
            const uint32_t phase = i == 0 ? 0u : i == 1 ? length - 1u : i == 2 ? 1u : lcg() % length;
            c.phase = phase;
            const jim_clock *p = jim_clock_publish(&c);
            if (jim_tick_phase(p->tick_fraction, p->frames_per_tick_q16) != phase) {
                CHECK_EQ_I(jim_tick_phase(p->tick_fraction, p->frames_per_tick_q16), phase);
                failures++;
            }
            /* and the next tick is where the reference puts it */
            const uint32_t want = (length - phase + 0xFFFFu) >> 16;
            if (jim_tick_frames_to_next(p->tick_fraction, p->frames_per_tick_q16) != want) {
                CHECK_EQ_I(jim_tick_frames_to_next(p->tick_fraction, p->frames_per_tick_q16), want);
                failures++;
            }
        }
    }
}

static void test_mul_hi(void)
{
    for (int i = 0; i < 2000; i++) {
        const uint32_t a = lcg(), b = i < 4 ? 0xFFFFFFFFu : lcg();
        const uint64_t p = (uint64_t)a * b;
        CHECK_EQ_I(jim_tick_mul_hi(a, b), (uint32_t)(p >> 32));
        CHECK_EQ_I(jim_tick_mul_hi_round(a, b), (uint32_t)((p + 0x80000000ull) >> 32));
    }
}

/* Counting at a fixed tempo for a long run, in chunks: the tick and the position match the reference after each. */
static void count_against_reference(uint16_t bpm_x100, uint32_t frames, uint32_t chunk)
{
    jim_clock_counter c;
    jim_clock_init(&c, bpm_x100, 4);
    const uint64_t length = c.rate.frames_per_tick_q16;
    for (uint32_t done = 0; done < frames;) {
        const uint32_t n = frames - done < chunk ? frames - done : chunk;
        jim_clock_publish(&c);
        jim_clock_advance(&c, n);
        done += n;
        const uint64_t pos = (uint64_t)done << 16;
        if (c.tick != (uint32_t)(pos / length) || c.phase != (uint32_t)(pos % length)) {
            CHECK_EQ_I(c.tick, pos / length);
            CHECK_EQ_I(c.phase, pos % length);
            return;
        }
    }
}

static void test_no_drift(void)
{
#ifdef JIM_TEST_HOST
    const uint32_t frames = 44100u * 3600u; /* an hour */
#else
    const uint32_t frames = 44100u * 20u; /* the Blackfin simulator is slow */
#endif
    count_against_reference(4000, frames, 64);
    count_against_reference(12000, frames, 64);
    count_against_reference(13333, frames, 64);
    count_against_reference(30000, frames, 64);
    count_against_reference(9917, frames / 4u, 4096);
    /* 120 BPM: a 4/4 bar is 88,200 frames, as the tape's bar */
    jim_clock_counter c;
    jim_clock_init(&c, 12000, 4);
    jim_clock_advance(&c, 88199);
    CHECK_EQ_I(c.tick, 4 * JIM_PPQN - 1);
    jim_clock_advance(&c, 1);
    CHECK_EQ_I(c.tick, 4 * JIM_PPQN);
    CHECK_EQ_I(c.phase, 0);
}

/*
 * A module's view: at each chunk's start it reads the published clock; a tick newer than the last it saw started at
 * the chunk's frame 0, and the next starts jim_tick_frames_to_next frames in, if that's inside the chunk. The ticks and
 * their frames hashed; the same at any chunk size, and every tick at the reference's frame. A tempo change at
 * `change_at` (a multiple of every chunk size) to `bpm2`.
 */
static uint32_t module_view(uint16_t bpm, uint16_t bpm2, uint32_t change_at, uint32_t frames, uint32_t chunk,
                            int check_reference)
{
    jim_clock_counter c;
    jim_clock_init(&c, bpm, 4);
    uint32_t hash = TEST_HASH_START, seen = 0, count = 0;
    for (uint32_t done = 0; done < frames;) {
        if (done == change_at) {
            jim_clock_set_tempo(&c, bpm2);
        }
        const uint32_t n = frames - done < chunk ? frames - done : chunk;
        const jim_clock *p = jim_clock_publish(&c);
        int32_t at[2] = { -1, -1 };
        uint32_t ticks[2];
        int k = 0;
        if (p->tick != seen) {
            ticks[k] = p->tick;
            at[k++] = 0;
            seen = p->tick;
        }
        const uint32_t next = jim_tick_frames_to_next(p->tick_fraction, p->frames_per_tick_q16);
        if (next < n) {
            ticks[k] = p->tick + 1u;
            at[k++] = (int32_t)next;
            seen = p->tick + 1u;
        }
        for (int i = 0; i < k; i++) {
            const int32_t frame = (int32_t)(done + (uint32_t)at[i]);
            hash = test_hash_stereo(hash, (const int32_t *)&ticks[i], &frame, 1);
            if (check_reference) { /* tick t starts at the first frame whose position reaches t * L */
                const uint64_t length = p->frames_per_tick_q16;
                const uint64_t want = ((uint64_t)ticks[i] * length + 0xFFFFu) >> 16;
                if ((uint64_t)frame != want) {
                    CHECK_EQ_I(frame, want);
                    return 0;
                }
            }
            count++;
        }
        jim_clock_advance(&c, n);
        done += n;
    }
    CHECK(count > 0);
    return hash;
}

static void test_block_size_invariance(void)
{
    static const uint16_t tempos[][2] = { { 12000, 12000 }, { 4000, 30000 }, { 30000, 4000 }, { 13333, 9917 } };
    for (unsigned t = 0; t < sizeof tempos / sizeof tempos[0]; t++) {
        const uint32_t frames = 448u * 400u, change = 448u * 200u; /* 448: a multiple of 1, 7 and 64 */
        const int constant = tempos[t][0] == tempos[t][1];
        const uint32_t h64 = module_view(tempos[t][0], tempos[t][1], change, frames, 64, constant);
        CHECK_EQ_I(module_view(tempos[t][0], tempos[t][1], change, frames, 7, constant), h64);
        CHECK_EQ_I(module_view(tempos[t][0], tempos[t][1], change, frames, 1, constant), h64);
    }
}

/* jim_tick_read (a sequencer's reader): the same ticks at the same frames at any block size, with the host's clock
 * or its own 120 BPM one; at 120 BPM both agree. */
static uint32_t reader_view(uint16_t bpm, uint32_t frames, uint32_t block, int own)
{
    jim_clock_counter c;
    jim_clock_init(&c, bpm, 4);
    jim_tick_reader r = { 0 };
    uint32_t hash = TEST_HASH_START, count = 0;
    for (uint32_t done = 0; done < frames;) {
        const uint32_t n = frames - done < block ? frames - done : block;
        uint32_t ticks[8], at[8], k;
        if (own) {
            k = jim_tick_read_own(&r, n, ticks, at, 8);
        } else {
            const jim_clock *p = jim_clock_publish(&c);
            k = jim_tick_read(&r, p->tick, p->tick_fraction, p->frames_per_tick_q16, n, ticks, at, 8);
        }
        for (uint32_t i = 0; i < k; i++) {
            const int32_t frame = (int32_t)(done + at[i]);
            hash = test_hash_stereo(hash, (const int32_t *)&ticks[i], &frame, 1);
            count++;
        }
        jim_clock_advance(&c, n);
        done += n;
    }
    CHECK(count > frames / 700u);
    return hash;
}

static void test_reader(void)
{
    const uint32_t frames = 44100u * 4u;
    static const uint16_t tempos[] = { 4000, 12000, 13333, 30000 };
    for (unsigned t = 0; t < 4; t++) {
        const uint32_t h = reader_view(tempos[t], frames, 64, 0);
        CHECK_EQ_I(reader_view(tempos[t], frames, 1, 0), h);
        CHECK_EQ_I(reader_view(tempos[t], frames, 7, 0), h);
        CHECK_EQ_I(reader_view(tempos[t], frames, 512, 0), h);
    }
    const uint32_t h = reader_view(12000, frames, 64, 0);
    CHECK_EQ_I(reader_view(12000, frames, 64, 1), h);
    CHECK_EQ_I(reader_view(12000, frames, 13, 1), h);
}

/* A sequencer's place on the grid (jim_tick_grid_place) against the plain arithmetic with division, for every step
 * length, swing at its ends and between, and ticks from 0, across bars, at the top of the range and at random. */
static void test_grid_place(void)
{
    static const uint32_t steps[] = { 96, 64, 48, 32, 24, 16, 12, 8 };
    static const uint32_t swings[] = { 50, 61, 75 };
    for (unsigned i = 0; i < 8; i++) {
        for (unsigned w = 0; w < 3; w++) {
            const uint32_t pair = 2u * steps[i], swung = (pair * swings[w] * 41944u) >> 22;
            for (uint32_t n = 0; n < 4000u; n++) {
                const uint32_t tick = n < 1000u ? n : n < 2000u ? 0xFFFFFFFFu - (n - 1000u) : lcg();
                const uint32_t pt_ref = (tick % 384u) % pair;
                const uint32_t ref = (tick % 384u) / pair * 2u + (pt_ref == 0u ? 0u : pt_ref <= swung ? 1u : 2u);
                uint32_t pt = 0xDEADu;
                CHECK_EQ_I(jim_tick_grid_place(tick, pair, swung, &pt), ref);
                CHECK_EQ_I(pt, pt_ref);
            }
        }
    }
}

/* A tempo change keeps the tick and the fraction of it; the audio path takes it at its next publish only. */
static void test_tempo_change(void)
{
    jim_clock_counter c;
    jim_clock_init(&c, 12000, 4);
    jim_clock_advance(&c, 1000);
    const jim_clock *p = jim_clock_publish(&c);
    const uint32_t tick = p->tick, fraction = p->tick_fraction;
    jim_clock_set_tempo(&c, 6000);
    CHECK_EQ_I(c.rate.bpm_x100, 12000); /* not yet */
    p = jim_clock_publish(&c);
    CHECK_EQ_I(p->bpm_x100, 6000);
    CHECK_EQ_I(p->tick, tick);
    const int64_t drift = (int64_t)p->tick_fraction - (int64_t)fraction;
    CHECK(drift < 2000 && drift > -2000); /* the same place in the tick, to 1 part in 2 million */
    CHECK_EQ_I(p->frames_per_tick_q16, 2 * 15052800);
    /* two posts before a publish: the later wins */
    jim_clock_set_tempo(&c, 9000);
    jim_clock_set_tempo(&c, 15000);
    CHECK_EQ_I(jim_clock_publish(&c)->bpm_x100, 15000);
    /* clamped */
    jim_clock_set_tempo(&c, 50000);
    CHECK_EQ_I(jim_clock_publish(&c)->bpm_x100, JIM_CLOCK_BPM_MAX);
}

/* Moved to a frame (the tape's cue): the tick it is in and the Q16 frames into it, against the reference, to a 256th of
 * a frame, at every tempo's extremes and between, frames from 0 to the most; a beat's frame exactly on its tick. */
static void test_locate(void)
{
    static const uint16_t tempos[] = { 4000, 6000, 9731, 12000, 17777, 30000 };
    for (unsigned t = 0; t < sizeof tempos / sizeof tempos[0]; t++) {
        jim_clock_counter c;
        jim_clock_init(&c, tempos[t], 4);
        const uint64_t length = c.rate.frames_per_tick_q16;
        for (int i = 0; i < 2000; i++) {
            const uint32_t frames = i == 0 ? 0u : i == 1 ? JIM_CLOCK_LOCATE_MAX : lcg() % (JIM_CLOCK_LOCATE_MAX + 1u);
            jim_clock_advance(&c, 777); /* from anywhere */
            jim_clock_locate(&c, frames);
            const uint64_t pos = (uint64_t)frames << 16;
            CHECK_EQ_I(c.tick, (uint32_t)(pos / length));
            const int64_t err = (int64_t)c.phase - (int64_t)(pos % length);
            CHECK(err >= 0 && err < 256); /* the Q8 start rounded down: the phase at most a 256th of a frame over */
            CHECK(c.phase < length);
        }
    }
    jim_clock_counter c;
    jim_clock_init(&c, 12000, 4);
    jim_clock_advance(&c, 12345);
    jim_clock_locate(&c, 88200); /* a 4/4 bar at 120 BPM: the second bar's first frame */
    CHECK_EQ_I(c.tick, 4 * JIM_PPQN);
    CHECK_EQ_I(c.phase, 0);
    jim_clock_locate(&c, 1000); /* 4.3537 ticks: 81.25 frames into tick 4 */
    CHECK_EQ_I(c.tick, 4);
    CHECK_EQ_I(c.phase, 5324800);
    jim_clock_locate(&c, JIM_CLOCK_LOCATE_MAX + 1u); /* past the most: unchanged */
    CHECK_EQ_I(c.tick, 4);
}

/* The state's tempo and rate (ADR 0012), followed by the main loop: heard at tempo x rate, posted once a change. */
static void test_follow(void)
{
    jim_clock_counter c;
    jim_clock_init(&c, 12000, 4);
    jim_clock_follow(&c, 9000, 65536);
    const jim_clock *p = jim_clock_publish(&c);
    CHECK_EQ_I(p->bpm_x100, 9000);
    const uint32_t seq = c.posted_seq;
    jim_clock_follow(&c, 9000, 65536); /* unchanged: nothing posted */
    CHECK_EQ_I(c.posted_seq, seq);
    jim_clock_follow(&c, 0, 65536); /* no tempo: kept */
    CHECK_EQ_I(c.posted_seq, seq);
    jim_clock_follow(&c, 12000, 131072); /* the tape an octave up: heard at 240, the grid still 120's */
    p = jim_clock_publish(&c);
    CHECK_EQ_I(p->bpm_x100, 24000);
    CHECK_EQ_I(p->frames_per_tick_q16, 15052800u / 2u);
    CHECK_EQ_I(c.rate.grid_q16, 15052800u);
}

/* A LOCATE is in frames as recorded, on the grid, whatever the rate: at twice the rate the same tick, as far into its
 * (half as long) heard tick. */
static void test_locate_at_a_rate(void)
{
    jim_clock_counter c;
    jim_clock_init(&c, 12000, 4);
    jim_clock_follow(&c, 12000, 131072);
    jim_clock_publish(&c);
    jim_clock_locate(&c, 88200); /* a bar at 120 on the tape */
    CHECK_EQ_I(c.tick, 4 * JIM_PPQN);
    CHECK_EQ_I(c.phase, 0);
    jim_clock_locate(&c, 1000); /* 81.25 frames into tick 4 on the grid: 40.625 heard */
    CHECK_EQ_I(c.tick, 4);
    CHECK(c.phase >= 2662400u - 2u && c.phase <= 2662400u + 2u);
}

int main(void)
{
    RUN(test_mul_hi);
    RUN(test_rates);
    RUN(test_fraction_round_trip);
    RUN(test_no_drift);
    RUN(test_block_size_invariance);
    RUN(test_reader);
    RUN(test_tempo_change);
    RUN(test_locate);
    RUN(test_follow);
    RUN(test_locate_at_a_rate);
    RUN(test_grid_place);
    return test_summary();
}
