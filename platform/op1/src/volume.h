/*
 * The volume knob (M3.9, E65): an 8-bit I2C ADC at 0x54 (TI ADC081C021's register layout: the conversion result in
 * register 0, two bytes, the 8 bits in bits 11-4), read as the stock firmware reads it (E52: register 0, two bytes,
 * no writes; 0x016-0x0EA across the knob's travel, the low end with the knob fully up).
 *
 * As the stock firmware does it: the codec's headphone volume is set once (here 0 dB, the most SAFETY.md S4 allows;
 * the stock firmware's is +2 dB) and the knob scales the samples (jim_op1_audio_set_gain), so the speaker follows it
 * as the headphones do. The stock firmware wrote no codec register while its knob turned (E52's captures).
 */
#ifndef JIM_VOLUME_H
#define JIM_VOLUME_H

#include <stdint.h>

/* The gain (Q15, 0-32767) for knob reading `raw` (0-255): fully up 32767, fully down 0, amplitude rising with the
 * square of the knob's travel (half way: -12 dB; a quarter: -24 dB). */
uint16_t jim_volume_gain(uint32_t raw);

/* The knob's position as last read, 0 (fully down) to 1000 (fully up); -1 before the first reading. */
int jim_volume_position(void);

/* Call from the main loop once the codec's outputs are on: the first call sets the gain and the headphones to
 * 0 dB; then the knob is read every 20 ms and the gain follows it. */
void jim_volume_poll(uint32_t now_ms);

#endif
