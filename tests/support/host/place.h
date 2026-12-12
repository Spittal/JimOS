/*
 * Where a module's kind goes in the core (jim/os.h's units and places), and a module put there: the one copy, for the
 * module host (module_host.c: a module's test with the core around it) and `jimos module bench` (bench/module_bench.c:
 * its cost in the Blackfin simulator). The core's own API: a module's test never includes this (it asks the host).
 */
#ifndef JIM_TEST_HOST_PLACE_H
#define JIM_TEST_HOST_PLACE_H

#include "jim/os.h"

typedef struct jim_place {
    jim_unit unit;    /* JIM_UNITS: a utility, a page with no place in the audio path */
    unsigned place;
    const char *mode; /* the mode key that shows its page, or null */
    int plays;        /* notes reach it, or what it does is heard while notes are held */
} jim_place;

jim_place jim_place_of(const jim_module *m);

/* `m` put afresh where its kind goes, with `values` (q15; JIM_OS_NO_VALUE: its initial one; null: all initial) as the
 * core sends them: a source set, an effect the channel's only insert (the one there removed first), a modulator
 * routed to its channel's source's first parameter, any other at its place. `settle` (or null): a few blocks run, so
 * the audio path lets the old one go; called between a removal and the put, and after. 0, or -1 (the core's log says
 * why; a utility: it has no place). */
int jim_place_put(const jim_module *m, const int16_t *values, void (*settle)(void));

#endif
