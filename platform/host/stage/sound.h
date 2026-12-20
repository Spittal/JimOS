/* The sound between where it comes from and the output that plays it (sound.c): one ring, held at a fixed delay.
 * 16-bit stereo. One thread pushes, one pulls. */
#ifndef JIM_STAGE_SOUND_H
#define JIM_STAGE_SOUND_H

#include <stdint.h>

/* The delay to hold, in frames. Before the first push or pull. */
void sound_start(uint32_t target_frames);
/* `frames` in, from the source (the newest are lost if nothing has pulled for the ring's whole length). */
void sound_push(const int16_t *pcm, uint32_t frames);
/* The output's next `frames`: silence until the target is there, and again after a gap. */
void sound_pull(int16_t *pcm, uint32_t frames);
/* Times it had nothing to play once playing, or was so far behind it jumped ahead: each one is heard. */
uint32_t sound_gaps(void);
/* Frames waiting, smoothed: what the target is held against. */
uint32_t sound_level(void);

#endif
