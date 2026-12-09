/*
 * The core's seam for isolated modules (ADR 0019, SAFETY.md S10): how the core runs a module file that has no
 * privileges, and what it does when one faults or overruns. The platform does the isolating (on the unit: user mode,
 * CPLB windows, the core timer: platform/op1/src/isolate.c); the core asks for calls and hears how they ended.
 *
 * - A module is isolated from its load to its unload (jim_isolate_open, jim_isolate_close: the loader's, modules.c).
 *   Its states and bulk come from its own memory (jim_isolate_state, jim_isolate_bulk), every callback of it goes
 *   through the jim_isolated_* calls (modules.h's entry points), which hand it what it may write (its out buffers, a
 *   text, its saved state) in the call's exchange and copy the result back.
 * - What it asks of the core while it runs comes back as requests: config.post fills a queue the core empties after
 *   the call (the reducer still decides); a drawing call is a gate (core/os/isolated.def, gates.c).
 * - A module that faulted or overran is dead from that call on: never entered again, its calls answer as if it were
 *   bypassed (silence from a source, its input passed by an effect). The main loop's jim_isolate_service names it in
 *   the log and on screen and unloads it (the loader's jim_os_module_unload). The audio path never logs or unloads.
 * - Without ops (the simulator, the host) an isolated module's calls are made directly and its memory is the core's:
 *   there is nothing to isolate it with, and nothing there for a module to harm. On the unit the ops are always given.
 */
#ifndef JIM_OS_ISOLATE_H
#define JIM_OS_ISOLATE_H

#include <stdint.h>

#include "jim/module.h"

enum {
    JIM_ISOLATE_RETURNED = 1,
    JIM_ISOLATE_FAULT = 2,   /* the module did something user mode forbids: an MMR, a protected instruction, a write
                              * outside its memory, a bad address, a gate refused */
    JIM_ISOLATE_OVERRUN = 3, /* its budget spent */
    JIM_ISOLATE_REFUSED = 4, /* the platform can't make this call isolated (from an exception's level) */
    JIM_ISOLATE_SERVICE = 5, /* (between the core and the platform) the call asked a gate and waits: ops->resume */
};

typedef struct jim_isolate_end {
    uint32_t status, ret, cause, pc, addr, elapsed, gates;
    uint32_t levels, context; /* the platform's: where the call was made from, the context it ran with */
} jim_isolate_end;

typedef struct jim_isolation_ops {
    /* fn(args...) for the domain, at most `budget` cycles; fills `end`, returns its status. */
    uint32_t (*call)(void *domain, const void *fn, const uint32_t *args, uint32_t nargs, uint32_t budget,
                     jim_isolate_end *end);
    /* A domain: `home_bytes` of its own memory (cleared) and up to `bulk_bytes` of bulk; null if there's no room. */
    void *(*open)(uint32_t home_bytes, uint32_t bulk_bytes, void **home, uint32_t *home_got, void **bulk,
                  uint32_t *bulk_got);
    void (*close)(void *domain);
    /* The exchange of a call made now (the audio path's, *audio 1, or the main loop's): memory the module may write. */
    void *(*exchange)(uint32_t *bytes, int *audio);
    /* Whether a supervisor read of [p, p + bytes) is harmless (memory, never an MMR). */
    int (*readable)(const void *p, uint32_t bytes);
    /* After a call ended SERVICE (only from the main loop): the gate it asked (*index) and its first 10 arguments. */
    const uint32_t *(*service)(uint32_t *index);
    /* That call goes on, the gate having returned `ret` (ok 0: refused, the call ends as a fault). As call returns. */
    uint32_t (*resume)(uint32_t ret, int ok, jim_isolate_end *end);
} jim_isolation_ops;

#define JIM_ISOLATED_MAX 16
/* Cycles a callback may take: from the audio path (a chunk's call; a block is 1.16 M cycles on the unit) and from the
 * main loop. */
#define JIM_ISOLATE_BUDGET_AUDIO 400000u
#define JIM_ISOLATE_BUDGET_MAIN 40000000u

void jim_os_isolation(const jim_isolation_ops *ops);
/* 1 if calls are isolated (the platform gave ops). */
int jim_isolate_active(void);

/* The loader's: `m` (its code [block, block + bytes)) runs isolated from now on. 0, or -1 and why. Its descriptor's
 * pointers are checked to lie in its block (the core reads them in supervisor mode). */
