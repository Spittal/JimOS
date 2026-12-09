/* The core's isolation ops on the unit (jim/isolate.h over op1_isolate.h, ADR 0019): isolation on at start, every
 * module file without privileges run through it. */
#include "jim/isolate.h"
#include "jim/modfile.h"
#include "jim/os.h"
#include "jim/platform/op1_isolate.h"

void jim_op1_isolation_start(void);

/* The arena: SDRAM's last 4 MB (op1.ld's .slow ends below it; docs/memory.md). */
#define ARENA 0x03C00000u

/* In SDRAM (L1 bank A is full), not loaded or zeroed: set at start. */
static jim_op1_domain domains[JIM_ISOLATED_MAX] __attribute__((section(".sdram")));
static uint8_t used[JIM_ISOLATED_MAX] __attribute__((section(".sdram")));

static uint32_t call(void *domain, const void *fn, const uint32_t *args, uint32_t nargs, uint32_t budget,
                     jim_isolate_end *end)
{
    jim_op1_ucall_result r;
    const uint32_t s = jim_op1_isolate_call((const jim_op1_domain *)domain, (uint32_t)fn, args, nargs, budget, &r);
    end->status = s;
    end->ret = r.ret;
    end->cause = r.cause;
    end->pc = r.pc;
    end->addr = r.addr;
    end->elapsed = r.elapsed;
    end->gates = r.gates;
    end->levels = r.levels;
    end->context = r.context;
    return s;
}

static uint32_t resume(uint32_t ret, int ok, jim_isolate_end *end)
{
    jim_op1_ucall_result r;
    const uint32_t s = jim_op1_isolate_resume(ret, ok, &r);
    end->status = s;
    end->ret = r.ret;
    end->cause = r.cause;
    end->pc = r.pc;
    end->addr = r.addr;
    end->elapsed = r.elapsed;
    end->gates = r.gates;
    end->levels = r.levels;
    end->context = r.context;
    return s;
}

static void *open_domain(uint32_t home_bytes, uint32_t bulk_bytes, void **home, uint32_t *home_got, void **bulk,
                         uint32_t *bulk_got)
{
    for (unsigned i = 0; i < JIM_ISOLATED_MAX; i++) {
        if (used[i]) {
            continue;
        }
        jim_op1_domain *d = &domains[i];
        if (jim_op1_isolate_open(d, home_bytes, bulk_bytes, bulk_got) != 0) {
            return 0;
        }
        used[i] = 1;
        *home = (void *)d->home;
        *home_got = d->home_bytes;
        *bulk = d->bulk ? (void *)d->bulk : 0;
        return d;
    }
    return 0;
}

static void close_domain(void *domain)
{
    jim_op1_domain *d = domain;
    jim_op1_isolate_close(d);
    used[d - domains] = 0;
}

static void *exchange(uint32_t *bytes, int *audio)
{
    uint32_t n = 0;
    void *x = jim_op1_isolate_exchange(&n);
    *bytes = n;
    *audio = n == JIM_OP1_CONTEXT_BYTES - JIM_OP1_STACK_AUDIO;
    return x;
}

static int readable(const void *p, uint32_t bytes)
{
    return jim_op1_readable((uint32_t)p, bytes);
}

static const jim_isolation_ops ops = { call, open_domain, close_domain, exchange, readable,
                                       jim_op1_isolate_service, resume };

void jim_op1_isolation_start(void)
{
    for (unsigned i = 0; i < JIM_ISOLATED_MAX; i++) {
        used[i] = 0;
    }
    jim_op1_isolate_init(ARENA);
    if (!jim_op1_isolate_on()) {
        return;
    }
    jim_os_isolation(&ops);
    jim_os_module_isolation(jim_exports_isolated, jim_export_isolated_count);
}
