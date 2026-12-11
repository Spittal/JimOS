/* The follower (E356): a modulator that moves its target by how loud a source is, an envelope follower. The source is
 * the live sound or one of the tape's tracks, read from the levels service (capability "levels"). Its page is the UI
 * kit's blocks under a picture of the source's level and the envelope scrolling past. */
#ifndef JIM_ENGINES_FOLLOWER_H
#define JIM_ENGINES_FOLLOWER_H

#include "jim/module.h"

/* Its parameters, the encoders' order (the LFO's: the module's two, then the host's target and its parameter, 2 and
 * 3). */
enum {
    FOLLOWER_PARAM_SOURCE,     /* blue, endless: the live sound, then track 1 to the tape's last, a detent each. A PARAM
                                * event: i * Q15_MAX / JIM_TRACKS_MAX is source i (0 the live sound) */
    FOLLOWER_PARAM_AMOUNT,     /* green: -100% (0) through none (the middle) to +100% (max) of the parameter's range at
                                * full level */
    FOLLOWER_PARAM_ATTACK = 4, /* shift + blue: how fast it rises, 1 ms to 1 s, exponential */
    FOLLOWER_PARAM_RELEASE,    /* shift + green: how fast it falls, 10 ms to 5 s, exponential */
    FOLLOWER_PARAM_GAIN,       /* shift + white: the level made louder first, 0 to +24 dB (a quiet track moves it all) */
};
#define FOLLOWER_LIVE 0u     /* the source: 0 the live sound, n the tape's track n */
#define FOLLOWER_HISTORY 96u /* the picture's points, one every FOLLOWER_STEP frames: 2.2 s */
#define FOLLOWER_STEP 1024u

extern const jim_module jim_engine_follower;

#endif
