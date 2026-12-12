/*
 * Isolated calls on the unit (ADR 0019, SAFETY.md S10, E220-E224): a module's callback run in the processor's user
 * mode, where no MMR and no protected instruction is reachable (PRM rev 2.2 pp. 3-3, 3-4), with data CPLBs that let it
 * write only its own memory (its domain's windows and the context page of the call), under a budget kept by the core
 * timer. A fault or an overrun ends the call, never the OS. The mechanism: isolate_entry.S; the CPLBs and the arena:
 * isolate.c.
 *
 * The arena (E235: two 4 MB pages, each 4 MB aligned; os_main.c: SDRAM's last 4 MB, 0x03C00000, and 0x01C00000, the
 * bulk's last 4 MB; docs/memory.md):
 *   the first's MB 0 in 4 KB pages: page 1 the audio path's context, pages 2-254 modules' small pages, pages 0 and
 *   255 guards (E331: never anyone's, so a stack run past its end below either context faults);
 *   its MB 1: the main loop's context (its stack, then its exchange: E331), then the draw window (E234);
 *   its MB 2-3 and the second's MB 0-3: 1 MB pages; or the second page whole, one 4 MB page.
 * A module's memory (E252) is pages of the arena, each one data CPLB's size (PRM rev 2.2 p6-54, "Memory Pages": 1 KB,
 * 4 KB, 1 MB or 4 MB, aligned to its size), taken when a state or a bulk needs one and given back when nothing of it is
 * in use: a module that is loaded but placed nowhere holds none.
 * A call's windows, DCPLB entries 11-15 (p6-63; entries never overlap, EXCAUSE 0x27):
 *   11 the context of the call: the audio path's, a 4 KB page (its user stack at the bottom, the core's exchange above
 *      it); the main loop's, the whole MB 1 (its stack at the bottom, the exchange, the draw window: E331), user-writable
 *      while one of the main loop's calls is made. A stack run past its bottom reaches a guard page, its fault;
 *   12-15 four of the module's pages: the four its calls last touched (E379: two until then, and a module with a
 *      state and a bulk of three or four small pages took a miss at almost every access). A call that touches another
 *      of its pages takes a miss (crash_entry.S), which puts that page in, in turn; a page that isn't its own is its
 *      fault.
 * Entry 10 is the core's own view of the arena (1 KB pages the miss handler maps, crash_entry.S).
 * Lent memory (E286): the core's own big memory a module holds for its role (the multitrack's tracks, the album's
 * ring) is outside the arena, in the rotation's 4 MB pages (entries 2-9: user-readable, never user-writable). The
 * whole 4 MB pages inside it are lent to the module's domain: while a call of that domain is the one being made the
 * rotation's entries for those pages carry CPLB_USER_WR (p6-63), and no other time. A user-mode write to any other
 * page of the rotation is a protection violation (EXCAUSE 0x23, Table 4-13 p4-43), the module's fault as before.
 */
#ifndef JIM_PLATFORM_OP1_ISOLATE_H
#define JIM_PLATFORM_OP1_ISOLATE_H

#include <stdint.h>

#define JIM_OP1_ARENA_BYTES (4u << 20) /* each of its two pages */
#define JIM_OP1_CONTEXT_BYTES 4096u /* the audio path's context page */
/* E331 (the owner's decision 1, 2026-12-10): an isolated call's user stack is its only stack limit, as large as the
 * pages allow, at the bottom of its context with a guard page below it. The audio path's: the 4 KB page's share
 * beyond the exchange the multitrack needs (its eight tracks in two calls a block); the main loop's: 256 KB of MB 1. */
#define JIM_OP1_STACK_AUDIO 1248u          /* jim/modfile.h's JIM_MODFILE_STACK_ISOLATED_AUDIO (isolate_ops.c asserts it) */
#define JIM_OP1_STACK_MAIN (256u * 1024u) /* JIM_MODFILE_STACK_ISOLATED_MAIN */
#define JIM_OP1_CALL_FRAME 24u            /* JIM_MODFILE_CALL_FRAME: at a stack's top, the call's own */
#define JIM_OP1_EXCHANGE_MAIN 4096u /* the main loop's exchange, above its stack */

/* An isolated module's memory: the platform's; the core keeps it whole and never reads inside. crash_entry.S reads it
 * (offsets written there), so it lives where a read never misses: the core's write-back page (.sdram) or L1. */
#define JIM_OP1_PAGES 6u /* pages a module may hold at once */
#define JIM_OP1_WINDOWS 4u /* of them (a run's small pages each count), in the data CPLBs at once: E379 */
typedef struct jim_op1_page {
    uint32_t start, end; /* [start, end): 0, 0 when free */
    uint32_t mask;       /* an address in it & mask: its page's (a run of small pages: the 4 KB page's) */
    uint32_t data;       /* its DCPLB descriptor */
} jim_op1_page;
typedef struct jim_op1_domain {
    uint32_t addr[JIM_OP1_WINDOWS], data[JIM_OP1_WINDOWS]; /* entries 12-15 as its calls last left them (data 0: none) */
    uint32_t next;             /* which of them the next miss replaces */
    jim_op1_page page[JIM_OP1_PAGES];
    uint32_t lent_lo, lent_hi; /* E286: [lo, hi), whole 4 MB pages of the core's memory lent to it (0, 0: none) */
} jim_op1_domain;

