/* The mixer (docs/further-reading/plans/m5-mix.md): each multitrack track's level and pan, and the live sound, into one stereo
 * signal. Kind JIM_MODULE_MIXER (ADR 0009), in the mixer slot. */
#ifndef JIM_ENGINES_MIXER_H
#define JIM_ENGINES_MIXER_H

#include "jim/module.h"

#define JIM_MIXER_TRACKS_MAX 16u /* tracks it keeps a level and pan for: a table size, not a design limit; tracks
                                  * beyond it are mixed at unity, centred */
#define JIM_MIXER_STATE_SAVE 1u  /* state_version: the levels, the pans, the track chosen, the sends */

extern const jim_module jim_engine_mixer;

#endif
