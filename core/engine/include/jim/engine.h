/*
 * The JimOS engine ABI: the contract between the OS and an instrument.
 *
 * An engine is a plain C descriptor (struct jim_engine) with function
 * pointers. Engines own no memory: they declare how much state they need,
 * and the host places it, in fast L1 memory where it fits. Engines never
 * allocate, never block, and never touch hardware.
 *
 * Timing contract
 *   - The host calls render() with at most `max_frames` frames.
 *   - The host delivers each event between render() calls, at the exact
 *     frame it belongs to (it splits blocks as needed). Engines see a
 *     simple sequence: event, render, event, render...
 *   - All audio is Q31 stereo at 44.1 kHz. render() overwrites its outputs.
 *
 * Versioning: an engine built for a different JIM_ENGINE_ABI_VERSION is
 * refused at load time, never guessed at.
 */
#ifndef JIM_ENGINE_H
#define JIM_ENGINE_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

#define JIM_ENGINE_ABI_VERSION 1u
#define JIM_SAMPLE_RATE 44100u
#define JIM_PARAM_COUNT 4u /* one per encoder: blue, green, white, orange */

typedef enum jim_event_type {
    JIM_EVENT_NOTE_ON = 1,
    JIM_EVENT_NOTE_OFF = 2,
    JIM_EVENT_PARAM = 3,
} jim_event_type;

typedef struct jim_event {
    uint32_t frame;      /* position in the host's timeline, in frames */
    uint8_t type;        /* jim_event_type */
    uint8_t note;        /* NOTE_ON / NOTE_OFF: MIDI note number */
    uint8_t velocity;    /* NOTE_ON: 1..127 */
    uint8_t param;       /* PARAM: 0..JIM_PARAM_COUNT-1 */
    q15 value;           /* PARAM: 0..Q15_MAX */
} jim_event;

typedef struct jim_param_info {
    const char *name;
    q15 initial;
} jim_param_info;

typedef struct jim_engine_config {
    uint32_t max_frames; /* largest block render() will be asked for */
} jim_engine_config;

typedef struct jim_engine {
    uint32_t abi_version;
    const char *id;            /* reverse-DNS, stable forever: "org.jimos.sine" */
    const char *name;          /* shown on screen */
    uint32_t state_size;       /* bytes the host must provide */
    uint32_t state_align;      /* power of two */
    jim_param_info params[JIM_PARAM_COUNT];

    /* state points at state_size zeroed bytes, aligned to state_align. */
    void (*init)(void *state, const jim_engine_config *config);
    void (*handle_event)(void *state, const jim_event *event);
    void (*render)(void *state, q31 *left, q31 *right, uint32_t frames);
} jim_engine;

#endif
