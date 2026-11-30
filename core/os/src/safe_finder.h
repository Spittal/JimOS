/*
 * The safe-area finder (M3.17, E42): a diagnostic page for measuring the bezel. Four one-pixel lines, one per
 * encoder in its colour: enc1 (blue) the left edge, enc2 (green) the top, enc3 (white) the right, enc4 (orange)
 * the bottom, a pixel a detent. Move each line out until it disappears under the bezel, then back one: the lines
 * then sit on the outermost visible pixels. Every change is logged ("safe: left 0 top 0 right 316 bottom 146
 * rect 0,0,317,147": module "safe"). Private to core/os.
 */
#ifndef JIM_OS_SAFE_FINDER_H
#define JIM_OS_SAFE_FINDER_H

#include "jim/gfx.h"
#include "jim/input.h"

/* Opens the finder with the lines on the edges of `safe` (exclusive ends) of a width x height screen. */
void jim_safe_finder_open(jim_rect safe, int width, int height);
/* The rectangle the lines enclose, as a safe area (exclusive ends). */
jim_rect jim_safe_finder_rect(void);
/* An encoder turn moves its line; returns 1 if it changed anything. */
int jim_safe_finder_turn(const jim_input *event);
/* Draws the page over the whole screen (it ignores the safe area: that is what it measures). */
void jim_safe_finder_draw(const jim_canvas *c);

#endif
