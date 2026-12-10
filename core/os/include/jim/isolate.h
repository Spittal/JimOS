/*
 * The core's seam for isolated modules (ADR 0019, SAFETY.md S10): how the core runs a module file that has no
 * privileges, and what it does when one faults or overruns. The platform does the isolating (on the unit: user mode,
 * CPLB windows, the core timer: platform/op1/src/isolate.c); the core asks for calls and hears how they ended.
 *
 * - A module is isolated from its load to its unload (jim_isolate_open, jim_isolate_close: the loader's, modules.c).
 *   Its states and bulk come from its own memory (jim_isolate_state, jim_isolate_bulk), every callback of it goes
 *   through the jim_isolated_* calls (modules.h's entry points), which hand it what it may write (its out buffers, a
 *   text, its saved state) in the call's exchange and copy the result back.
 * - What it asks of the core while it runs comes back as requests: its services' tables fill a queue the core empties
 *   after the call (the reducer still decides). It draws with the UI kit's own code in its user mode, into a list in its
 *   draw window, which the core checks before it joins the frame (E234: isolate.c, "drawing").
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
                              * outside its memory, a bad address; or it left a list the library can't have written */
    JIM_ISOLATE_OVERRUN = 3, /* its budget spent */
    JIM_ISOLATE_REFUSED = 4, /* the platform can't make this call isolated (from an exception's level) */
};
#define JIM_ISOLATE_DRAW 1u          /* a call's flag: the draw window is the module's to write while it runs */
#define JIM_ISOLATE_BAD_LIST 0x100u  /* a fault's cause (not an EXCAUSE): its list wasn't one the library writes */
#define JIM_ISOLATE_BUS_ERROR 0x200u /* a fault's cause, with the platform's code in its low 5 bits (E251): an access
                                      * the hardware couldn't complete; `pc` is then near it, not at it */

typedef struct jim_isolate_end {
    uint32_t status, ret, cause, pc, addr, elapsed, gates;
    uint32_t levels, context; /* the platform's: where the call was made from, the context it ran with */
} jim_isolate_end;

typedef struct jim_isolation_ops {
    /* fn(args...) for the domain, at most `budget` cycles, `flags` (JIM_ISOLATE_DRAW); fills `end`, returns its
     * status. */
    uint32_t (*call)(void *domain, const void *fn, const uint32_t *args, uint32_t nargs, uint32_t budget,
                     uint32_t flags, jim_isolate_end *end);
    /* A domain: a module's own memory, none yet; null if there are too many. close: every page of it back. */
    void *(*open)(void);
    void (*close)(void *domain);
    /* E252: a page of the domain's own memory for `bytes` (*got its size: the platform's page sizes; less than asked
     * if no page that large is free), or null; not cleared. give: a page back. wipe: [p, p + bytes) of a page
     * zeroed. */
    void *(*take)(void *domain, uint32_t bytes, uint32_t flags, uint32_t *got);
    void (*give)(void *domain, void *page);
    void (*wipe)(void *domain, void *p, uint32_t bytes);
    /* The exchange of a call `domain` makes now (the audio path's, *audio 1, or the main loop's): memory the module may
     * write. Its windows are put in first, so the core's writes to the exchange go through them (E236). */
    void *(*exchange)(void *domain, uint32_t *bytes, int *audio);
    /* Whether a supervisor read of [p, p + bytes) is harmless (memory, never an MMR). */
    int (*readable)(const void *p, uint32_t bytes);
    /* The draw window (the main loop's): memory a call with JIM_ISOLATE_DRAW may write, and only that call. */
    void *(*draw_window)(uint32_t *bytes);
    /* E285: the core's [base, base + bytes) lent to the domain: the part of it the domain may write while its calls
     * run and at no other time (*got its bytes; the platform's page sizes: less than all of it, or null: none of it
     * can be). One piece a domain; base null takes it back. Null: the platform lends nothing. */
    void *(*lend)(void *domain, void *base, uint32_t bytes, uint32_t *got);
} jim_isolation_ops;

#define JIM_ISOLATED_MAX 48 /* modules isolated at once (E252: one that is placed nowhere holds no memory; 39 ship) */
#define JIM_ISOLATE_TAKE_RUN 1u /* take's flag: several small pages in a row will do (a module's static data, E254) */
#define JIM_ISOLATE_PAGES 6 /* pages of its own memory a module may hold at once (the platform's too) */
/* Cycles a callback may take: from the audio path (a chunk's call; a block is 1.16 M cycles on the unit) and from the
 * main loop. */
