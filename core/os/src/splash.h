/*
 * The start screen (the owner, 2026-12-06: "a fun animation of JimOS logo animating in"): shown from the start until
 * the setup kept across restarts is back (live.c) and any sample it names has loaded, so nothing appears or plays and
 * then changes under the player. The core decides when it ends (os.c); this file only draws it. Main loop only.
 */
#ifndef JIM_OS_SPLASH_H
#define JIM_OS_SPLASH_H

#include <stdint.h>

#include "jim/gfx.h"

/* How long the animation runs: the start screen stays at least this long, then until the setup is back. */
#define JIM_SPLASH_ANIMATION_MS 1800u

/* The start screen into `c`, `ms` after it began. `waiting`: the animation has run and the setup isn't back yet (four
 * dots under the logo take turns). Records "start" ("JimOS") and "start.waiting" ("yes" or "no"). */
void jim_splash_draw(const jim_canvas *c, uint32_t ms, int waiting);

#endif
