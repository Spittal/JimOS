/*
 * count: the core's test utility on the kit's blocks (modules.h). Blue's detents counted (endless), green a value
 * the host keeps; an orange tap clears the count.
 */
#include "modules.h"

#include "jim/gfx.h"

#ifndef TEST_ID
#define TEST_ID "test.count"
#define TEST_NAME "count"
#endif

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    (void)state, (void)config;
}

static JIM_COLD void handle_event(void *state, const jim_event *e)
{
    int32_t *turns = state;
    if (e->type == JIM_EVENT_TURN && e->param == 0) {
        *turns += e->value;
    } else if (e->type == JIM_EVENT_TAP && e->param == 3) {
        *turns = 0;
    }
}

static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    if (param != 0 || max < 12u) {
        return -2;
    }
    jim_decimal(text, *(const int32_t *)state);
    return -1;
}

const jim_module jim_test_count = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_UTILITY,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(int32_t),
    .state_align = _Alignof(int32_t),
    .endless = 1u,
    .params = { { "turns", 0 }, { "value", 16384 } },
    .taps = { 0, 0, 0, "clear" },
    .help = { "the core's test utility" },
    .init = init,
    .handle_event = handle_event,
    .show = show,
};
