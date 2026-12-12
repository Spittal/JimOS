/*
 * Runner: drives one engine through a timeline of events.
 *
 * The runner keeps the timing contract of jim/module.h as a host must: it splits render calls so every event lands on
 * its exact frame. Test support (tests/support/runner), not part of the OS, whose own host is core/os's audio path:
 * it serves the module tests' golden renders, the offline renderer (jimos-render) and the unit's hello image, so
 * all of them hear identical results.
 */
#ifndef JIM_RUNTIME_RUNNER_H
#define JIM_RUNTIME_RUNNER_H

#include <stddef.h>
#include <stdint.h>

#include "jim/module.h"
#include "jim/expression_host.h"

typedef enum jim_runner_status {
    JIM_RUNNER_OK = 0,
    JIM_RUNNER_ABI_MISMATCH,
    JIM_RUNNER_STATE_TOO_SMALL,
    JIM_RUNNER_STATE_MISALIGNED,
    JIM_RUNNER_EVENTS_UNSORTED,
} jim_runner_status;

typedef struct jim_runner {
    const jim_module *engine;
    void *state;
    uint32_t max_frames;
    uint32_t frame;          /* frames rendered so far */
    const jim_event *events; /* sorted by frame */
    size_t event_count;
    size_t next_event;
    /* E283: the channel's expression, as the core keeps it for an instrument (config.expression): the dsp's own
     * settings until the timeline sets one (JIM_HOST_EVENT_EXPRESSION). The engine points into it: a runner stays
     * where it was initialised. */
    jim_expression_host style;
} jim_runner;

/*
 * Bind an engine to caller-provided state memory and an event timeline.
 * Zeroes the state and calls the engine's init. Nothing is allocated.
 */
jim_runner_status jim_runner_init(jim_runner *runner, const jim_module *engine,
                                  void *state, size_t state_capacity, uint32_t max_frames,
                                  const jim_event *events, size_t event_count);

/* Render the next `frames` frames (at most max_frames), applying due events. */
void jim_runner_render(jim_runner *runner, q31 *left, q31 *right, uint32_t frames);

#endif
