/*
 * A play style for a host without the core (E283): the runner, the tests and the benchmarks give an instrument or a
 * play-style page this in config.play_style, where the OS gives the core's state (jim/module.h, "the play-style
 * service"). The settings start as the dsp's own (jim/dsp/voice.h's jim_voice_initial, jim/dsp/drum_env.h's flat
 * envelope), so an instrument plays exactly as it does with no play style at all until one is set.
 *
 * The host must stay where it is once a module has its service (the service points into it).
 */
#ifndef JIM_PLAY_STYLE_HOST_H
#define JIM_PLAY_STYLE_HOST_H

#include <stddef.h>

#include "jim/dsp/drum_env.h"
#include "jim/dsp/voice.h"
#include "jim/module.h"

/* In a host's own timeline of events: play-style setting `param` becomes `value`. Never given to a module: the host
 * applies it to its play style (jim_runner_render does). */
#define JIM_HOST_EVENT_PLAY_STYLE 7

typedef struct jim_play_style_host {
    jim_play_style_status state;
    jim_play_style_service service;
} jim_play_style_host;

/* A setting set, as the reducer does it: clamped to 0..Q15_MAX, the serial moved on. 0, or -1 for a setting the
 * channel doesn't have. */
static inline int jim_play_style_host_set(jim_play_style_host *host, uint32_t setting, int32_t value)
{
    if (setting >= host->state.count) {
        return -1;
    }
    host->state.setting[setting] = (q15)(value < 0 ? 0 : value > Q15_MAX ? Q15_MAX : value);
    host->state.serial = host->state.serial + 1u ? host->state.serial + 1u : 1u;
    return 0;
}

static inline int jim_play_style_host_request(const jim_play_style_service *style, uint32_t setting, int32_t value)
{
    jim_play_style_host *host =
        (jim_play_style_host *)(void *)((char *)(uintptr_t)style - offsetof(jim_play_style_host, service));
    return jim_play_style_host_set(host, setting, value);
}

/* The synth channel's play style (`drum` 0) or the drum channel's, at the dsp's start. */
static inline void jim_play_style_host_init(jim_play_style_host *host, int drum)
{
    host->state = (jim_play_style_status){ .serial = 1u, .channel = (uint8_t)(drum != 0) };
    if (drum) {
        host->state.count = JIM_PLAY_STYLE_DRUM_SETTINGS;
        host->state.setting[JIM_DRUM_ENV_ATTACK] = JIM_DRUM_ENV_INITIAL_LEVEL;
        host->state.setting[JIM_DRUM_ENV_MIDDLE] = JIM_DRUM_ENV_INITIAL_LEVEL;
        host->state.setting[JIM_DRUM_ENV_RELEASE] = JIM_DRUM_ENV_INITIAL_LEVEL;
        host->state.setting[JIM_DRUM_ENV_REGION] = JIM_DRUM_ENV_INITIAL_REGION;
    } else {
        host->state.count = JIM_PLAY_STYLE_SYNTH_SETTINGS;
        for (unsigned i = 0; i < JIM_PLAY_STYLE_SYNTH_SETTINGS; i++) {
            host->state.setting[i] = jim_voice_initial[i];
        }
    }
    host->service = (jim_play_style_service){ .state = &host->state, .set = jim_play_style_host_request };
}

/* For a module of `kind`: the drum channel's for a drum or a drum play style, else the synth channel's. */
static inline void jim_play_style_host_init_for(jim_play_style_host *host, uint32_t kind)
{
    jim_play_style_host_init(host, kind == JIM_MODULE_DRUM || kind == JIM_MODULE_DRUM_PLAY_STYLE);
}

#endif
