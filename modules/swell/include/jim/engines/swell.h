/* swell: the example of a second synth expression (E296): an envelope that is not attack, decay, sustain, release
 * (a delay, a soft rise, a pulse while the key is held, a release), made as a curve (jim/dsp/curve.h) and asked of
 * the expression service. It keeps no setting itself and makes no sound. */
#ifndef JIM_ENGINES_SWELL_H
#define JIM_ENGINES_SWELL_H

#include "jim/module.h"

enum { SWELL_DELAY, SWELL_RISE, SWELL_PULSE, SWELL_RELEASE }; /* the expression's first four settings, as it reads them */

extern const jim_module jim_engine_swell;

#endif
