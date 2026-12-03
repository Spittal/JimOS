/* The core's sound, inside core/os (audio.c; the slot graph, ADR 0008). */
#ifndef JIM_OS_AUDIO_H
#define JIM_OS_AUDIO_H

#include "jim/os.h"

#define JIM_OS_VALUE_MAX 100 /* the screen's parameter values: 0..100, sent as Q15 */

/* Queues an event for a source (or the tape) by its jim_slot, or for any place; 0, or -1 if the queue was full (the
 * event is dropped). */
int jim_audio_send(jim_slot slot, const jim_event *event);
int jim_audio_send_to(jim_unit unit, unsigned place, const jim_event *event);
/* A source's module (null if none), by jim_slot. */
const jim_module *jim_audio_module(jim_slot slot);
/* A place's state, for its module's draw (reading) or idle (ABI 3, writable), from the main loop; null if empty. */
const void *jim_audio_slot_state(jim_unit unit, unsigned place);
void *jim_audio_slot_state_idle(jim_unit unit, unsigned place);
/* The values (0..JIM_OS_VALUE_MAX) the screen shows for a place's eight parameters; null if the place is empty. */
uint8_t *jim_audio_values(jim_unit unit, unsigned place);
/* The effects the user may add (jim_os_catalogue_add). */
unsigned jim_audio_catalogue(const jim_module *const **list);
/* ADR 0008 stage 1, the guard: when the audio path has been over budget, bypasses the newest effect still running
 * and returns it (the main loop; jim_os_tick calls it), else null. A removal gives the bypassed another go. */
const jim_module *jim_audio_guard(void);
/* Frees what removed modules held once the audio path has let go of them (main loop; jim_os_tick calls it). */
void jim_audio_collect(void);
/* Where the queue's end is now, and whether the audio path has handled every event before it: the shell redraws a
 * module's screen once its events have reached the module's state (E90). */
uint32_t jim_audio_mark(void);
int jim_audio_reached(uint32_t mark);
/* The input channel heard (the mic key, tape.md T8). */
void jim_audio_monitor(int on);

#endif
