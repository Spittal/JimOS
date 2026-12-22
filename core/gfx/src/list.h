/* The list's writers (list.c), called by the drawing calls when their canvas has a list. */
#ifndef JIM_GFX_LIST_H
#define JIM_GFX_LIST_H

#include "jim/gfx.h"
#include "jim/path.h"

/* already clipped to the canvas */
void jim_list_fill(const jim_canvas *c, int x0, int y0, int x1, int y1, jim_rgb565 colour);
/* returns what jim_text does; `outside`: no row of it is on the canvas */
int jim_list_text(const jim_canvas *c, int x, int y, int scale, const char *s, jim_rgb565 colour, int outside);
/* a path stroked with `s` (or filled: s 0), touching rows y0..y1-1 */
void jim_list_path(const jim_canvas *c, const jim_path *p, const jim_style *s, jim_rgb565 colour, int alpha, int y0,
                   int y1);

/* A thin stroke as runs (path.c, E170): JIM_RUN_WORDS words each, in the columns x0..x1-1. Begin (0: no room), then each
 * run, which touches rows y0..y1-1. jim_path_runs draws them. */
#define JIM_RUN_WORDS 10
int jim_list_runs_begin(const jim_canvas *c, jim_rgb565 colour, int alpha, int x0, int x1);
uint16_t *jim_list_run(const jim_canvas *c, int y0, int y1); /* the next run's words, to write in place; 0: the list is full */
void jim_path_runs(const jim_canvas *c, jim_rgb565 colour, int alpha, int x0, int y0, int x1, int y1,
                   const uint16_t *runs, int count);

#endif
