/*
 * Sound out on the OP-1 (E48): SPORT0 transmit, as the stock application sets it (E44: TCR1 0x4400, TCR2
 * 0x021F, 32-bit I2S words, the codec the clock master), fed by DMA channel 1 mapped to SPORT0 transmit (the
 * stock application's mapping, peripheral map 0x4000) from a ring in L1: two halves of JIM_OP1_AUDIO_HALF stereo
 * frames. The main loop calls jim_op1_audio_service, which renders the half the DMA is not playing with
 * jim_os_audio. (An interrupt comes later, M3.7.)
 *
 * This only moves samples: whether they become sound is the codec's business (op1_codec.h), and with the
 * outputs off nothing is heard.
 */
#ifndef JIM_PLATFORM_OP1_AUDIO_H
#define JIM_PLATFORM_OP1_AUDIO_H

#include <stdint.h>

#define JIM_OP1_AUDIO_HALF 512u /* frames: 11.6 ms at 44.1 kHz (E59: 128, 2.9 ms, ran dry while the screen redrew) */

/* Starts SPORT0 transmit and its DMA, the ring silent. `sport_master`: 0, the codec drives the bit clock and frame
 * sync (the stock application's way); 1, the SPORT does (E50: 80 MHz / 28 = 2.857 MHz bit clock, 32 a channel:
 * about 44.6 kHz). */
void jim_op1_audio_start(int sport_master);
/* Renders the next half when the DMA has moved on to the other one. Call often (every ms or so). */
void jim_op1_audio_service(void);
/* Halves rendered, and halves the DMA played before they were rendered (late: a glitch). */
uint32_t jim_op1_audio_rendered(void);
uint32_t jim_op1_audio_late(void);

/* The loudest left sample (magnitude, Q31) rendered since the last call (E59: is the synth making sound?). */
uint32_t jim_op1_audio_peak(void);

#endif
