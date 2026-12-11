/* volume: a utility effect: gain, balance, stereo width, and a polarity switch on shift (E345). */
#ifndef JIM_ENGINES_VOLUME_H
#define JIM_ENGINES_VOLUME_H

#include "jim/module.h"

/* Its parameters: blue gain, green balance, white width; shift + orange the polarity. */
enum {
    VOLUME_PARAM_GAIN = 0,
    VOLUME_PARAM_BALANCE = 1,
    VOLUME_PARAM_WIDTH = 2,
    VOLUME_PARAM_INVERT = JIM_PARAM_SHIFT + 3u,
};

/* The invert parameter's choices, in order. */
enum { VOLUME_INVERT_OFF, VOLUME_INVERT_LEFT, VOLUME_INVERT_RIGHT, VOLUME_INVERT_BOTH };

/* The gain on the page's grid of 0-100: 0 is -inf, 1 is -60 dB, 0.8 dB a step to 0 dB at 76, then 0.5 dB a step to
 * +12 dB at 100. */
#define VOLUME_GAIN_UNITY ((q15)((76 * 32767 + 50) / 100))

extern const jim_module jim_engine_volume;

#endif
