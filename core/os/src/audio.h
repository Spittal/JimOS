/* The core's sound, inside core/os (audio.c). */
#ifndef JIM_OS_AUDIO_H
#define JIM_OS_AUDIO_H

#include "jim/os.h"

/* Queues an event for the audio path; 0, or -1 if the queue was full (the event is dropped). */
int jim_audio_send(jim_slot slot, const jim_event *event);
/* A slot's module and its state (M4.2, tape.md T1), or null if the slot is empty. The state only for reading (a
 * module's draw), from the main loop. */
const jim_module *jim_audio_module(jim_slot slot);
const void *jim_audio_state(jim_slot slot);

#endif
