/*
 * disc: the core's test recorder (modules.h): a stand-in where a core test needs the place filled. It records
 * nothing: the master passed on, and a page with a value on blue.
 */
#include "modules.h"

#ifndef TEST_ID
#define TEST_ID "test.disc"
#define TEST_NAME "disc"
#endif

static void init(void *state, const jim_module_config *config)
{
    (void)state, (void)config;
}

static void handle_event(void *state, const jim_event *e)
{
    (void)state, (void)e;
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    (void)state;
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = in_left[n];
        right[n] = in_right[n];
    }
}

const jim_module jim_test_disc = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_RECORDER,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = 4,
    .state_align = 4,
    .params = { { "value", 16384 } },
    .help = { "the core's test recorder" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
};
