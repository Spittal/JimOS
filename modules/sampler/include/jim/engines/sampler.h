/*
 * The sampler (M5, docs/further-reading/plans/m5-sampler.md): one mono recording, up to 12 s, played across the keyboard (C4 as
 * recorded), with start and end points, a loop (off, forwards, ping-pong), reverse and tune. The mic key (or an orange
 * click) opens the sampling page: hold a key to record from the input (the capability "input"), from when it crosses the
 * threshold until the key is let go or the memory is full. With an input module as the input (the library), the host
 * shows that module's page instead, whose sample it loads here (the owner, 2026-12-05). It plays the shared voice
 * (the expression service, E283): the envelope and play mode are T2's (the owner, 2026-12-06; E161). Turning start or end zooms the
 * waveform on it.
 */
#ifndef JIM_ENGINES_SAMPLER_H
#define JIM_ENGINES_SAMPLER_H

#include <stdint.h>

#include "jim/module.h"

#define JIM_SAMPLER_SECONDS 12u
#define JIM_SAMPLER_CAPACITY (JIM_SAMPLER_SECONDS * JIM_SAMPLE_RATE) /* frames */
#define JIM_SAMPLER_ROOT 60u                                          /* C4 plays the recording as it is */

/* The controls: the encoders, then the same with shift. All are endless (the module keeps them). On the sampling page white is the threshold and orange the gain (endless too). */
enum {
    JIM_SAMPLER_START,      /* blue: where a note starts, 1/128 of the recording a detent */
    JIM_SAMPLER_END,        /* green: where it ends */
    JIM_SAMPLER_LOOP,       /* white: off, loop, ping-pong, a step a detent */
    JIM_SAMPLER_TUNE,       /* orange: semitones, -24..+24 */
    JIM_SAMPLER_START_FINE, /* shift + blue: 1/4096 a detent */
    JIM_SAMPLER_END_FINE,   /* shift + green */
    JIM_SAMPLER_LOOP_START, /* shift + white: where the loop starts again, between start and end */
    JIM_SAMPLER_CENTS,      /* shift + orange: cents, -50..+50 */
};
#define JIM_SAMPLER_THRESHOLD JIM_SAMPLER_LOOP /* on the sampling page */
#define JIM_SAMPLER_GAIN JIM_SAMPLER_TUNE

enum { JIM_SAMPLER_PAGE_SOUND, JIM_SAMPLER_PAGE_SAMPLING };

extern const jim_module jim_engine_sampler;

/* For tests and tools (main loop). */
uint32_t jim_sampler_length(const void *state);          /* frames recorded, 0: none */
unsigned jim_sampler_page(const void *state);            /* JIM_SAMPLER_PAGE_* */
unsigned jim_sampler_recording(const void *state);       /* a jim_sample_recorder state (jim/dsp/sample.h) */
unsigned jim_sampler_voices_sounding(const void *state);
void jim_sampler_region(const void *state, int32_t *start, int32_t *end, int32_t *loop_start);
void jim_sampler_view(const void *state, int32_t *lo, int32_t *hi); /* the frames the screen shows (the auto-zoom) */

#endif
