/* The core's sound, inside core/os (audio.c). */
#ifndef JIM_OS_AUDIO_H
#define JIM_OS_AUDIO_H

#include "jim/os.h"

/* Queues an event for the audio path; 0, or -1 if the queue was full (the event is dropped). */
int jim_audio_send(const jim_event *event);

#endif