int jim_isolate_open(const jim_module *m, const void *block, uint32_t block_bytes, const char **why);
/* No longer: its memory goes back (call once nothing runs it). */
void jim_isolate_close(const jim_module *m);
/* How many modules are isolated, and whether `m` is (the entry points' test: modules.h). */
extern volatile uint32_t jim_isolated_count;
int jim_isolate_is(const jim_module *m);
/* What the kind and flags of `m` need that an isolated module can't have yet: null, or why ("a mixer"). */
const char *jim_isolate_unsupported(const jim_module *m);

/* Whether `m`'s memory is its own (isolated, and the platform isolates): its states and bulk come from these. */
int jim_isolate_has_memory(const jim_module *m);
/* An isolated module's state and bulk (from its own memory): null if none is left. jim_isolate_free: 1 if `p` was
 * one of them (now free), 0 if it isn't the isolation's. */
void *jim_isolate_state(const jim_module *m, uint32_t bytes, uint32_t align);
void *jim_isolate_bulk(const jim_module *m, uint32_t want, uint32_t *got);
int jim_isolate_free(void *p);
/* config_for's last word for an isolated module: post through the request queue, no core scratch, no sample
 * library (it reads storage). */
void jim_isolate_config(const jim_module *m, jim_module_config *config);

/* The callbacks (modules.h). Each as the descriptor's, made isolated. */
void jim_isolated_process(const jim_module *m, void *state, const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r,
                          uint32_t frames);
void jim_isolated_init(const jim_module *m, void *state, const jim_module_config *config);
void jim_isolated_event(const jim_module *m, void *state, const jim_event *event);
void jim_isolated_idle(const jim_module *m, void *state);
void jim_isolated_background(const jim_module *m, void *state);
void jim_isolated_draw(const jim_module *m, const void *state, const struct jim_canvas *c);
void jim_isolated_visual(const jim_module *m, const void *state, const struct jim_canvas *c, int x0, int y0, int x1,
                         int y1);
int jim_isolated_show(const jim_module *m, const void *state, uint32_t param, char *text, uint32_t max);
int jim_isolated_animating(const jim_module *m, const void *state);
uint32_t jim_isolated_save(const jim_module *m, const void *state, void *out, uint32_t max);
int jim_isolated_load(const jim_module *m, void *state, const void *in, uint32_t bytes, uint16_t version);
uint32_t jim_isolated_word(const jim_module *m, const void *fn, const void *state); /* bulk_used and the like */
uint32_t jim_isolated_setting(const jim_module *m, const void *state, uint32_t index);
uint32_t jim_isolated_notes(const jim_module *m, void *state, uint32_t frames, jim_event *out, uint32_t max);
q15 jim_isolated_modulate(const jim_module *m, void *state, uint32_t frames);
const jim_controls *jim_isolated_controls(const jim_module *m, const void *state);

/* A gate's service (the platform's, from a module's call; core/os/isolated.def): 0 and *ret, or -1 (refused). */
int jim_isolate_gate(uint32_t index, const uint32_t *args, uint32_t *ret);
/* The same with host-sized words (the tests'): args[10]. */
int jim_isolate_gate_call(uint32_t index, const uintptr_t *args, uintptr_t *ret);
/* Whether a supervisor read of [p, p + bytes) is harmless (the platform's answer; 1 without one). */
int jim_isolate_readable(const void *p, uint32_t bytes);
/* The canvas a draw or visual call was handed (the gates' 'c'), set around those calls; null outside them. */
void jim_isolate_gate_canvas(const struct jim_canvas *c);
/* The isolated variants (isolated.def's JIM_SUBST), run in the module's user mode. */
struct jim_path;
void jim_isolated_jim_path_begin(struct jim_path *p, int16_t *words, int max_words);
void jim_isolated_jim_path_scratch(void *cells, uint32_t bytes);

/* What ended a dead module, in words: "stopped: <why> at <pc>". */
void jim_isolate_describe(const jim_isolate_end *e, char *out, uint32_t max);
/* The main loop: a dead module named (the log, the screen), and its id returned for the loader to unload (one a call),
 * or null. */
const char *jim_isolate_service(void);
/* For the log's cpu line and `jimos module list`: calls, gates and cycles of `m` since the last read (reset). */
void jim_isolate_counts(const jim_module *m, uint32_t *calls, uint32_t *gates, uint32_t *cycles);

#endif
