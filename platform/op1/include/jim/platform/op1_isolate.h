/*
 * Isolated calls on the unit (ADR 0019, SAFETY.md S10, E220): a loaded module's callback run in the processor's user
 * mode, where no MMR and no protected instruction is reachable (PRM rev 2.2 pp. 3-3, 3-4), with data CPLBs that let it
 * write only its own memory (its domain's windows), under a budget kept by the core timer. A fault or an overrun ends
 * the call, never the OS. The mechanism: isolate_entry.S; the CPLBs and the arena: isolate.c.
 */
#ifndef JIM_PLATFORM_OP1_ISOLATE_H
#define JIM_PLATFORM_OP1_ISOLATE_H

#include <stdint.h>

/* An isolated module's memory: one 4 KB window (its state, the exchange area for what its callbacks hand back, a user
 * stack for calls from the main loop and one for calls from the audio path) and up to two 1 MB windows of bulk, all in
 * the module arena. The platform's; the core keeps it whole and never reads inside. */
typedef struct jim_op1_domain {
    uint32_t addr[3], data[3]; /* the DCPLB windows (entries 13-15) */
    uint32_t state, exchange, bulk; /* addresses */
    uint32_t state_bytes, exchange_bytes, bulk_bytes;
    uint32_t stack_main, stack_audio; /* the user stacks' tops */
} jim_op1_domain;

enum {
    JIM_OP1_UCALL_RETURNED = 1,
    JIM_OP1_UCALL_FAULT = 2,   /* an exception in user mode: `cause` the EXCAUSE, `pc` RETX, `addr` the data address */
    JIM_OP1_UCALL_OVERRUN = 3, /* the budget spent: `pc` where it was */
    JIM_OP1_UCALL_REFUSED = 4, /* called from a level the mechanism doesn't leave (an exception's, two handlers') */
};

/* The frame isolate_entry.S works in (its offsets are written there). */
typedef struct jim_op1_ucall_frame {
    uint32_t fn, args[6], usp, budget, status, ret, cause, pc, addr, elapsed;
    uint32_t levels, imask, reti, ksp, outer, cycles0, outer_left, dstatus;
} jim_op1_ucall_frame;

typedef struct jim_op1_ucall_result {
    uint32_t status, ret, cause, pc, addr, dstatus, elapsed;
} jim_op1_ucall_result;

/* Isolation on: `arena` a 4 MB page of SDRAM (4 MB aligned) that nothing else uses, below 64 MB. The miss handler's
 * rotation then ends at entry 12; 12 is the arena's own entry for the core's accesses, 13-15 a call's windows; the
 * vectors EVT6 (the budget), EVT14 and EVT15 (the way back) are set. From the main loop, once. */
void jim_op1_isolate_init(uint32_t arena);
int jim_op1_isolate_on(void);
/* A domain from the arena: 0, or -1 (no room; too big: state + exchange + 2 KB of stacks over 4 KB, bulk over 2 MB). */
int jim_op1_isolate_open(jim_op1_domain *d, uint32_t state_bytes, uint32_t exchange_bytes, uint32_t bulk_bytes);
void jim_op1_isolate_close(jim_op1_domain *d);
/* fn(args...) in user mode with the domain's windows, at most `budget` cycles; up to 6 arguments. The result's status
 * as above. From the main loop or an interrupt handler (the audio's). */
uint32_t jim_op1_isolate_call(const jim_op1_domain *d, uint32_t fn, const uint32_t *args, uint32_t nargs,
                              uint32_t budget, jim_op1_ucall_result *out);

#endif
