/* Minimal 16-bit stereo WAV writer for the host renderer. */
#ifndef JIM_HOST_WAV_H
#define JIM_HOST_WAV_H

#include <stdint.h>

#include "jim/dsp/fixed.h"

typedef struct jim_wav jim_wav;

jim_wav *jim_wav_open(const char *path, uint32_t sample_rate);
void jim_wav_write(jim_wav *wav, const q31 *left, const q31 *right, uint32_t frames);
/* Finalises the header and closes; returns nonzero on any I/O error. */
int jim_wav_close(jim_wav *wav);

#endif
