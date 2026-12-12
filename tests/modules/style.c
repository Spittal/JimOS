/*
 * style: the core's test expression page (modules.h): the synth channel's, or with TEST_DRUM the drum channel's.
 * The four encoders ask the expression service for four of the channel's settings, a percent a detent, and show
 * what the state has: the first four (the drum's envelope plays by them; the synth's voices keep theirs for a page),
 * but the synth's orange is the bend range (jim/dsp/voice.h's setting 7), which a held note is heard to follow.
 * No audio.
 */
#include "modules.h"

#include "jim/gfx.h"

#ifdef TEST_DRUM
#define KIND JIM_MODULE_DRUM_EXPRESSION
#define NAMES { "attack", 0 }, { "middle", 0 }, { "release", 0 }, { "region", 0 }
#define SETTING(param) (param)
#else
#define KIND JIM_MODULE_SYNTH_EXPRESSION
#define NAMES { "one", 0 }, { "two", 0 }, { "three", 0 }, { "bend", 0 }
#define SETTING(param) ((param) == 3u ? 7u : (param))
#endif
#ifndef TEST_ID
#define TEST_ID "test.style"
#define TEST_NAME "style"
#endif

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    *(const jim_expression_service **)state = config ? config->expression : 0;
}

static JIM_COLD void handle_event(void *state, const jim_event *e)
{
    const jim_expression_service *style = *(const jim_expression_service **)state;
    if (e->type == JIM_EVENT_TURN && style && e->param < JIM_ENCODERS) {
        (void)jim_expression_set(style, SETTING(e->param), style->state->setting[SETTING(e->param)] + e->value * 328);
    }
}

static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const jim_expression_service *style = *(const jim_expression_service *const *)state;
    if (!style || param >= JIM_ENCODERS || max < 12u) {
        return -2;
    }
    const int32_t value = style->state->setting[SETTING(param)];
    jim_decimal(text, (value * 100 + Q15_MAX / 2) / Q15_MAX);
    return (int)(value * 1000 / Q15_MAX);
}

const jim_module jim_test_style = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = KIND,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(const jim_expression_service *),
    .state_align = _Alignof(const jim_expression_service *),
    .endless = 0xFu,
    .params = { NAMES },
    .help = { "the core's test expression page" },
    .init = init,
    .handle_event = handle_event,
    .show = show,
};