#define JIM_ISOLATE_BUDGET_AUDIO 400000u
#define JIM_ISOLATE_BUDGET_MAIN 40000000u
/* E252: init() from the main loop, once a place: a module may build its tables there (the default set's fabric: 100 ms
 * on the unit, with the audio's interrupts counted in). A runaway init holds the main loop this long, once; the audio
 * plays on. */
#define JIM_ISOLATE_BUDGET_INIT 160000000u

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
/* What the kind of `m` needs that an isolated module can't have yet: null, or why (E285: a utility alone). */
const char *jim_isolate_unsupported(const jim_module *m);

/* Whether `m`'s memory is its own (isolated, and the platform isolates): its states and bulk come from these. */
int jim_isolate_has_memory(const jim_module *m);
/* An isolated module's state and bulk (from its own memory): null if none is left. E252: its memory is pages the
 * platform gives as these need them (a state or a bulk goes into a page it already has if it fits, else a new one of
 * the smallest size that holds it; a bulk gets less when no page that large is free, as the ABI allows), each given
 * back when nothing in it is in use. jim_isolate_free: 1 if `p` was one of them (now free), 0 if it isn't the
 * isolation's. */
void *jim_isolate_state(const jim_module *m, uint32_t bytes, uint32_t align);
void *jim_isolate_bulk(const jim_module *m, uint32_t want, uint32_t *got);
int jim_isolate_free(void *p);
/* E285: the core's memory lent to an isolated module: its role's big share (the multitrack's, the album's ring), which
 * the core allocated ([base, base + bytes), cleared) and still owns. The part the module may write while its calls
 * run (*got its bytes), or null: the platform can't lend any of it (the caller frees it and gives the module its own
 * memory instead). jim_isolate_unlend: `p` (what jim_isolate_lend returned) taken back, the core's allocation
 * returned for the caller to free; any other pointer is returned as it is. */
void *jim_isolate_lend(const jim_module *m, void *base, uint32_t bytes, uint32_t *got);
void *jim_isolate_unlend(void *p);
/* E254: `bytes` of its own memory (zeroed) for its file's data and bss, kept until it is closed: the loader links
 * its file with them there (jim_modfile_link_apart), so its code can write them in user mode. Null: there is no
 * platform to isolate it (its data stays in its block), or no room. */
void *jim_isolate_statics(const jim_module *m, uint32_t bytes);
/* config_for's last word for an isolated module: its services' requests through the request queue, no core scratch. */
void jim_isolate_config(const jim_module *m, jim_module_config *config);

/* A service's request from an isolated module (services.c's isolated tables; ADR 0020): called in the module's user
 * mode, it only writes the call's queue. After the call the core hands it to jim_services_request, which checks the
 * module's capability. 0, or -1 (no call in progress, or the queue is full). */
int jim_isolate_request(uint8_t type, int32_t value);

/* E270: a request the core carries out itself after the call (storage, the sample library: services.h's JIM_ASK_*),
 * from an isolated module: called in the module's user mode, it only writes the call's queue of asks (`text` copied,
 * at most 96 characters). Only a call made from the main loop has one: JIM_ASKED, or -7 (JIM_STORAGE_NOT_NOW: the
 * audio path's call, no call in progress, or two asked already). After the call the core hands each to
 * jim_services_ask. */
int32_t jim_isolate_ask(uint32_t op, const char *text, void *p, uint32_t a, uint32_t b);
/* Whether [p, p + bytes) is `m`'s own memory (its states, its bulk, its statics, its file's block): what the core may
 * read from or write to on an isolated module's word. 1 for any memory where nothing isolates (no platform ops: the
 * simulator), as the module's memory is then the core's. */
int jim_isolate_owns(const jim_module *m, const void *p, uint32_t bytes);

/* The callbacks (modules.h). Each as the descriptor's, made isolated. */
void jim_isolated_process(const jim_module *m, void *state, const q31 *in_l, const q31 *in_r, q31 *out_l, q31 *out_r,
                          uint32_t frames);
void jim_isolated_multitrack(const jim_module *m, void *state, q31 *l, q31 *r, uint32_t frames, q31 *const *tracks,
                             uint32_t count);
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

/* Whether a supervisor read of [p, p + bytes) is harmless (the platform's answer; 1 without one). */
int jim_isolate_readable(const void *p, uint32_t bytes);
/* What ended a dead module, in words: "stopped: <why> at <pc>". */
void jim_isolate_describe(const jim_isolate_end *e, char *out, uint32_t max);
/* The main loop: a dead module named (the log, the screen), and its id returned for the loader to unload (one a call),
 * or null. */
const char *jim_isolate_service(void);
/* For the log's cpu line and `jimos module list`: calls, gates and cycles of `m` since the last read (reset). */
void jim_isolate_counts(const jim_module *m, uint32_t *calls, uint32_t *gates, uint32_t *cycles);

#endif
