/*
 * The library (ADR 0009, the owner: samples live apart from sounds, browsed from the mic key, as the OP-XY does): an
 * input module, beside mic and line in. Orange scrolls the samples (as every list); choosing one loads it (idle(),
 * through config->samples) and plays it into the input channel, so a sampler can sample it and the tape record it.
 * A blue click plays it again from the start; an orange click asks the host to load it straight into the sampler on
 * screen (jim_library_take_request: the host's to do, since a module never reaches another).
 */
#ifndef JIM_ENGINES_LIBRARY_H
#define JIM_ENGINES_LIBRARY_H

#include <stdint.h>

#include "jim/module.h"

#define JIM_LIBRARY_SECONDS 24u /* the longest a sampler holds (the drum sampler's) */
#define JIM_LIBRARY_CAPACITY (JIM_LIBRARY_SECONDS * JIM_SAMPLE_RATE)

enum {
    JIM_LIBRARY_LEVEL, /* blue: the output level, -inf..0 dB (host value; 0 dB at the top) */
    JIM_LIBRARY_PITCH, /* green: semitones, -12..+12 (endless) */
    JIM_LIBRARY_LOOP,  /* white: once, loop (a choice) */
    JIM_LIBRARY_PICK,  /* orange: which sample (endless: scrolls the list) */
};

extern const jim_module jim_engine_library;

/* For the host (main loop): the sample an orange click asked to load into the sampler on screen, once: its index in
 * the library, or -1 for none. Taking it clears it. */
int32_t jim_library_take_request(void *state);

/* For tests and tools (main loop). */
int32_t jim_library_selected(const void *state); /* the row orange is on, -1: an empty library */
int32_t jim_library_loaded(const void *state);   /* the sample in memory, -1: none */
uint32_t jim_library_length(const void *state);  /* its frames */
int jim_library_playing(const void *state);

#endif
