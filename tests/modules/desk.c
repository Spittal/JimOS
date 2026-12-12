/*
 * desk: the core's test mixer (modules.h): a stand-in where a core test needs the place filled. The multitrack's
 * tracks and the live sound summed, under blue's level.
 */
#include "modules.h"

#include "jim/dsp/fixed.h"

#ifndef TEST_ID
#define TEST_ID "test.desk"
#define TEST_NAME "desk"
#endif

typedef struct desk_state {
    const jim_tracks_service *tracks;
    q15 level;
} desk_state;

static void init(void *state, const jim_module_config *config)
{
    desk_state *s = state;
    s->tracks = config ? config->tracks : 0;
    s->level = jim_test_desk.params[0].initial;
}

static void handle_event(void *state, const jim_event *e)
{
    desk_state *s = state;
    if (e->type == JIM_EVENT_PARAM && e->param == 0) {
        s->level = e->value < 0 ? 0 : e->value;
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    const desk_state *s = state;
    const jim_tracks_status *tracks = s->tracks ? s->tracks->state : 0;
    for (uint32_t n = 0; n < frames; n++) {
        q31 sum = 0;
        for (uint32_t t = 0; tracks && t < tracks->lent; t++) {
            sum += tracks->track[t][n] >> 2;
        }
        left[n] = q31_mul_q15(q31_add_sat(in_left[n], sum), s->level);
        right[n] = q31_mul_q15(q31_add_sat(in_right[n], sum), s->level);
    }
}

const jim_module jim_test_desk = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_MIXER,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(desk_state),
    .state_align = _Alignof(desk_state),
    .params = { { "level", Q15_MAX } },
    .help = { "the core's test mixer" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
};
