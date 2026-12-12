/*
 * trim: the core's test master module (modules.h). Blue a level over the mixer's sound, before the master's effects;
 * in place.
 */
#include "modules.h"

#include "jim/dsp/fixed.h"

#ifndef TEST_ID
#define TEST_ID "test.trim"
#define TEST_NAME "trim"
#endif

static void init(void *state, const jim_module_config *config)
{
    (void)config;
    *(q15 *)state = jim_test_trim.params[0].initial;
}

static void handle_event(void *state, const jim_event *e)
{
    if (e->type == JIM_EVENT_PARAM && e->param == 0) {
        *(q15 *)state = e->value < 0 ? 0 : e->value;
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    const q15 level = *(const q15 *)state;
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = q31_mul_q15(in_left[n], level);
        right[n] = q31_mul_q15(in_right[n], level);
    }
}

const jim_module jim_test_trim = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_MASTER,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(q15),
    .state_align = _Alignof(q15),
    .params = { { "level", Q15_MAX } },
    .help = { "the core's test master" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
};
