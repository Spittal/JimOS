/*
 * T2 in drum mode: the dynamic envelope's page (the OP-1 guide v2.2, 6.4, p. 14; docs/plans/drum-envelope.md, E163),
 * for a drum source with JIM_FLAG_DRUM_ENV. The host keeps the drum channel's four settings (os.c) and sends them as
 * JIM_EVENT_VOICE; the engines apply them (jim/dsp/drum_env.h). This file says what the values are and draws them:
 *   - jim_drum_env_bank: the four controls as a module declares its own (names, initial values);
 *   - jim_drum_env_page_draw: the page, from the four values (Q15, as sent);
 *   - jim_drum_env_page_hints: help for the page.
 * Everything here is off the audio path (JIM_COLD).
 */
#ifndef JIM_OS_DRUM_ENV_PAGE_H
#define JIM_OS_DRUM_ENV_PAGE_H

#include "jim/dsp/drum_env.h"
#include "jim/dsp/fixed.h"
#include "jim/gfx.h"
#include "jim/module.h"
#include "jim/ui.h"

extern const jim_param_info jim_drum_env_bank[JIM_DRUM_ENV_SETTINGS];

/* A setting's value as the page shows it: a level "0%".."100%"; region the plateau's span over the hit, "33-67%". */
void jim_drum_env_page_format(unsigned setting, q15 value, char *out, int max);

/* The page into `c`: the envelope over a hit and the four values. Records "drumenv.page" ("dynamic envelope") and
 * "drumenv.<name>" for each value ("drumenv.attack": "100%"). */
void jim_drum_env_page_draw(const jim_canvas *c, const q15 values[JIM_DRUM_ENV_SETTINGS]);

/* Help for the page: the four encoders, then a note. Returns the number of hints written, at most `max`. */
int jim_drum_env_page_hints(jim_ui_hint *hints, int max);

#endif
