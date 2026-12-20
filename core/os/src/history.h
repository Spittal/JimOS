/*
 * The undo history (issue #127; the owner, 2026-12-20): one ordered timeline across the OS, the last
 * JIM_HISTORY_MAX steps, and a cursor: the steps before it are done, the ones after it undone (and can be done again,
 * until a new step drops them).
 *
 * A step is a change a player made. Here, a parameter the host keeps its value for, turned on a page: the core
 * records it, the module does nothing. A turn of one parameter is one step until the turn settles
 * (JIM_HISTORY_SETTLE_MS without a turn of it) or anything else is touched (jim_history_close). Each step keeps the
 * value from before it and after it, so going back and going forward are the same thing.
 *
 * The history keeps the order and the words; the shell applies a step (the value put back, the module told). A step
 * whose module is no longer in its place leaves the history (jim_history_prune): there is nothing to undo it into.
 * Gone at a power cut: it is RAM only.
 *
 * Main loop only. Inside core/os.
 */
#ifndef JIM_OS_HISTORY_H
#define JIM_OS_HISTORY_H

#include <stdint.h>

#define JIM_HISTORY_MAX 50u        /* the owner: 50 to start, calibrated later */
#define JIM_HISTORY_SETTLE_MS 600u /* a turn's step stays open this long after its last detent */
#define JIM_HISTORY_NAME 13u       /* a name, 12 characters (JIM_NAME_MAX) and the 0 */

typedef struct jim_history_step {
    const void *module;      /* the module the step was made on (its place must still hold it) */
    uint8_t unit, place;     /* where: the graph's unit and place */
    uint8_t param;           /* the parameter, 0..JIM_PARAM_COUNT-1 */
    uint8_t pad;
    uint16_t before, after;  /* its value before the step and after it, as the host keeps it */
    uint32_t at_ms;          /* its last change: a turn within JIM_HISTORY_SETTLE_MS of it is the same step */
    char module_name[JIM_HISTORY_NAME], name[JIM_HISTORY_NAME]; /* the words: "tone", "cutoff" */
} jim_history_step;

void jim_history_clear(void);
/* Anything else touched: the next change is a new step. */
void jim_history_close(void);
/* A parameter changed from `before` to `after`: a new step, or the open one if it is this parameter's turn, still
 * going. Steps undone are dropped first (a new change ends going back and forth). */
void jim_history_param(const void *module, unsigned unit, unsigned place, unsigned param, uint16_t before,
                       uint16_t after, uint32_t now_ms, const char *module_name, const char *name);
unsigned jim_history_count(void);  /* steps kept */
unsigned jim_history_cursor(void); /* the steps done: 0..count */
const jim_history_step *jim_history_at(unsigned i); /* 0 the oldest; null past the end */
/* The cursor moved (the shell has applied the steps between); closes the open step. */
void jim_history_set_cursor(unsigned cursor);
/* Steps for which `gone` says yes leave the history, the cursor kept on the same steps. */
void jim_history_prune(int (*gone)(const jim_history_step *step));

#endif
