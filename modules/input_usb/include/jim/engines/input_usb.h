/*
 * The USB in (E212; the owner, 2026-12-08): an input module hearing a computer's sound over USB audio (E186: the unit is
 * a USB sound card), passed through to the input channel; on a platform without USB audio the core falls back to the
 * first input (the mic). Its page: the sound as a scrolling waveform, whether it is monitored and its gain in the top
 * row; gain on white (the input's, the core's state: the input service's set_gain, 1 dB a detent).
 */
#ifndef JIM_ENGINES_INPUT_USB_H
#define JIM_ENGINES_INPUT_USB_H

#include "jim/module.h"

enum {
    JIM_INPUT_USB_GAIN = 2, /* white: the input's gain, -24 to +40 dB (endless, 1 dB a detent) */
};

extern const jim_module jim_engine_input_usb;

#endif
