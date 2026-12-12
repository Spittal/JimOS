/*
 * octave: the core's test note effect (modules.h). Each note played, and one above it: blue the interval in
 * semitones (12 at first). What a note started, its note-off ends.
 */
#include "modules.h"

#include "jim/gfx.h"

#ifndef TEST_ID
#define TEST_ID "test.octave"
#define TEST_NAME "octave"
#endif
#define PENDING 8u

typedef struct octave_state {
    jim_event pending[PENDING];
    uint32_t count;
    uint8_t interval;
    uint8_t above[128]; /* each key's second note + 1 while it sounds */
} octave_state;

static uint8_t interval_of(q15 value)
{
    return (uint8_t)(((value < 0 ? 0 : value) * 12 + Q15_MAX / 2) / Q15_MAX);
}

static void init(void *state, const jim_module_config *config)
{
    (void)config;
    ((octave_state *)state)->interval = interval_of(jim_test_octave.params[0].initial);
}

static void handle_event(void *state, const jim_event *e)
{
    octave_state *s = state;
    if ((e->type == JIM_EVENT_NOTE_ON || e->type == JIM_EVENT_NOTE_OFF) && s->count < PENDING) {
        s->pending[s->count++] = *e;
    } else if (e->type == JIM_EVENT_PARAM && e->param == 0) {
        s->interval = interval_of(e->value);
    } else if (e->type == JIM_EVENT_STOP) {
        s->count = 0;
        for (unsigned i = 0; i < 128u; i++) {
            s->above[i] = 0;
        }
    }
}

static uint32_t notes(void *state, uint32_t frames, jim_event *out, uint32_t max)
{
    (void)frames;
    octave_state *s = state;
    uint32_t n = 0;
    for (uint32_t i = 0; i < s->count && n + 2u <= max; i++) {
        jim_event e = s->pending[i];
        const uint8_t key = e.note & 127u;
        e.frame = 0;
        out[n++] = e;
        if (e.type == JIM_EVENT_NOTE_ON && s->interval && key + s->interval < 128u) {
            s->above[key] = (uint8_t)(key + s->interval + 1u);
        } else if (e.type == JIM_EVENT_NOTE_ON || !s->above[key]) {
            continue;
        }
        e.note = (uint8_t)(s->above[key] - 1u);
        e.value = 0;
        out[n++] = e;
        s->above[key] = e.type == JIM_EVENT_NOTE_ON ? s->above[key] : 0u;
    }
    s->count = 0;
    return n;
}

static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const octave_state *s = state;
    if (param != 0 || max < 8u) {
        return -2;
    }
    jim_decimal(text, s->interval);
    jim_str_append(text, (int)max, " st");
    return s->interval * 1000 / 12;
}

const jim_module jim_test_octave = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_NOTE,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(octave_state),
    .state_align = _Alignof(octave_state),
    .params = { { "interval", Q15_MAX } },
    .help = { "the core's test note effect" },
    .init = init,
    .handle_event = handle_event,
    .notes = notes,
    .show = show,
};
