/*
 * feed: the core's test input (modules.h). The platform's input, asked for by its route (TEST_ROUTE: the mic; the
 * second one built from this, the line in) at init and when its page is shown, and passed on. White asks the input
 * service for a gain, 1 dB a detent, and shows the one the state has.
 */
#include "modules.h"

#include "jim/gfx.h"

#ifndef TEST_ID
#define TEST_ID "test.feed"
#define TEST_NAME "feed"
#endif
#ifndef TEST_ROUTE
#define TEST_ROUTE JIM_ROUTE_MIC
#endif
#define GAIN 2u

static void init(void *state, const jim_module_config *config)
{
    const jim_input_service *input = config ? config->input : 0;
    *(const jim_input_service **)state = input;
    (void)jim_input_route(input, TEST_ROUTE);
}

static void handle_event(void *state, const jim_event *e)
{
    const jim_input_service *input = *(const jim_input_service **)state;
    if (e->type == JIM_EVENT_SHOWN && e->value) {
        (void)jim_input_route(input, TEST_ROUTE);
    } else if (e->type == JIM_EVENT_TURN && e->param == GAIN && input) {
        (void)jim_input_gain(input, input->state->gain_half_db + 2 * (int32_t)e->value);
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    (void)state;
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = in_left ? in_left[n] : 0;
        right[n] = in_right ? in_right[n] : 0;
    }
}

static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const jim_input_service *input = *(const jim_input_service *const *)state;
    if (param != GAIN || !input || max < 12u) {
        return -2;
    }
    jim_decimal(text, input->state->gain_half_db / 2);
    jim_str_append(text, (int)max, " dB");
    return (input->state->gain_half_db + 48) * 1000 / 128;
}

const jim_module jim_test_feed = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_INPUT,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(const jim_input_service *),
    .state_align = _Alignof(const jim_input_service *),
    .endless = 1u << GAIN,
    .params = { [GAIN] = { "gain", 0 } },
    .help = { "the core's test input" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .show = show,
};
