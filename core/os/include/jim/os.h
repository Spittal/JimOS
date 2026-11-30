/*
 * The JimOS core, as a platform drives it. The platform owns the main loop,
 * the clock and the screen's memory; the core owns what happens.
 *
 *   jim_os_start(screen, safe, now)  once: draws and presents the first frame;
 *                                `safe` is the part of the screen the user
 *                                can see (jim/ui.h, the safe area)
 *   jim_os_input(&event, now)    for each key or encoder event, in order
 *   jim_os_tick(now)             often (every frame at least): presents if
 *                                anything changed
 *
 * Time is in milliseconds from any origin, never going back. In the simulator
 * it is virtual, so a session is the same every run.
 *
 * What the last frame showed can be read back as data through the UI kit's
 * record (jim/ui.h: jim_ui_count, jim_ui_item_at, jim_ui_find).
 */
#ifndef JIM_OS_H
#define JIM_OS_H

#include <stdint.h>

#include "jim/gfx.h"
#include "jim/input.h"

#define JIM_OS_VERSION "0.1.0"

void jim_os_start(jim_canvas screen, jim_rect safe, uint32_t now_ms);
void jim_os_input(const jim_input *event, uint32_t now_ms);
void jim_os_tick(uint32_t now_ms);

/* Frames presented since start. */
uint32_t jim_os_frames(void);

#endif
