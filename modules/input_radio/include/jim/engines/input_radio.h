/*
 * The FM radio (E212; the owner, 2026-12-08): an input module hearing the unit's FM receiver (JIM_ROUTE_RADIO), passed
 * through to the input channel. Tuning anywhere in 64.00-108.00 MHz on blue (100 kHz a detent; shift + blue 10 kHz),
 * seeking the next station on green (turned right: up, left: down), the input's gain on white. The receiver is the
 * core's, reached through the radio service (config->radio, ADR 0020): the module asks and reads what it reports. Its page:
 * the sound as a scrolling waveform, whether it is monitored, the signal (or "seeking") and the gain in the top row.
 */
#ifndef JIM_ENGINES_INPUT_RADIO_H
#define JIM_ENGINES_INPUT_RADIO_H

#include "jim/module.h"

enum {
    JIM_INPUT_RADIO_TUNE,     /* blue: the frequency, 100 kHz a detent (endless) */
    JIM_INPUT_RADIO_SEEK,     /* green: the next station up (right) or down (left) (endless) */
    JIM_INPUT_RADIO_GAIN,     /* white: the input's gain, -24 to +40 dB (endless, 1 dB a detent) */
    JIM_INPUT_RADIO_FINE = 4, /* shift + blue: the frequency, 10 kHz a detent (endless) */
};

#define JIM_INPUT_RADIO_START 8750u /* where tuning starts before the receiver has said (87.5 MHz) */

extern const jim_module jim_engine_input_radio;

#endif
