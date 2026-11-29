/*
 * Scenarios: fixed event timelines shared by the renderer, the golden tests
 * and the benchmarks, so a sound you hear, a test that guards it and a cycle
 * count that measures it all come from the same input.
 */
#ifndef JIM_SCENARIOS_H
#define JIM_SCENARIOS_H

#include <stddef.h>
#include <stdint.h>

#include "jim/engine.h"

typedef struct jim_scenario {
    const char *name;
    const jim_event *events;
    size_t event_count;
    uint32_t frames; /* total length */
} jim_scenario;

/* A chord progression: overlapping notes, releases, voice stealing, a parameter sweep. */
extern const jim_scenario jim_scenario_chords;

/* Worst case for benchmarks: 16 notes held for the whole run. */
extern const jim_scenario jim_scenario_stress16;

/* The first 1, 4 or 8 notes of stress16, for cost against voice count. */
extern const jim_scenario jim_scenario_held1;
extern const jim_scenario jim_scenario_held4;
extern const jim_scenario jim_scenario_held8;

/* Sixteen held notes from C6 to D#7: the band-limited oscillators' worst case. */
extern const jim_scenario jim_scenario_high16;

/* Look a scenario up by name; NULL if unknown. */
const jim_scenario *jim_scenario_find(const char *name);

#endif
