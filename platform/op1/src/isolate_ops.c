/* The core's isolation ops on the unit (jim/isolate.h over op1_isolate.h, ADR 0019): isolation on at start, every
 * module file without privileges run through it. */
#include "jim/isolate.h"
#include "jim/modfile.h"
#include "jim/os.h"
#include "jim/platform/op1_isolate.h"

void jim_op1_isolation_start(void);

/* E331: the stacks the platform gives are the ones mkjmod and the loader measure an isolated module against. */
_Static_assert(JIM_OP1_STACK_AUDIO == JIM_MODFILE_STACK_ISOLATED_AUDIO &&
                   JIM_OP1_STACK_MAIN == JIM_MODFILE_STACK_ISOLATED_MAIN && JIM_OP1_CALL_FRAME == JIM_MODFILE_CALL_FRAME,
               "op1_isolate.h's stacks are jim/modfile.h's");

/* The arena: SDRAM's last 4 MB (op1.ld's .slow ends below it) and, E235, the 4 MB below the core's write-back page
 * (bulk.h's bulk ends below it; docs/memory.md). */
#define ARENA 0x03C00000u
#define ARENA2 0x01C00000u

/* In SDRAM (L1 bank A is full), set at start: the core's write-back page, which crash_entry.S's miss handler may
 * read (entry 1, locked: E252). */
static jim_op1_domain domains[JIM_ISOLATED_MAX] __attribute__((section(".sdram")));
static uint8_t used[JIM_ISOLATED_MAX] __attribute__((section(".sdram")));

static uint32_t call(void *domain, const void *fn, const uint32_t *args, uint32_t nargs, uint32_t budget,
                     uint32_t flags, jim_isolate_end *end)
{
    jim_op1_ucall_result r;
    const uint32_t s = jim_op1_isolate_call((jim_op1_domain *)domain, (uint32_t)fn, args, nargs, budget,
                                            flags & JIM_ISOLATE_DRAW ? JIM_OP1_DRAW : 0u, &r);
    end->status = s;
    end->ret = r.ret;
    end->elapsed = r.elapsed;
    end->gates = 0;
    if (s != JIM_OP1_UCALL_RETURNED) { /* E253: the rest is set, and read, only for a call that ended otherwise */
        end->cause = r.cause;
        end->pc = r.pc;
        end->addr = r.addr;
        end->levels = r.levels;
        end->context = r.context;
    }
    return s;
}

static void *open_domain(void)
{
    for (unsigned i = 0; i < JIM_ISOLATED_MAX; i++) {
        if (!used[i]) {
            used[i] = 1;
            jim_op1_isolate_open(&domains[i]);
            return &domains[i];
        }
    }
    return 0;
}

static void close_domain(void *domain)
{
    jim_op1_domain *d = domain;
    jim_op1_isolate_close(d);
    used[d - domains] = 0;
}

static void *take(void *domain, uint32_t bytes, uint32_t flags, uint32_t *got)
{
    return (void *)jim_op1_isolate_take(domain, bytes, flags & JIM_ISOLATE_TAKE_RUN ? JIM_OP1_TAKE_RUN : 0u, got);
}

static void give(void *domain, void *page)
{
    jim_op1_isolate_give(domain, (uint32_t)page);
}

static void wipe(void *domain, void *p, uint32_t bytes)
{
    jim_op1_isolate_wipe(domain, (uint32_t)p, bytes);
}

static void *exchange(void *domain, uint32_t *bytes, int *audio)
{
    uint32_t n = 0;
    void *x = jim_op1_isolate_exchange((jim_op1_domain *)domain, &n);
    *bytes = n;
    *audio = n == JIM_OP1_CONTEXT_BYTES - JIM_OP1_STACK_AUDIO;
    return x;
}

static int readable(const void *p, uint32_t bytes)
{
    return jim_op1_readable((uint32_t)p, bytes);
}

/* E286: the core's memory lent to a domain: the whole 4 MB pages inside it. */
static void *lend(void *domain, void *base, uint32_t bytes, uint32_t *got)
{
    return (void *)jim_op1_isolate_lend(domain, (uint32_t)base, bytes, got);
}

static const jim_isolation_ops ops = { call, open_domain, close_domain, take, give, wipe, exchange, readable,
                                       jim_op1_isolate_draw_window, lend };

void jim_op1_isolation_start(void)
{
    uint8_t *u = used;
    __asm__("" : "+r"(u)); /* GCC 14 takes the loop for a write past the array (-Wstringop-overflow) */
    for (unsigned i = 0; i < JIM_ISOLATED_MAX; i++) {
        u[i] = 0;
    }
    jim_op1_isolate_init(ARENA, ARENA2);
    if (!jim_op1_isolate_on()) {
        return;
    }
    jim_os_isolation(&ops);
}
