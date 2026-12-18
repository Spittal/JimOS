/*
 * feed: the core's test input (modules.h). The platform's input, asked for by its route (TEST_ROUTE: the mic; the
 * second one built from this, the line in) at init and when its page is shown, and passed on. White asks the input
 * service for a gain, 1 dB a detent, and shows the one the state has. It sends what it passes on over USB while
 * settings' "usb out" chooses it (issue #124).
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

typedef struct feed_state {
    const jim_input_service *input;
    const jim_usb_out_status *usb_out;
} feed_state;

static void init(void *state, const jim_module_config *config)
{
    feed_state *s = state;
    s->input = config ? config->input : 0;
    s->usb_out = config && config->usb_out ? config->usb_out->state : 0;
    (void)jim_input_route(s->input, TEST_ROUTE);
}

static void handle_event(void *state, const jim_event *e)
{
    const jim_input_service *input = ((const feed_state *)state)->input;
    if (e->type == JIM_EVENT_SHOWN && e->value) {
        (void)jim_input_route(input, TEST_ROUTE);
    } else if (e->type == JIM_EVENT_TURN && e->param == GAIN && input) {
        (void)jim_input_gain(input, input->state->gain_half_db + 2 * (int32_t)e->value);
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = in_left ? in_left[n] : 0;
        right[n] = in_right ? in_right[n] : 0;
    }
    (void)jim_usb_out_add(((const feed_state *)state)->usb_out, 0, left, right, frames);
}

static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const jim_input_service *input = ((const feed_state *)state)->input;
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
    .state_size = sizeof(feed_state),
    .state_align = _Alignof(feed_state),
    .endless = 1u << GAIN,
    .params = { [GAIN] = { "gain", 0 } },
    .help = { "the core's test input" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .show = show,
};
