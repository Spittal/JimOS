/* jimos-watch's sound on macOS, through the HAL's audio units (watch_macos.c, E453); elsewhere SDL's. */
#ifndef JIM_STAGE_WATCH_MACOS_H
#define JIM_STAGE_WATCH_MACOS_H

#include <stdint.h>

typedef void (*watch_sound_fn)(void *unused, uint8_t *pcm, int bytes); /* 16-bit stereo at 44.1 kHz, as SDL's */

/* The default output fed by `play` (none if null), and the recording device whose name holds `named` (none if null)
 * read by `heard`, each in blocks of about `frames`; refused for the output if it is that device itself (the sound
 * would go round). *out, *in: 1 if open. Said on stderr. -1: not here (not macOS), use SDL. */
int watch_native_sound(watch_sound_fn play, const char *named, watch_sound_fn heard, uint32_t frames, int *out, int *in);
/* Both stopped: no callback runs after it returns. */
void watch_native_stop(void);

#endif
