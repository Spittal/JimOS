/*
 * The core's seam for isolated modules (ADR 0019, SAFETY.md S10): how the core enters a loaded module's callback
 * isolated, and what it does when one faults or overruns. The platform does the isolating (on the unit: user mode,
 * CPLB windows, the core timer: platform/op1/src/isolate.c); the core only asks for a call and hears how it ended.
 *
 * - jim_isolate_call: the callback run through the platform's ops. A module that faulted or overran is marked dead in
 *   that same call and never entered again; the call returns -1 and the caller carries on as if it were bypassed
 *   (silence from a source, its input passed through by an effect).
 * - jim_isolate_service (the main loop, each pass): each newly dead module is named in the log and on screen, and
 *   handed to the unload hook (the loader's jim_os_module_unload, by id). The audio path never logs or unloads.
 * - Without ops (the simulator, the host) a call is made directly: there is nothing to isolate it with, and nothing
 *   there for a module to harm. On the unit the ops are always given; a module file never runs without them (S10).
 */
#ifndef JIM_OS_ISOLATE_H
#define JIM_OS_ISOLATE_H

#include <stdint.h>

enum {
    JIM_ISOLATE_RETURNED = 1,
    JIM_ISOLATE_FAULT = 2,   /* the module did something user mode forbids: an MMR, a protected instruction, a write
                              * outside its memory, a bad address */
    JIM_ISOLATE_OVERRUN = 3, /* its budget spent */
    JIM_ISOLATE_REFUSED = 4, /* the platform can't make this call isolated (from an exception's level) */
};

typedef struct jim_isolate_end {
    uint32_t status, ret, cause, pc, addr, elapsed;
} jim_isolate_end;

typedef struct jim_isolation_ops {
    /* fn(args...) for the domain, at most `budget` cycles; fills `end`, returns its status. */
    uint32_t (*call)(void *domain, const void *fn, const uint32_t *args, uint32_t nargs, uint32_t budget,
                     jim_isolate_end *end);
} jim_isolation_ops;

/* One isolated module, owned by whoever loaded it. `domain` the platform's (its memory and windows). */
typedef struct jim_isolated {
    const char *id;   /* for the unload hook */
    const char *name; /* for the screen */
    void *domain;
    uint32_t budget_audio, budget_main; /* cycles a callback may take, from the audio path and from the main loop */
    volatile uint8_t dead;
    uint8_t reported;
    jim_isolate_end end; /* how the last call that killed it ended */
} jim_isolated;

#define JIM_ISOLATED_MAX 16

void jim_os_isolation(const jim_isolation_ops *ops);
/* 1 if calls are isolated (the platform gave ops). */
int jim_isolate_active(void);
void jim_isolate_set_unload(int (*unload)(const char *id, const char *why));
/* Watched by jim_isolate_service: 0, or -1 (full). */
int jim_isolate_add(jim_isolated *m);
void jim_isolate_remove(jim_isolated *m);
/* 0 and the callback's return in *ret, or -1: the module is dead (now or before). `from_audio`: the budget to use. */
int jim_isolate_call(jim_isolated *m, const void *fn, const uint32_t *args, uint32_t nargs, int from_audio,
                     uint32_t *ret);
/* What ended a dead module, in words: "stopped: <why> at <pc>". */
void jim_isolate_describe(const jim_isolated *m, char *out, uint32_t max);
/* The main loop: dead modules named and unloaded. Returns how many were. */
int jim_isolate_service(void);

#endif
