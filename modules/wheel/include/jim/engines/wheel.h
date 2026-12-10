/* wheel: a MIDI keyboard's modulation wheel shown, and a controller and a note sent: the example of the midi service
 * (E313). */
#ifndef JIM_ENGINES_WHEEL_H
#define JIM_ENGINES_WHEEL_H

#include "jim/module.h"

enum { WHEEL_PARAM_WHEEL = 0 }; /* blue, endless: controller 1 as it arrives; turned, it is sent */
enum { WHEEL_TAP_NOTE = 0 };    /* blue pressed: middle C sent, on and then off */

extern const jim_module jim_engine_wheel;

#endif
