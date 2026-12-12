#include "jim/runtime/runner.h"

static void zero_bytes(void *memory, size_t size)
{
    unsigned char *bytes = memory;
    for (size_t i = 0; i < size; i++) {
        bytes[i] = 0;
    }
}

static int events_sorted(const jim_event *events, size_t count)
{
    for (size_t i = 1; i < count; i++) {
        if (events[i].frame < events[i - 1].frame) {
            return 0;
        }
    }
    return 1;
}

jim_runner_status jim_runner_init(jim_runner *runner, const jim_module *engine,
                                  void *state, size_t state_capacity, uint32_t max_frames,
                                  const jim_event *events, size_t event_count)
{
    if (engine->abi_version != JIM_MODULE_ABI_VERSION) {
        return JIM_RUNNER_ABI_MISMATCH;
    }
    if (state_capacity < engine->state_size) {
        return JIM_RUNNER_STATE_TOO_SMALL;
    }
    if (((uintptr_t)state & (engine->state_align - 1u)) != 0) {
        return JIM_RUNNER_STATE_MISALIGNED;
    }
    if (!events_sorted(events, event_count)) {
        return JIM_RUNNER_EVENTS_UNSORTED;
    }

    *runner = (jim_runner){
        .engine = engine,
        .state = state,
        .max_frames = max_frames,
        .events = events,
        .event_count = event_count,
    };
    zero_bytes(state, engine->state_size);
    jim_expression_host_init_for(&runner->style, engine->kind);
    jim_module_config config = { .max_frames = max_frames, .expression = &runner->style.service };
    engine->init(state, &config);
    return JIM_RUNNER_OK;
}

void jim_runner_render(jim_runner *runner, q31 *left, q31 *right, uint32_t frames)
{
    const jim_module *engine = runner->engine;
    uint32_t done = 0;
    while (done < frames) {
        uint32_t now = runner->frame + done;
        while (runner->next_event < runner->event_count
               && runner->events[runner->next_event].frame <= now) {
            const jim_event *e = &runner->events[runner->next_event++];
            if (e->type == JIM_HOST_EVENT_EXPRESSION) { /* the host's own: the engine reads it (E283) */
                jim_expression_host_set(&runner->style, e->param, e->value);
            } else {
                engine->handle_event(runner->state, e);
            }
        }
        uint32_t span = frames - done;
        if (runner->next_event < runner->event_count) {
            uint32_t until_event = runner->events[runner->next_event].frame - now;
            if (until_event < span) {
                span = until_event;
            }
        }
        engine->process(runner->state, 0, 0, left + done, right + done, span);
        done += span;
    }
    runner->frame += frames;
}
