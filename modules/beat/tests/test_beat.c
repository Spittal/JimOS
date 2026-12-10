/*
 * beat's tests (docs/modules.md, "Testing"): run on this computer with `jimos module test DIR`. The transport is the
 * test's own table (a state it sets, requests it notes): a turn asks for the tempo; the click sounds on a beat
 * while the transport plays, and not while it is stopped.
 */
#include "jim/engines/beat.h"
#include "support/test.h"
#include "support/transport_quiet.h"

static uint64_t memory[16];
static jim_transport_status song;
static uint32_t asked; /* the tempo last asked for */

static int take_tempo(const jim_transport_service *t, uint32_t bpm_x100)
{
    (void)t;
    asked = bpm_x100;
    return 0;
}

static void *fresh(void)
{
    static jim_transport_service transport = JIM_TRANSPORT_QUIET(&song);
    transport.set_tempo = take_tempo;
    CHECK(jim_engine_beat.state_size <= sizeof memory);
    for (uint32_t i = 0; i < sizeof memory / sizeof memory[0]; i++) {
        memory[i] = 0;
    }
    song = (jim_transport_status){ .tempo_x100 = 12000 };
    song.clock.frames_per_tick_q16 = 15052800u; /* 120 BPM: 229.6875 frames a tick */
    song.clock.beats_per_bar = 4;
    asked = 0;
    const jim_module_config config = { .max_frames = 64u, .transport = &transport };
    jim_engine_beat.init(memory, &config);
    return memory;
}

static void a_turn_asks_for_the_tempo(void)
{
    void *s = fresh();
    const jim_event up = { 0, JIM_EVENT_TURN, 0, 0, BEAT_PARAM_TEMPO, 3 };
    jim_engine_beat.handle_event(s, &up);
    CHECK_EQ_I(asked, 12300);
}

/* Two blocks, the second starting in tick `tick` (the first in the tick before it): the second's peak. */
static q31 peak_at(uint32_t tick, uint8_t running)
{
    static q31 left[64], right[64];
    void *s = fresh();
    song.clock.running = running;
    song.clock.tick = tick - 1u;
    jim_engine_beat.process(s, 0, 0, left, right, 64);
    song.clock.tick = tick;
    jim_engine_beat.process(s, 0, 0, left, right, 64);
    q31 peak = 0;
    for (uint32_t i = 0; i < 64; i++) {
        peak = left[i] > peak ? left[i] : peak;
    }
    return peak;
}

static void a_click_on_the_beat(void)
{
    CHECK(peak_at(96, 1) > Q31_MAX / 100); /* tick 96 starts the second beat */
    CHECK_EQ_I(peak_at(95, 1), 0);         /* not a beat */
    CHECK_EQ_I(peak_at(96, 0), 0);         /* stopped */
}

int main(void)
{
    RUN(a_turn_asks_for_the_tempo);
    RUN(a_click_on_the_beat);
    return test_summary();
}
