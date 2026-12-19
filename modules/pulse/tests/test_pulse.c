/*
 * pulse's tests (docs/modules.md, "Testing"), driven by the core's clock (the module host's clock alone): on the left
 * a pulse on every eighth note's tick, or sixteenth's, starting on its exact frame, while the transport runs, and
 * nothing while stopped; on the right the sound in mono; the same whatever the host's block size.
 */
#include "jim/engines/pulse.h"

#include <stddef.h>

#include "support/module_host.h"
#include "support/transport_quiet.h"
#include "support/test.h"

#define FRAMES 44100u
#define LEVEL ((q31)29204 << 16) /* the pulse at first: q15_to_q31(29204) */
#define LENGTH 220u              /* 5 ms */

/* 120 BPM: a tick is 229.6875 frames; the first frame at or after tick t */
#define TICK(t) ((uint32_t)(((t) * 2296875u + 9999u) / 10000u))

static uint64_t memory[64];
static jim_transport_status shared;
static const jim_transport_service transport = JIM_TRANSPORT_QUIET(&shared);
static q31 left[FRAMES], right[FRAMES], in_l[64], in_r[64];

static void *fresh(void)
{
    CHECK(jim_engine_pulse.state_size <= sizeof memory);
    for (uint32_t i = 0; i < sizeof memory / sizeof memory[0]; i++) {
        memory[i] = 0;
    }
    jim_host_clock_start(12000u, 4);
    shared = (jim_transport_status){ 0 };
    shared.clock = *jim_host_clock_publish();
    const jim_module_config config = { .max_frames = 64u, .transport = &transport };
    jim_engine_pulse.init(memory, &config);
    return memory;
}

static void set(void *s, uint32_t param, q15 value)
{
    const jim_event e = { .type = JIM_EVENT_PARAM, .param = (uint8_t)param, .value = value };
    jim_engine_pulse.handle_event(s, &e);
}

/* `frames` frames in blocks of `block`, the transport running from frame `from` (never: FRAMES), the input a ramp
 * (left) and its negative halved (right); the clock moves only while it runs. */
static void render(void *s, uint32_t block, uint32_t from)
{
    for (uint32_t at = 0; at < FRAMES;) {
        const uint32_t n = FRAMES - at < block ? FRAMES - at : block;
        const uint32_t m = at < from && from - at < n ? from - at : n; /* a block ends where it starts */
        for (uint32_t i = 0; i < m; i++) {
            in_l[i] = (q31)((at + i) << 12);
            in_r[i] = -(in_l[i] >> 1);
        }
        const int running = at >= from;
        shared.clock = *jim_host_clock_publish();
        shared.clock.running = (uint8_t)running;
        jim_engine_pulse.process(s, in_l, in_r, in_l, in_r, m); /* in place, as the rack calls it */
        for (uint32_t i = 0; i < m; i++) {
            left[at + i] = in_l[i];
            right[at + i] = in_r[i];
        }
        if (running) {
            jim_host_clock_advance(m);
        }
        at += m;
    }
}

/* Every frame of the left: the pulse within LENGTH of a start in `starts`, else silence. */
static int left_is(const uint32_t *starts, uint32_t count)
{
    uint32_t k = 0, bad = 0;
    for (uint32_t f = 0; f < FRAMES; f++) {
        while (k + 1u < count && f >= starts[k + 1u]) {
            k++;
        }
        const int on = count && f >= starts[k] && f < starts[k] + LENGTH;
        bad += left[f] != (on ? LEVEL : 0);
    }
    return bad == 0u;
}

static void stopped_left_silent_right_mono(void)
{
    void *s = fresh();
    render(s, 64, FRAMES);
    CHECK(left_is(NULL, 0));
    for (uint32_t f = 0; f < FRAMES; f += 97) {
        const q31 l = (q31)(f << 12), r = -(l >> 1);
        CHECK_EQ_I(right[f], (l >> 1) + (r >> 1));
    }
}

/* Eighth notes from the song's start: ticks 0, 48, 96 ..., the first sent as the transport starts. */
static void eighths(void)
{
    void *s = fresh();
    render(s, 64, 0);
    uint32_t starts[64], n = 0;
    for (uint32_t t = 0; TICK(t) < FRAMES; t += 48) {
        starts[n++] = TICK(t);
    }
    CHECK_EQ_I(n, 4); /* a second at 120 BPM: two beats */
    CHECK(left_is(starts, n));
}

static void sixteenths(void)
{
    void *s = fresh();
    set(s, PULSE_PARAM_RATE, Q15_MAX);
    render(s, 64, 0);
    uint32_t starts[64], n = 0;
    for (uint32_t t = 0; TICK(t) < FRAMES; t += 24) {
        starts[n++] = TICK(t);
    }
    CHECK(left_is(starts, n));
}

/* Started mid-block, the clock at tick 0: the first pulse is on the start's frame. */
static void starts_on_its_frame(void)
{
    void *s = fresh();
    render(s, 64, 1000);
    uint32_t starts[64], n = 0;
    for (uint32_t t = 0; 1000u + TICK(t) < FRAMES; t += 48) {
        starts[n++] = 1000u + TICK(t);
    }
    CHECK(left_is(starts, n));
}

static uint32_t hashed(uint32_t block)
{
    void *s = fresh();
    set(s, PULSE_PARAM_RATE, Q15_MAX);
    set(s, PULSE_PARAM_LENGTH, Q15_MAX);
    render(s, block, 300);
    return test_hash_stereo(TEST_HASH_START, left, right, FRAMES);
}

static void block_size_invariance(void)
{
    CHECK_EQ_I(hashed(49), hashed(64));
    CHECK_EQ_I(hashed(1), hashed(64));
}

int main(void)
{
    RUN(stopped_left_silent_right_mono);
    RUN(eighths);
    RUN(sixteenths);
    RUN(starts_on_its_frame);
    RUN(block_size_invariance);
    return test_summary();
}