enum {
    JIM_OP1_UCALL_RETURNED = 1,
    JIM_OP1_UCALL_FAULT = 2,   /* an exception in user mode: `cause` the EXCAUSE, `pc` RETX, `addr` the data address */
    JIM_OP1_UCALL_OVERRUN = 3, /* the budget spent: `pc` where it was */
    JIM_OP1_UCALL_REFUSED = 4, /* called from a level the mechanism doesn't leave (an exception's, two handlers') */
};
/* E251: a fault's `cause` when it was a hardware error (IVHW) and not an exception: this + HWERRCAUSE (0x03, an access
 * to memory that isn't there: PRM rev 2.2 Table 4-11); `pc` is then only near the instruction (p4-72). */
#define JIM_OP1_CAUSE_HWERR 0x200u
#define JIM_OP1_DRAW 1u /* a call's flag (the main loop's): a drawing call. E331: every main-loop call has the window */

/* The frame isolate_entry.S works in (its offsets are written there). */
typedef struct jim_op1_ucall_frame {
    uint32_t fn, args[6], usp, budget, status, ret, cause, pc, addr, elapsed;      /* 0-56 */
    uint32_t levels, imask, reti, ksp, outer, cycles0, outer_left, dstatus;        /* 60-88 */
    uint32_t resume;                                                               /* 92: unused (E234) */
    uint32_t spare[16];                                                            /* 96-156 */
    uint32_t usp_was; /* 160: USP at the call: a call it preempted had its stack there (E222) */
} jim_op1_ucall_frame;

typedef struct jim_op1_ucall_result {
    uint32_t status, ret, elapsed, gates;
    /* set only when the status isn't RETURNED (E253): */
    uint32_t cause, pc, addr, dstatus;
    uint32_t levels, context; /* IPEND at the call; the context page it ran with */
} jim_op1_ucall_result;

/* Isolation on: `arena` and `arena2` (0: none), each 4 MB of SDRAM (4 MB aligned) nothing else uses, below 64 MB. The
 * miss handler's rotation then ends at entry 10 and never maps either; the vectors EVT6 (the budget), EVT14 and EVT15
 * (the way back) are set. From the main loop, once. */
void jim_op1_isolate_init(uint32_t arena, uint32_t arena2);
int jim_op1_isolate_on(void);
/* A domain with no memory yet. */
void jim_op1_isolate_open(jim_op1_domain *d);
/* Every page of it given back. */
void jim_op1_isolate_close(jim_op1_domain *d);
/* A page for `bytes` of it: the smallest that holds them (4 KB, 1 MB, or the second arena page's 4 MB whole), or, none
 * such free, a smaller one. Its address and *got its bytes; 0 if the domain has JIM_OP1_PAGES already or nothing is
 * free. Not cleared. Main loop only. */
uint32_t jim_op1_isolate_take(jim_op1_domain *d, uint32_t bytes, uint32_t flags, uint32_t *got);
#define JIM_OP1_TAKE_RUN 1u /* E254: up to 16 small pages in a row will do for `bytes` over 4 KB (a module's static
                             * data: one of them in a window at a time, as it is touched) */
/* A page from jim_op1_isolate_take given back. Main loop only. */
void jim_op1_isolate_give(jim_op1_domain *d, uint32_t page);
/* [p, p + bytes) inside one of its pages zeroed, through the page's own window. Main loop only. */
void jim_op1_isolate_wipe(jim_op1_domain *d, uint32_t p, uint32_t bytes);
/* E286: the whole 4 MB pages inside the core's [base, base + bytes) lent to the domain, writable by its calls only:
 * the first's address and *got their bytes, or 0 (no whole page inside, or one that holds anything of the core's or
 * the arena). One piece a domain. base 0: taken back. Main loop only. */
uint32_t jim_op1_isolate_lend(jim_op1_domain *d, uint32_t base, uint32_t bytes, uint32_t *got);
/* The exchange of a call `d` makes now (the audio path's from a handler, else the main loop's): in its context, above
 * the user stack. `d`'s windows are put in first (E236). */
void *jim_op1_isolate_exchange(jim_op1_domain *d, uint32_t *bytes);
/* The draw window: the rest of the main loop's MB above its stack and exchange, scratch the core sets up for each
 * drawing call (E234) and checks after it; writable by the main loop's calls (E331: the stack's MB). */
void *jim_op1_isolate_draw_window(uint32_t *bytes);
/* 1 if [p, p + bytes) is memory a supervisor read never harms: SDRAM below 64 MB, L1 data banks A and B, the
 * scratchpad. Never an MMR (a read may change one: a FIFO), the async banks, L1 code (a data read faults) or a hole. */
int jim_op1_readable(uint32_t p, uint32_t bytes);
/* 1 if [p, p + bytes) is inside one of the domain's pages, what it is lent, or the stack and exchange of the call being
 * made. */
int jim_op1_writable(const jim_op1_domain *d, uint32_t p, uint32_t bytes);
/* fn(args...) in user mode with the domain's windows and its context (from the main loop, the draw window with it),
 * at most `budget` cycles; up to 6 arguments. From the main loop or an interrupt handler (the audio's). The result's
 * status as above. A main-loop call asked while one is open is REFUSED. */
uint32_t jim_op1_isolate_call(jim_op1_domain *d, uint32_t fn, const uint32_t *args, uint32_t nargs,
                              uint32_t budget, uint32_t flags, jim_op1_ucall_result *out);

#endif
