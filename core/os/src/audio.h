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
/* The same state, writable: for the module's idle() (ABI 3) only, from the main loop. */
void *jim_audio_state_idle(jim_slot slot);
/* Where the queue's end is now, and whether the audio path has handled every event before it: the shell redraws a
 * module's screen once its events have reached the module's state (E90). */
uint32_t jim_audio_mark(void);
int jim_audio_reached(uint32_t mark);
/* The external input in the chain (the mic key, tape.md T8): added after the synth, before the tape. */
void jim_audio_monitor(int on);

#endif
