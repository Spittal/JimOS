/*
 * Scenarios: fixed event timelines shared by the renderer (jimos-render) and the golden tests, so a sound you hear
 * and the test that guards it come from the same input. Test support (tests/support/runner), not part of the OS.
 */
#ifndef JIM_SCENARIOS_H
#define JIM_SCENARIOS_H

#include <stddef.h>
#include <stdint.h>

#include "jim/module.h"

typedef struct jim_scenario {
    const char *name;
    const jim_event *events;
    size_t event_count;
    uint32_t frames; /* total length */
} jim_scenario;

/* A chord progression: overlapping notes, releases, voice stealing, a parameter sweep. The golden tests' input. */
extern const jim_scenario jim_scenario_chords;

/* The shared voice's play modes (jim/dsp/voice.h): mono with glide, legato, unison, pitch bend and stop. */
extern const jim_scenario jim_scenario_mono_glide;
extern const jim_scenario jim_scenario_legato;
extern const jim_scenario jim_scenario_unison;
extern const jim_scenario jim_scenario_bend;

/* Look a scenario up by name; NULL if unknown. */
const jim_scenario *jim_scenario_find(const char *name);

#endif
