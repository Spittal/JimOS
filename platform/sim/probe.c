/*
 * The probe module (M4.2): a simulator-only module that exercises the module ABI's controls, so sessions can test
 * the host: a shift layer (its parameters named "fine1".."fine4"), and taps: tapping encoder 1 starts a steady tone,
 * shift + tapping it stops it. Its level is encoder 1.
 */
#include "probe.h"

typedef struct probe_state {
    int on;
    q15 level;
    uint32_t phase;
} probe_state;

static void init(void *state, const jim_module_config *config)
{
    (void)config;
    probe_state *s = state;
    s->level = 16384;
}

static void handle_event(void *state, const jim_event *event)
{
    probe_state *s = state;
    if (event->type == JIM_EVENT_TAP) {
        s->on = event->param == 0 ? 1 : event->param == JIM_PARAM_SHIFT ? 0 : s->on;
    } else if (event->type == JIM_EVENT_PARAM && event->param == 0) {
        s->level = event->value;
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    (void)in_left;
    (void)in_right;
    probe_state *s = state;
    for (uint32_t i = 0; i < frames; i++) {
        s->phase += 1u << 26; /* a square wave, 64 frames a cycle */
        const q31 v = s->on ? ((s->phase >> 31) ? (q31)s->level << 16 : -((q31)s->level << 16)) : 0;
        out_left[i] = out_right[i] = v;
    }
}

const jim_module jim_module_probe = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = "org.jimos.probe",
    .name = "probe",
    .state_size = sizeof(probe_state),
    .state_align = _Alignof(probe_state),
    .params = {
        { "level", 16384 }, { "two", 0 }, { "three", 0 }, { "four", 0 },
        { "fine1", 0 }, { "fine2", 0 }, { "fine3", 0 }, { "fine4", 0 },
    },
    .taps = { "on", 0, 0, 0, "off", 0, 0, 0 },
    .help = { "tap blue: tone on", "shift + tap blue: off" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
};
