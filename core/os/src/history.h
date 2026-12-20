/*
 * The undo history (issue #127; the owner, 2026-12-20): one ordered timeline across the OS, the last
 * JIM_HISTORY_MAX steps, and a cursor: the steps before it are done, the ones after it undone (and can be done again,
 * until a new step drops them).
 *
 * A step is a change a player made, of two kinds:
 * - a parameter the host keeps its value for, turned on a page: the core records it, the module does nothing. A turn
 *   of one parameter is one step until the turn settles (JIM_HISTORY_SETTLE_MS without a turn of it) or anything
 *   else is touched (jim_history_close). It keeps the value from before it and after it, so going back and going
 *   forward are the same thing;
 * - a module's own (the history service, "history": a take, an edit): the module keeps what undoing it needs, the
 *   history only its id and its words. The shell tells the module to undo or redo it, and tells it when the step
 *   leaves the history (the drop callback), so what it kept may go.
 *
 * The history keeps the order and the words; the shell applies a step. A step whose module is no longer in its place
 * leaves the history (jim_history_prune, jim_history_follow): there is nothing to undo it into. Gone at a power cut:
 * it is RAM only.
 *
 * Main loop only. Inside core/os.
 */
#ifndef JIM_OS_HISTORY_H
#define JIM_OS_HISTORY_H

#include <stdint.h>

#define JIM_HISTORY_MAX 50u        /* the owner: 50 to start, calibrated later */
#define JIM_HISTORY_SETTLE_MS 600u /* a turn's step stays open this long after its last detent */
#define JIM_HISTORY_NAME 13u       /* a name, 12 characters (JIM_NAME_MAX) and the 0 */

enum { JIM_HISTORY_PARAM, JIM_HISTORY_MODULE };

typedef struct jim_history_entry {
    const void *module;      /* the module the step was made on (its place must still hold it) */
    uint8_t unit, place;     /* where: the graph's unit and place */
    uint8_t kind;            /* JIM_HISTORY_PARAM or JIM_HISTORY_MODULE */
    uint8_t param;           /* a parameter's: 0..JIM_PARAM_COUNT-1 */
    uint16_t before, after;  /* a parameter's value before the step and after it, as the host keeps it; a module's
                              * step: `before` its id */
    uint32_t at_ms;          /* its last change: a turn within JIM_HISTORY_SETTLE_MS of it is the same step */
    char module_name[JIM_HISTORY_NAME], name[JIM_HISTORY_NAME]; /* the words: "tone", "cutoff" */
} jim_history_entry;

void jim_history_clear(void);
/* Anything else touched: the next change is a new step. */
void jim_history_close(void);
/* A parameter changed from `before` to `after`: a new step, or the open one if it is this parameter's turn, still
 * going. Steps undone are dropped first (a new change ends going back and forth). */
void jim_history_param(const void *module, unsigned unit, unsigned place, unsigned param, uint16_t before,
                       uint16_t after, uint32_t now_ms, const char *module_name, const char *name);
/* A module's own step `id`, named `name` (the history service). Never joined to another. */
void jim_history_module(const void *module, unsigned unit, unsigned place, uint16_t id, const char *module_name,
                        const char *name);
/* Called for each step that leaves the history: the oldest past JIM_HISTORY_MAX, the undone dropped by a new step, a
 * pruned one (the shell tells its module, if it is still there to hear it). Null: nobody told. */
void jim_history_on_drop(void (*dropped)(const jim_history_entry *step));
unsigned jim_history_count(void);  /* steps kept */
unsigned jim_history_cursor(void); /* the steps done: 0..count */
const jim_history_entry *jim_history_at(unsigned i); /* 0 the oldest; null past the end */
/* The cursor moved (the shell has applied the steps between); closes the open step. */
void jim_history_set_cursor(unsigned cursor);
/* Steps for which `gone` says yes leave the history (each to the drop callback), the cursor kept on the same steps. */
void jim_history_prune(int (*gone)(const jim_history_entry *step));
/* A module put in place `place` of `unit` (another, or the same one again: a fresh state): the steps made there leave
 * the history (the owner, 2026-12-20: "just wipe out the old modules"). */
void jim_history_forget(unsigned unit, unsigned place);
/* A unit's chain changed (audio.c's view_follow, as the routes follow it): `how` > 0, a module put at `place` (the
 * steps at it and after it one place on); < 0, the one at `place` removed (its steps leave, the ones after it one
 * place back); 0, `place` and `other` swapped. Only the chain's places, 1..JIM_CHAIN_MAX. */
void jim_history_follow(unsigned unit, unsigned place, unsigned other, int how);

#endif
