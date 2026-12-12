/*
 * gain: the core's test effect (modules.h). Blue the gain (0 to 200 %, in words), white the mix, which the effects
 * list shows. In place.
 */
#include "modules.h"

#include "jim/dsp/fixed.h"
#include "jim/gfx.h"

#ifndef TEST_ID
#define TEST_ID "test.gain"
#define TEST_NAME "gain"
#endif
enum { GAIN, UNUSED, MIX };

typedef struct gain_state {
    q15 gain, mix;
} gain_state;

static void init(void *state, const jim_module_config *config)
{
    (void)config;
    gain_state *s = state;
    s->gain = jim_test_gain.params[GAIN].initial;
    s->mix = jim_test_gain.params[MIX].initial;
}

static void handle_event(void *state, const jim_event *e)
{
    gain_state *s = state;
    if (e->type == JIM_EVENT_PARAM && (e->param == GAIN || e->param == MIX)) {
        *(e->param == GAIN ? &s->gain : &s->mix) = e->value < 0 ? 0 : e->value;
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    const gain_state *s = state;
    for (uint32_t n = 0; n < frames; n++) {
        const q31 l = in_left[n], r = in_right[n], wl = q31_mul_q15(l, s->gain), wr = q31_mul_q15(r, s->gain);
        left[n] = q31_crossfade(l, q31_add_sat(wl, wl), s->mix);
        right[n] = q31_crossfade(r, q31_add_sat(wr, wr), s->mix);
    }
}

static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const gain_state *s = state;
    if (param != GAIN || max < 12u) {
        return -2;
    }
    jim_decimal(text, (s->gain * 200 + Q15_MAX / 2) / Q15_MAX);
    jim_str_append(text, (int)max, " %");
    return s->gain * 1000 / Q15_MAX;
}

const jim_module jim_test_gain = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_EFFECT,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(gain_state),
    .state_align = _Alignof(gain_state),
    .listed = { 0, 0, MIX + 1u },
    .params = { [GAIN] = { "gain", 16384 }, [MIX] = { "mix", Q15_MAX } },
    .help = { "the core's test effect" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .show = show,
};
