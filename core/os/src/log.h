/* The log service (ADR 0020, section 2: the first service; jim/module.h's jim_log_service). Private to the core. */
#ifndef JIM_OS_LOG_H
#define JIM_OS_LOG_H

#include <stdint.h>

#include "jim/module.h"

/* The module's log table, if it declared the capability "log" (its .jmod header's JIM_MODFILE_CAP_LOG), else null; and
 * null if the service's table of modules is full (said once in the log). Main loop. */
const jim_log_service *jim_log_given(const jim_module *m);
/* A line for module `m` (the isolated call's, copied out of its exchange by isolate.c): as its table's write, the
 * module found by its descriptor. Main loop or the audio path. 0, or -1 dropped (no table: it wasn't given one). */
int jim_log_from(const jim_module *m, uint32_t level, const char *text);
/* Main loop, once a pass: the lines queued since the last written out (a write only queues), the time for the rate
 * limit. */
void jim_log_tick(uint32_t now_ms);

#endif
