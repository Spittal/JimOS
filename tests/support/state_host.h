/*
 * A test's host for the core's state (ABI 7, ADR 0012): the state a module reads (host_state) and the post() it calls,
 * which runs the core's reducer at once and copies what it decided into the state (the ticks stay the test's: it sets
 * host_state.transport.clock and grid_q16 itself). Every action is kept, in order, in host_log; the last LOCATE in
 * host_locate (-1: none since host_reset).
 */
#ifndef JIM_TEST_STATE_HOST_H
#define JIM_TEST_STATE_HOST_H

#include "../../core/os/src/state.h"

static jim_state_work host_work;
static jim_state host_state;
static jim_action host_log[256];
static unsigned host_logged;
static int32_t host_locate = -1;

static inline void host_sync(void)
{
    const jim_state *w = &host_work.state;
    host_state.transport.tempo_x100 = w->transport.tempo_x100;
    host_state.transport.rate_q16 = w->transport.rate_q16;
    host_state.transport.armed = w->transport.armed;
    host_state.transport.recording = w->transport.recording;
    host_state.transport.clock.running = w->transport.clock.running;
    host_state.transport.clock.beats_per_bar = w->transport.clock.beats_per_bar;
    host_state.input = w->input;
    host_state.changed_by = w->changed_by;
    host_state.groove = w->groove;
    host_state.radio = w->radio; /* E212 */
}

/* The starting state, with a clock: `frames_per_tick_q16` heard and on the grid (0: none), at bpm_x100, in `beats`. */
static inline void host_reset(uint32_t frames_per_tick_q16, uint16_t bpm_x100, uint8_t beats)
{
    jim_state_init(&host_work);
    host_work.state.transport.tempo_x100 = bpm_x100 ? bpm_x100 : 12000u;
    host_work.state.transport.clock.beats_per_bar = beats ? beats : 4u;
    host_state = (jim_state){ 0 };
    host_state.transport.clock.frames_per_tick_q16 = frames_per_tick_q16;
    host_state.transport.clock.bpm_x100 = bpm_x100;
    host_state.transport.grid_q16 = frames_per_tick_q16;
    host_sync();
    host_logged = 0;
    host_locate = -1;
}

static inline int host_post(const void *self, const jim_action *a)
{
    (void)self;
    if (host_logged < sizeof host_log / sizeof host_log[0]) {
        host_log[host_logged++] = *a;
    }
    jim_state_reduce(&host_work, a);
    if (host_work.locate) {
        host_work.locate = 0;
        host_locate = (int32_t)host_work.locate_frames;
    }
    host_sync();
    return 0;
}

/* How many actions of `type` were posted since host_reset; the last one's value in *value (if any). */
static inline unsigned host_posted(uint8_t type, int32_t *value)
{
    unsigned n = 0;
    for (unsigned i = 0; i < host_logged; i++) {
        if (host_log[i].type == type) {
            n++;
            if (value) {
                *value = host_log[i].value;
            }
        }
    }
    return n;
}

#endif
