/*
 * The library (ADR 0009, the owner: samples live apart from sounds, browsed from the mic key): an input module, beside
 * mic and line in. It browses every audio file on the drive, where it is (E139, ADR 0011), by folder: the top lists
 * the folders that hold audio; an orange click enters one, a blue click goes back. In a folder orange scrolls its
 * samples (as every list); resting on one loads it (idle(), through config->samples, a piece a call) and plays it
 * into the input channel, so a sampler can sample it and the tape record it. A green click plays it again from the
 * start; an orange click asks the host to load it straight into the sampler on screen (jim_library_take_request: the
 * host's to do, since a module never reaches another).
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

/* The longest piece idle() reads a call: 64 KB, about 8 ms of the unit's NAND by DMA (E136). */
#define JIM_LIBRARY_PIECE 65536u

/* For the host (main loop): the sample an orange click asked to load into the sampler on screen, once: its path into
 * `path` (at most `max` with its terminator), 1; or 0 for none. Taking it clears it. */
int jim_library_take_request(void *state, char *path, uint32_t max);

/* For tests and tools (main loop). */
int32_t jim_library_selected(const void *state);  /* the row orange is on, -1: an empty list */
const char *jim_library_folder(const void *state); /* the folder entered, "" the top */
const char *jim_library_loaded(const void *state); /* the path of the sample in memory, "" none (or still loading) */
uint32_t jim_library_length(const void *state);    /* its frames */
int jim_library_playing(const void *state);

#endif
