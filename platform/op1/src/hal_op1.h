/* The OP-1's implementation of jim/hal.h (hal_op1.c). Private to platform/op1/src. */
#ifndef JIM_HAL_OP1_H
#define JIM_HAL_OP1_H

#include "jim/hal.h"
#include "jim/platform/op1_display.h"

/* The panel frame and screen that jim_hal_present draws into. */
void jim_hal_op1_init(jim_rgb565 *frame, jim_op1_screen screen);
/* The log so far (it stops when its 16 KB are full, for now). */
const char *jim_hal_op1_log(uint32_t *length);

#endif
