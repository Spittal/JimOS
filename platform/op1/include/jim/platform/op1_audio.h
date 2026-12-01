/*
 * Sound out on the OP-1 (E48, E59, E60): SPORT0 transmit, as the stock application sets it (E44: TCR1 0x4400, TCR2
 * 0x021F, 32-bit I2S words, the codec the clock master), fed by DMA channel 4 (its default map) from a ring in L1:
 * two halves of JIM_OP1_AUDIO_HALF stereo frames, a row each of a 2D autobuffer. At the end of each row the DMA's
 * interrupt (IVG11) renders that half with jim_os_audio while the other plays (M3.7): the main loop, at IVG15
 * (crt0.S), cannot make it late.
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
/* Nothing since M3.7 (the interrupt renders); kept for the main loop's call. */
void jim_op1_audio_service(void);
/* Halves rendered, and halves the DMA played before they were rendered (late: a glitch). */
uint32_t jim_op1_audio_rendered(void);
uint32_t jim_op1_audio_late(void);

/* The loudest left sample (magnitude, Q31) rendered since the last call (E59: is the synth making sound?). */
uint32_t jim_op1_audio_peak(void);

#endif
