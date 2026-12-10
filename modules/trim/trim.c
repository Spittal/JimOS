/*
 * trim: a level on the master, before the master's effects (E300, E332).
 *
 * The example of the type master (ADR 0020, section 3; docs/modules.md, "The manifest by type"): the page on
 * mixer mode's T2 and, because it has a process(), the first stage on the master's stereo sound: after the mixer,
 * before the effects rack, the recorder, the click and the output. Small on purpose: one parameter, the page drawn by the core from it
 * (the kit's blocks). A master module without a process() would be a page only.
 *
 * The level glides to its new value (1/128 of the way each sample, about 3 ms), so a turn doesn't zipper and the
 * output is the same whatever the host's block size. At the top (where it starts) the sound passes as it came, bit
 * for bit.
 */
#include "jim/engines/trim.h"

#include "jim/dsp/fixed.h"

#define SMOOTH_SHIFT 7

typedef struct trim_state {
    q31 level, target; /* 0..Q31_MAX, gliding */
} trim_state;

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    (void)config;
    trim_state *s = state;
    s->level = s->target = q15_to_q31(jim_engine_trim.params[TRIM_PARAM_LEVEL].initial);
}

static void handle_event(void *state, const jim_event *event)
{
    trim_state *s = state;
    if (event->type == JIM_EVENT_PARAM && event->param == TRIM_PARAM_LEVEL) {
        s->target = q15_to_q31(event->value < 0 ? 0 : event->value);
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    trim_state *s = state;
    const q31 top = q15_to_q31(Q15_MAX);
    q31 level = s->level;
    for (uint32_t n = 0; n < frames; n++) {
        const q31 l = in_left ? in_left[n] : 0, r = in_right ? in_right[n] : 0; /* read before written: in place */
        level += (s->target - level) >> SMOOTH_SHIFT;
        const int through = level >= top - 128; /* at the top (a rising glide settles 128 below): as it came */
        out_left[n] = through ? l : q31_mul_q31(l, level);
        out_right[n] = through ? r : q31_mul_q31(r, level);
    }
    s->level = level;
}

const jim_module jim_engine_trim = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_MASTER,
    .id = "org.jimos.trim",
    .name = "trim",
    .state_size = sizeof(trim_state),
    .state_align = _Alignof(trim_state),
    .params = { [TRIM_PARAM_LEVEL] = { "level", Q15_MAX } },
    .help = { "the master's level, before its effects" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
};
