/* The list's writers (list.c), called by the drawing calls when their canvas has a list. */
#ifndef JIM_GFX_LIST_H
#define JIM_GFX_LIST_H

#include "jim/gfx.h"
#include "jim/path.h"

/* already clipped to the canvas */
void jim_list_fill(const jim_canvas *c, int x0, int y0, int x1, int y1, jim_rgb565 colour);
/* returns what jim_text does; `outside`: no row of it is on the canvas */
int jim_list_text(const jim_canvas *c, int x, int y, int scale, const char *s, jim_rgb565 colour, int outside);
/* width 0: a polygon, filled; otherwise a line (count 2) or a polyline */
void jim_list_points(const jim_canvas *c, const jim_point *points, int count, int closed, int width,
                     jim_rgb565 colour, int alpha);
/* a path stroked with `s` (or filled: s 0), touching rows y0..y1-1 */
void jim_list_path(const jim_canvas *c, const jim_path *p, const jim_style *s, jim_rgb565 colour, int alpha, int y0,
                   int y1);

#endif
