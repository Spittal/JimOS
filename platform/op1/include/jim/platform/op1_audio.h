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

#define JIM_OP1_AUDIO_HALF 128u /* frames: 2.9 ms at 44.1 kHz. E59: 128 ran dry while the main loop rendered and the screen redrew; E61: from the interrupt (M3.7) it does not */

/* Starts SPORT0 transmit and receive and their DMA, the ring silent. The codec drives the bit clock and frame sync
 * (the stock application's way). */
void jim_op1_audio_start(void);
/* Nothing since M3.7 (the interrupt renders); kept for the main loop's call. */
void jim_op1_audio_service(void);
/* The output's gain, Q15 (0 silent, 32767 full; E65, the volume knob): each half rendered ramps to it. 0 at start. */
void jim_op1_audio_set_gain(uint16_t gain);
/* Halves rendered, and halves the DMA played before they were rendered (late: a glitch). */
uint32_t jim_op1_audio_rendered(void);
uint32_t jim_op1_audio_late(void);

/* The loudest left sample (magnitude, Q31) rendered since the last call (E59: is the synth making sound?). */
uint32_t jim_op1_audio_peak(void);
/* Sound in (E80): the loudest input sample (both channels, magnitude, Q15) since the last call; -1 if receive isn't
 * running (the SPORT-master test). */
int jim_op1_audio_input_peak(void);
/* The mix's loudest sample before the volume knob (both channels, Q15 magnitude: dBFS) since the last call (E85). */
uint32_t jim_op1_audio_heard(void);
/* Blocks read with the receive DMA within 2 frames of crossing into the half read, too close (E80: should stay 0),
 * and how many words into its half it was at the last block (0..255). */
uint32_t jim_op1_audio_input_late(void);
uint32_t jim_op1_audio_input_phase(void);

/* The audio interrupt's load since the last call, in thousandths of a half's time: the worst render and the mean
 * (E61; the start of M3.8's meters). Resets the counts. */
void jim_op1_audio_load(uint32_t *max_permille, uint32_t *mean_permille);

/* M7: the input's digital gain, Q27 (1.0 = 2^27, up to 16), applied to every input frame before the core sees it
 * (the input gain's part the codec can't do). Main loop. */
void jim_op1_audio_input_trim(int32_t gain_q27);

/* E186: the input from now on is the computer's sound over USB audio (1), or the codec's again (0). */
void jim_op1_audio_input_usb(int on);
/* E187: what the computer hears over USB audio: the master, the input, or the tape. */
void jim_op1_audio_usb_out(int what); /* a jim_usb_out (issue #92: the tape, the core's tap after it) */

#endif
