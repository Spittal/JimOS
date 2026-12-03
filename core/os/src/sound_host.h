/*
 * What sounds and the browser need from the core that it doesn't give yet (docs/plans/m5-presets.md, needs 3-6;
 * ADR 0009, "The host"). Proposed by the Presets lane; the Platform lane builds the real ones, in audio.c, with these
 * declarations. Until then sound_host_stub.c stands in, in the simulator only (on other targets it refuses).
 */
#ifndef JIM_OS_SOUND_HOST_H
#define JIM_OS_SOUND_HOST_H

#include <stdint.h>

#include "jim/module.h"
#include "jim/os.h"

/* The instrument catalogue (need 5): the sources a channel (JIM_UNIT_SYNTH, JIM_UNIT_DRUM) may hold, as
 * jim_os_catalogue_add is for effects. 0, or -1 if full or refused. The platform registers them before jim_os_start. */
int jim_os_instrument_add(jim_unit channel, const jim_module *module);
unsigned jim_os_instruments(jim_unit channel, const jim_module *const **list);

/* A channel's source changed at run time (need 3): the channel's held notes released; the source taken out of the
 * audio graph and its memory reused (the same module) or replaced from the arenas (another); init; its bulk filled from
 * the sample library if `sample` names one (jim_samples_read_named into bulk, ADR 0009: the host fills bulk before
 * load; a missing sample: a log line, and on without it); load(state, bytes, version) if state_bytes and the module
 * has load (its refusal is ignored: the values still apply); the values (q15, JIM_SOUND_NO_VALUE or null: the module's
 * initial ones) set and sent; back into the graph. 0, or -1 (and a log line) with the channel unchanged. */
int jim_os_set_source(jim_unit channel, const jim_module *module, const int16_t *values, const void *state,
                      uint32_t state_bytes, uint16_t version, const char *sample);

/* An effect added already loaded (need 4): as jim_os_insert, with load and values before it reaches the audio graph.
 * 0 or -1. */
int jim_os_insert_loaded(jim_unit unit, unsigned place, const jim_module *module, const int16_t *values,
                         const void *state, uint32_t state_bytes, uint16_t version, const char *sample);

/* A place's big memory (config.bulk) and how many bytes it has (need 12): for its module's bulk_used(), so the host
 * can write its sample to the library when a sound is saved. Null (and 0) if none. Main loop. */
const void *jim_os_slot_bulk(jim_unit unit, unsigned place, uint32_t *bytes);

/* A place's values set from q15 (need 6): what the screen shows, and a PARAM event for each one sent. Entries that
 * are JIM_SOUND_NO_VALUE (-1), and endless or unnamed parameters, are left alone. */
void jim_os_set_values(jim_unit unit, unsigned place, const int16_t values[JIM_PARAM_COUNT]);

/* The state a place's module has, for its save() (main loop, read as draw reads it); null if empty. (Already in
 * audio.h as jim_audio_slot_state.) */

#endif
