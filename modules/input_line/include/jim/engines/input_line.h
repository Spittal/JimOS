/*
 * The line in (E212; the owner, 2026-12-08): an input module hearing the line input jack, passed through to the input
 * channel. The owner chooses it (shift + mic): a cable in the jack no longer switches to it by itself (E281; the
 * cable is the input service's `cable` state). Its page: the sound as a scrolling waveform, whether it is monitored and its gain in the top row; gain on white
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
