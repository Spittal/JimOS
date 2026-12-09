/*
 * The core's side of drawing for an isolated module (ADR 0019, E234): not a module's header (tools/gen_exports.py reads
 * only jim/gfx.h, jim/path.h, jim/ui.h and the DSP's), so nothing here is an export.
 *
 * An isolated module draws with the drawing library's own code, in its user mode, inside its draw window: the core
 * hands it a canvas whose list (jim_list) lies there, points the library's working state there (jim_path_work_use),
 * and, once the call is back, checks every call the module's list holds before it joins the frame (jim_list_join) or
 * is played (jim_list_check, jim_list_play). The worst a module can then draw is anything inside its own area.
 */
#ifndef JIM_GFX_WORK_H
#define JIM_GFX_WORK_H

#include <stdint.h>

#include "jim/gfx.h"

/* The library's working state (path.c: the shape being built, the halves waiting, a solid fill's rows, the filler's
 * band and cells) in `mem` from now on, `bytes` of it (at least jim_path_work_bytes(); more gives the filler more
 * cells, up to its own 16 KB); null: the core's own again. 0, or -1 if `bytes` is too few. Main loop only. */
int jim_path_work_use(void *mem, uint32_t bytes);
uint32_t jim_path_work_bytes(void);

/* A call of the list's that clips what follows to `r` (written whatever the list's last clip was), and `r` as its
 * clip. 0, or -1 if the list is full. */
int jim_list_clip_to(jim_list *l, jim_rect r);

/* A list another wrote (an isolated module), made safe to play, in place: its words and room set to `words` and
 * `max_words` (the core's own record of them), every call's length and kind checked, the list beginning with a clip,
 * each clip, fill and image clamped to `allowed`, each text ending in its call, each path's words checked
 * (jim_path_check) and its box written from them, each image's pixels `readable` for all it can read (and 2-byte
 * aligned). 0, its calls counted and its last clip in `clip`; -1 if any call isn't one the library writes. */
int jim_list_check(jim_list *l, uint16_t *words, uint32_t max_words, jim_rect allowed,
                   int (*readable)(const void *p, uint32_t bytes));

/* `used` words of another's list (`words`: an isolated module's, as it left them) after `to`'s: copied first, then
 * checked there (jim_list_check, out of the writer's reach) and kept. 0; -1 if they aren't calls the library writes
 * (`to` as it was); -2 if there's no room (`to` overflowed). */
int jim_list_join(jim_list *to, const uint16_t *words, uint32_t used, jim_rect allowed,
                  int (*readable)(const void *p, uint32_t bytes));

#endif
