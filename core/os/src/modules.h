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
/* A module a sound or the saved setup names isn't here: said in the log and on screen, with its id. `what`: "an
 * effect", "a source"... */
void jim_modules_missing(const char *what, const char *id);

/* os.c's: a word in the bottom bar for a few seconds (`first` then `second`). */
void jim_os_say(const char *first, const char *second);
/* os.c's: `old` is gone, `now` (or null) took its places: what the screen holds of `old` follows. */
void jim_os_module_replaced(const jim_module *old, const jim_module *now);

#endif
