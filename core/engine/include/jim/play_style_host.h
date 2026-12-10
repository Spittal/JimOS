/*
 * A play style for a host without the core (E283): the runner, the tests and the benchmarks give an instrument or a
 * play-style page this in config.play_style, where the OS gives the core's state (jim/module.h, "the play-style
 * service"). The settings start as the dsp's own (jim/dsp/voice.h's jim_voice_initial, jim/dsp/drum_env.h's flat
 * envelope), so an instrument plays exactly as it does with no play style at all until one is set.
 *
 * E292: it stands in for JimOS's own play-style page too (modules/playstyle), for an instrument's test: the synth
 * channel's first four settings are that page's attack, decay, sustain and release knobs (JIM_HOST_ATTACK ...), and
 * setting one makes the classic curve from the four at once, as the page does a frame later. A test of a play-style
 * module turns that off (`own`): then the four are only kept, and the curve is what the module asks for.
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

enum { JIM_HOST_ATTACK, JIM_HOST_DECAY, JIM_HOST_SUSTAIN, JIM_HOST_RELEASE };

typedef struct jim_play_style_host {
    jim_play_style_status state;
    jim_play_style_service service;
    jim_curve curve;
    jim_tuning tuning;
    uint8_t own;          /* the first four settings are a module's own: no curve made from them here */
    uint32_t curves_set;  /* set_curve and set_tuning requests taken, for a test to count */
    uint32_t refused;     /* and refused (not valid) */
} jim_play_style_host;

static inline void jim_play_style_host_changed(jim_play_style_host *host, int shapes)
{
    if (shapes) {
        host->state.shapes = (uint16_t)(host->state.shapes + 1u) ? (uint16_t)(host->state.shapes + 1u) : 1u;
    }
    host->state.serial = host->state.serial + 1u ? host->state.serial + 1u : 1u;
}

/* A setting set, as the reducer does it: clamped to 0..Q15_MAX, the serial moved on. 0, or -1 for a setting the
 * channel doesn't have. */
static inline int jim_play_style_host_set(jim_play_style_host *host, uint32_t setting, int32_t value)
{
    if (setting >= host->state.count) {
        return -1;
    }
    host->state.setting[setting] = (q15)(value < 0 ? 0 : value > Q15_MAX ? Q15_MAX : value);
    const int classic = !host->state.channel && !host->own && setting < JIM_PLAY_STYLE_OWN;
    if (classic) {
        jim_curve_classic(&host->curve, host->state.setting[JIM_HOST_ATTACK], host->state.setting[JIM_HOST_DECAY],
                          host->state.setting[JIM_HOST_SUSTAIN], host->state.setting[JIM_HOST_RELEASE]);
    }
    jim_play_style_host_changed(host, classic);
    return 0;
}

/* A shape set, as the reducer does it: taken if it is valid. 0, or -1. */
static inline int jim_play_style_host_set_curve(jim_play_style_host *host, const jim_curve *curve)
{
    if (host->state.channel || !curve || !jim_curve_ok(curve)) {
        host->refused++;
        return -1;
    }
    host->curve = *curve;
    host->curves_set++;
    jim_play_style_host_changed(host, 1);
    return 0;
}

static inline int jim_play_style_host_set_tuning(jim_play_style_host *host, const jim_tuning *tuning)
{
    if (host->state.channel || !tuning || !jim_tuning_ok(tuning)) {
        host->refused++;
        return -1;
    }
    host->tuning = *tuning;
    host->curves_set++;
    jim_play_style_host_changed(host, 1);
    return 0;
}

#define JIM_PLAY_STYLE_HOST_OF(style)                                                                                  \
    ((jim_play_style_host *)(void *)((char *)(uintptr_t)(style) - offsetof(jim_play_style_host, service)))

static inline int jim_play_style_host_request_curve(const jim_play_style_service *style, const jim_curve *curve)
{
    return jim_play_style_host_set_curve(JIM_PLAY_STYLE_HOST_OF(style), curve);
}

static inline int jim_play_style_host_request_tuning(const jim_play_style_service *style, const jim_tuning *tuning)
{
    return jim_play_style_host_set_tuning(JIM_PLAY_STYLE_HOST_OF(style), tuning);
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
    host->state = (jim_play_style_status){ .serial = 1u, .shapes = 1u, .channel = (uint8_t)(drum != 0) };
    host->curve = (jim_curve){ 0 };
    host->tuning = (jim_tuning){ { 0 }, 0, 0 };
    host->own = 0;
    host->curves_set = host->refused = 0;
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
        jim_curve_classic(&host->curve, jim_voice_initial[0], jim_voice_initial[1], jim_voice_initial[2],
                          jim_voice_initial[3]);
        host->state.curve = &host->curve;
        host->state.tuning = &host->tuning;
    }
    host->service = (jim_play_style_service){ .state = &host->state, .set = jim_play_style_host_request,
                                              .set_curve = jim_play_style_host_request_curve,
                                              .set_tuning = jim_play_style_host_request_tuning };
}

/* For a module of `kind`: the drum channel's for a drum or a drum play style, else the synth channel's. */
static inline void jim_play_style_host_init_for(jim_play_style_host *host, uint32_t kind)
{
    jim_play_style_host_init(host, kind == JIM_MODULE_DRUM || kind == JIM_MODULE_DRUM_PLAY_STYLE);
}

#endif
