/* The OP-1's implementation of jim/hal.h (hal_op1.c). Private to platform/op1/src. */
#ifndef JIM_HAL_OP1_H
#define JIM_HAL_OP1_H

#include <stdint.h>

#include "jim/hal.h"
#include "jim/platform/op1_display.h"

/* The panel frame and screen that jim_hal_present draws into; starts the log (a "boot N" line). */
/* `second`: a second frame of the same size (E169: two frames on the Samsung path), or null. */
void jim_hal_op1_init(jim_rgb565 *frame, jim_rgb565 *second, jim_op1_screen screen);
/* Before a hand-over to an image run from RAM: the first frame streamed again (E169). */
void jim_hal_op1_display_home(void);
/* The time the log stamps lines with, in ms since start. */
void jim_hal_op1_set_time(uint32_t ms);
/* Vendor request 3, the log (hal_op1.c's comment): the reply into `out`, or -1. */
#define JIM_OP1_USB_LOG_REQUEST 3u
int jim_hal_op1_log_reply(uint16_t value, uint16_t index, uint8_t *out, unsigned max);
/* Vendor request 7, the screen (hal_op1.c's comment, E64): the reply into `out`, or -1. */
int jim_hal_op1_screen_reply(uint16_t value, uint16_t index, uint8_t *out, unsigned max);
/* E188: the screen stream's next frame, when the computer wants one (usb.c). Main loop. */
void jim_hal_op1_screen_stream(void);
uint32_t jim_hal_op1_screen_stream_cycles(void);
uint32_t jim_hal_op1_screen_stream_ticks(void); /* E190: starts of frame spent copying, since start */
uint32_t jim_hal_op1_screen_stream_dropped(void); /* E190: copies a present overtook, since start */

/* Standby (E76): the video stopped and the panel's supply off, until a restart; presenting stops. */
void jim_hal_op1_panel_off(void);
/* The slowest jim_hal_present since the last call, in microseconds (E68); resets it. */
uint32_t jim_hal_op1_present_max_us(void);
/* E160: the presents since the last call, as a log line: their count, mean and drawing time, blocks copied, and the
 * gaps between them (shortest, mean, longest, ms); then the counts start again. */
void jim_hal_op1_frames_line(char *line, int max);
/* Of that slowest present, the time spent drawing the scene (E87); the rest is the tiles' copies. Call before
 * jim_hal_op1_present_max_us. */
uint32_t jim_hal_op1_draw_at_max_us(void);
uint32_t jim_hal_op1_blocks_at_max(void); /* E89: the blocks of 32 x 20 that present copied */

/* E101: the strip buffer, lent to modules' idle() as fast scratch (jim_os_idle_scratch). */
void *jim_hal_op1_idle_scratch(uint32_t *bytes);

/* E213: the codec's line input from the jack (1) or the FM receiver (0): 0x20 OLATB B0. 0, or -1 if not switched. */
int jim_op1_line_source(int jack);

#endif
