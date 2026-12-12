/*
 * ramp: the core's test modulator (modules.h). A ramp from the bottom to the top and again: blue its rate (0.1 to
 * 10 Hz), green its depth; both on the modulators list. White and orange are the host's (the target).
 */
#include "modules.h"

#ifndef TEST_ID
#define TEST_ID "test.ramp"
#define TEST_NAME "ramp"
#endif

typedef struct ramp_state {
    uint32_t phase, increment;
    q15 depth;
} ramp_state;

static void set(ramp_state *s, unsigned p, q15 v)
{
    v = v < 0 ? 0 : v;
    if (p == 0) {
        s->increment = (1u + (uint32_t)v * 99u / Q15_MAX) * 9739u; /* 2^32 / 44100 / 10: a tenth of a hertz */
    } else if (p == 1) {
        s->depth = v;
    }
}

static void init(void *state, const jim_module_config *config)
{
    (void)config;
    set(state, 0, jim_test_ramp.params[0].initial);
    set(state, 1, jim_test_ramp.params[1].initial);
}

static void handle_event(void *state, const jim_event *e)
{
    if (e->type == JIM_EVENT_PARAM) {
        set(state, e->param, e->value);
    }
}

static q15 modulate(void *state, uint32_t frames)
{
    ramp_state *s = state;
    s->phase += s->increment * frames;
    return (q15)(((int32_t)(s->phase >> 16) - 32768) * s->depth / 32768);
}

const jim_module jim_test_ramp = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_MODULATOR,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(ramp_state),
    .state_align = _Alignof(ramp_state),
    .listed = { 1, 2, 0 },
    .params = { { "rate", 8000 }, { "depth", 16384 } },
    .help = { "the core's test modulator" },
    .init = init,
    .handle_event = handle_event,
    .modulate = modulate,
};
