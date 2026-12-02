/* The core's sound, inside core/os (audio.c). */
#ifndef JIM_OS_AUDIO_H
#define JIM_OS_AUDIO_H

#include "jim/os.h"

/* Queues an event for the audio path; 0, or -1 if the queue was full (the event is dropped). */
int jim_audio_send(const jim_event *event);
/* The synth slot's module and its state (M4.2), or null before jim_os_set_engine. The state only for reading (a
 * module's draw), from the main loop. */
const jim_module *jim_audio_module(void);
const void *jim_audio_state(void);

#endif
