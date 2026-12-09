/*
 * The line in (E212; the owner, 2026-12-08): an input module hearing the line input jack, passed through to the input
 * channel. A cable into the jack makes it the input, if the mic was (JIM_FLAG_INPUT_JACK: the core finds it by that
 * role). Its page: the sound as a scrolling waveform, whether it is monitored and its gain in the top row; gain on white
 * (the input's, the core's state: the input service's set_gain, 1 dB a detent).
 */
#ifndef JIM_ENGINES_INPUT_LINE_H
#define JIM_ENGINES_INPUT_LINE_H

#include "jim/module.h"

enum {
    JIM_INPUT_LINE_GAIN = 2, /* white: the input's gain, -24 to +40 dB (endless, 1 dB a detent) */
};

extern const jim_module jim_engine_input_line;

#endif
