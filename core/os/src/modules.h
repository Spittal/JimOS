/* Module files while the OS runs (ADR 0018): the core's side. The public calls are in jim/os.h (jim_os_module_*). */
#ifndef JIM_OS_MODULES_H
#define JIM_OS_MODULES_H

#include <stdint.h>

#include "jim/modfile.h"
#include "jim/module.h"

/* Each pass of the main loop: frees replaced modules' memory once nothing runs it, and follows the modules folder (a
 * step a pass: loads its new and changed files, unloads the modules whose file went). */
void jim_modules_tick(void);
/* Whether the modules folder has been read once (a saved setup waits for it, so its modules are there). */
int jim_modules_ready(void);
/* Nothing installed, the modules folder read: the screen says so and how to add modules (os.c). */
int jim_modules_none(void);
/* A module a sound or the saved setup names isn't here: said in the log and on screen, with its id. `what`: "an
 * effect", "a source"... */
void jim_modules_missing(const char *what, const char *id);

/* The one way the core runs a module's audio, idle work and drawing (ADR 0018, "Seams for isolation"): every call of
 * those fields goes through these. Today a direct call, built in or loaded alike (as fast as built in); a module
 * that is to run isolated is wrapped here, and only here (jim_os_module_at() says which code is a file's). */
static inline __attribute__((always_inline)) void jim_module_call_process(const jim_module *m, void *state,
                                                                          const q31 *in_l, const q31 *in_r, q31 *out_l,
                                                                          q31 *out_r, uint32_t frames)
{
    m->process(state, in_l, in_r, out_l, out_r, frames);
}
static inline __attribute__((always_inline)) void jim_module_call_idle(const jim_module *m, void *state)
{
    m->idle(state);
}
static inline __attribute__((always_inline)) void jim_module_call_draw(const jim_module *m, const void *state,
                                                                       const struct jim_canvas *c)
{
    m->draw(state, c);
}

/* os.c's: a word in the bottom bar for a few seconds (`first` then `second`). */
void jim_os_say(const char *first, const char *second);
/* os.c's: `old` is gone, `now` (or null) took its places: what the screen holds of `old` follows. */
void jim_os_module_replaced(const jim_module *old, const jim_module *now);

#endif
