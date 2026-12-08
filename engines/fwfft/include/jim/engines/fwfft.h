/* FWFFT: a spectral effect. Short-time Fourier transforms of the sound, its bins smeared, frozen, shifted, scrambled,
 * gated and crushed, its phases played with, then put back together. Its picture: stacked spectrum lines. */
#ifndef JIM_ENGINES_FWFFT_H
#define JIM_ENGINES_FWFFT_H

#include "jim/module.h"

/* Its parameters, the encoders' order. */
enum {
    JIM_FWFFT_PARAM_SMEAR,    /* blue: each bin's level follows the sound live (0) to over about 3 s (max) */
    JIM_FWFFT_PARAM_SHIFT,    /* green: every bin moved down (0) or up (max) by up to 48 bins (8 kHz); none mid-way */
    JIM_FWFFT_PARAM_GATE,     /* white: bins under a share of the loudest silenced: none (0) to all but the peaks */
    JIM_FWFFT_PARAM_MIX,      /* orange: dry (0) to wet (max) */
    JIM_FWFFT_PARAM_PHASE,    /* shift + blue: the phases as heard (0), all lined up (middle: a robot), random (max) */
    JIM_FWFFT_PARAM_SCRAMBLE, /* shift + green: bins swapped with others up to 0 to 32 bins away, anew every 23 ms */
    JIM_FWFFT_PARAM_CRUSH,    /* shift + white: runs of 1 (0) to 24 (max) bins take their first one's level */
};
#define JIM_FWFFT_TAP_FREEZE 0u /* blue pressed: hold the spectrum as it is; again: let go */

extern const jim_module jim_engine_fwfft;

#endif
