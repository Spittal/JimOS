/*
 * Isolated calls on the unit (ADR 0019, SAFETY.md S10, E220-E224): a module's callback run in the processor's user
 * mode, where no MMR and no protected instruction is reachable (PRM rev 2.2 pp. 3-3, 3-4), with data CPLBs that let it
 * write only its own memory (its domain's windows and the context page of the call), under a budget kept by the core
 * timer. A fault or an overrun ends the call, never the OS. The mechanism: isolate_entry.S; the CPLBs and the arena:
 * isolate.c.
 *
 * The arena (E235: two 4 MB pages, each 4 MB aligned; os_main.c: SDRAM's last 4 MB, 0x03C00000, and 0x01C00000, the
 * bulk's last 4 MB; docs/memory.md):
 *   the first's MB 0 in 4 KB pages: page 0 the audio path's context, pages 1-255 small homes and bulks;
 *   its MB 1: the draw window (E234), its last 4 KB the main loop's context page;
 *   its MB 2-3 and the second's MB 0-3: 1 MB pages, each a big home or a bulk; or the second page whole, a 4 MB bulk.
 * A call's windows, DCPLB entries 13-15 (PRM rev 2.2 p6-53, p6-63: pages 1 KB, 4 KB, 1 MB or 4 MB, aligned to their
 * size; entries never overlap, EXCAUSE 0x27):
 *   13 the context page of the call (the audio path's or the main loop's: a user stack at its top, the core's exchange
 *      below it); for a drawing call (JIM_OP1_DRAW) the main loop's whole MB 1 instead: the draw window and the
 *      context page, user-writable for that call only;
 *   14 the module's home (its states), 15 its bulk (if any, and if not inside a big home).
 * Entry 12 is the core's own view of the arena (1 KB pages the miss handler maps, crash_entry.S).
 */
#ifndef JIM_PLATFORM_OP1_ISOLATE_H
#define JIM_PLATFORM_OP1_ISOLATE_H

#include <stdint.h>

#define JIM_OP1_ARENA_BYTES (4u << 20) /* each of its two pages */
#define JIM_OP1_CONTEXT_BYTES 4096u /* a context page */
#define JIM_OP1_STACK_AUDIO 1024u   /* the user stack of a call from the audio path, at its context page's top */
#define JIM_OP1_STACK_MAIN 1536u    /* from the main loop */

/* An isolated module's memory: the platform's; the core keeps it whole and never reads inside. */
typedef struct jim_op1_domain {
    uint32_t addr[2], data[2]; /* the DCPLB windows: [0] entry 14, its home; [1] entry 15, its bulk (0: none) */
    uint32_t home, home_bytes; /* its states (and bulk too, in a big home) */
    uint32_t bulk, bulk_bytes;
} jim_op1_domain;

enum {
    JIM_OP1_UCALL_RETURNED = 1,
    JIM_OP1_UCALL_FAULT = 2,   /* an exception in user mode: `cause` the EXCAUSE, `pc` RETX, `addr` the data address */
    JIM_OP1_UCALL_OVERRUN = 3, /* the budget spent: `pc` where it was */
    JIM_OP1_UCALL_REFUSED = 4, /* called from a level the mechanism doesn't leave (an exception's, two handlers') */
};
#define JIM_OP1_DRAW 1u /* a call's flag (the main loop's): the draw window is the module's to write while it runs */

/* The frame isolate_entry.S works in (its offsets are written there). */
typedef struct jim_op1_ucall_frame {
    uint32_t fn, args[6], usp, budget, status, ret, cause, pc, addr, elapsed;      /* 0-56 */
    uint32_t levels, imask, reti, ksp, outer, cycles0, outer_left, dstatus;        /* 60-88 */
    uint32_t resume;                                                               /* 92: unused (E234) */
    uint32_t spare[16];                                                            /* 96-156 */
    uint32_t usp_was; /* 160: USP at the call: a call it preempted had its stack there (E222) */
} jim_op1_ucall_frame;

typedef struct jim_op1_ucall_result {
    uint32_t status, ret, cause, pc, addr, dstatus, elapsed, gates;
    uint32_t levels, context; /* IPEND at the call; the context page it ran with */
} jim_op1_ucall_result;

/* Isolation on: `arena` and `arena2` (0: none), each 4 MB of SDRAM (4 MB aligned) nothing else uses, below 64 MB. The
 * miss handler's rotation then ends at entry 12 and never maps either; the vectors EVT6 (the budget), EVT14 and EVT15
 * (the way back) are set. From the main loop, once. */
void jim_op1_isolate_init(uint32_t arena, uint32_t arena2);
int jim_op1_isolate_on(void);
/* A domain from the arena: 0, or -1 (no room). `home_bytes`: its states; a home is a 4 KB page if they fit, else a
 * 1 MB page. `bulk_bytes`: inside a big home if both fit, else a page of its own, the smallest that holds it (4 KB,
 * 1 MB, 4 MB); *bulk_got what it got (at most 4 MB, less if no such page is free: the ABI allows it). Cleared. */
int jim_op1_isolate_open(jim_op1_domain *d, uint32_t home_bytes, uint32_t bulk_bytes, uint32_t *bulk_got);
void jim_op1_isolate_close(jim_op1_domain *d);
/* The context page of a call `d` makes now (the audio path's from a handler, else the main loop's): the core's exchange,
 * below the user stack. `d`'s windows are put in first (E236). */
void *jim_op1_isolate_exchange(const jim_op1_domain *d, uint32_t *bytes);
/* The draw window: the main loop's MB below its context page, writable by a JIM_OP1_DRAW call only. */
void *jim_op1_isolate_draw_window(uint32_t *bytes);
/* 1 if [p, p + bytes) is memory a supervisor read never harms: SDRAM below 64 MB, L1 data banks A and B, the
 * scratchpad. Never an MMR (a read may change one: a FIFO), the async banks, L1 code (a data read faults) or a hole. */
int jim_op1_readable(uint32_t p, uint32_t bytes);
/* 1 if [p, p + bytes) is inside the domain's windows or the context page of the call being made. */
int jim_op1_writable(const jim_op1_domain *d, uint32_t p, uint32_t bytes);
/* fn(args...) in user mode with the domain's windows (and, `flags` JIM_OP1_DRAW from the main loop, the draw window),
 * at most `budget` cycles; up to 6 arguments. From the main loop or an interrupt handler (the audio's). The result's
 * status as above. A main-loop call asked while one is open is REFUSED. */
uint32_t jim_op1_isolate_call(const jim_op1_domain *d, uint32_t fn, const uint32_t *args, uint32_t nargs,
                              uint32_t budget, uint32_t flags, jim_op1_ucall_result *out);

#endif
