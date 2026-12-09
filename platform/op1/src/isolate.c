/* Isolated calls (op1_isolate.h, ADR 0019, E220-E224): the arena, the windows, the vectors, a call and its gates. The
 * mechanism is isolate_entry.S. */
#include "jim/platform/op1_isolate.h"

#define MMR32(a) (*(volatile uint32_t *)(a))
#define DCPLB_ADDR(n) MMR32(0xFFE00100u + 4u * (n))
#define DCPLB_DATA(n) MMR32(0xFFE00200u + 4u * (n))
#define EVT6 MMR32(0xFFE02018u)  /* IVTMR, the core timer (PRM rev 2.2 p4-45; HRM rev 1.2 ch. 11) */
#define EVT14 MMR32(0xFFE02038u)
#define EVT15 MMR32(0xFFE0203Cu)
#define TCNTL MMR32(0xFFE03000u) /* HRM rev 1.2 pp. 11-5 to 11-7, A-35 */
#define TSCALE MMR32(0xFFE03008u)

/* DCPLB data bits (PRM rev 2.2 p6-63, Figure 6-24) */
#define CPLB_VALID 0x00000001u
#define CPLB_USER_RD 0x00000004u
#define CPLB_USER_WR 0x00000008u
#define CPLB_SUPV_WR 0x00000010u
#define CPLB_DIRTY 0x00000080u
#define CPLB_L1_CHBL 0x00001000u
#define CPLB_WT 0x00004000u
#define PAGE_1KB 0x00000000u
#define PAGE_4KB 0x00010000u
#define PAGE_1MB 0x00020000u
/* A module's windows: write-back (PRM rev 2.2 p6-40), as the core's own page (cache.c, E171). The cache is physically
 * tagged, so lines stay right across window switches; no DMA reaches the arena. E220: write-through cost good_gain's
 * 128 stores about 2000 cycles a call. */
#define WINDOW (CPLB_L1_CHBL | CPLB_DIRTY | CPLB_SUPV_WR | CPLB_USER_WR | CPLB_USER_RD | CPLB_VALID)

#define SMALL 4096u
#define SMALLS 256u /* the arena's first 1 MB, in 4 KB pages: 0 the audio path's context, 1 the main loop's, 2-255 homes */
#define FIRST_HOME 2u
#define MB (1u << 20)
#define BIGS 3u /* the arena's 1 MB pages 1-3 */

extern uint32_t jim_op1_dcplb_end, jim_op1_dcplb_arena;
/* crash_entry.S: the arena's 1 KB pages for the core's own accesses outside a window (supervisor writes only) */
uint32_t jim_op1_dcplb_arena_flags = PAGE_1KB | CPLB_L1_CHBL | CPLB_WT | CPLB_DIRTY | CPLB_SUPV_WR | CPLB_USER_RD |
                                     CPLB_VALID;
extern void *jim_op1_ucall_top;
uint32_t jim_op1_ucall(jim_op1_ucall_frame *f);
void jim_op1_tick(void);
void jim_op1_resume14(void);
void jim_op1_resume15(void);

static uint32_t arena;
static uint32_t small_used[SMALLS / 32u];
static uint8_t big_used[BIGS];
static const jim_op1_domain *current; /* whose windows entries 14-15 hold */
static uint32_t current_ctx;          /* the context page entry 13 holds (0: none) */

/* A call in progress, one a level: a level never makes two at once (an isolated module calls no other), so its frame
 * is static, off the caller's stack (the audio path's stack depth, docs/plans/audio-stack.md). The audio path's in L1
 * (every call), the main loop's in SDRAM. A main-loop call stays open across its services (jim_op1_isolate_resume). */
typedef struct level_t {
    jim_op1_ucall_frame f;
    const jim_op1_domain *d;
    uint32_t ctx, budget, spent, gates;
    volatile uint32_t busy; /* the main loop's read by the audio path's calls */
    uint32_t index, gate[10]; /* a service asked: the gate, its arguments */
} level_t;
static level_t audio_level;
static level_t main_level __attribute__((section(".sdram")));

int jim_op1_isolate_on(void)
{
    return arena != 0;
}

static uint32_t from_handler(void)
{
    return (MMR32(0xFFE02108u) & 0x7FC0u) != 0u; /* IPEND: a handler's level (IVG6-14) in service */
}

static uint32_t context_now(void)
{
    return arena + (from_handler() ? 0u : SMALL);
}

/* Entries 12-15 for `d` (or none) and the context page `ctx`: 12, the arena's supervisor page, dropped first since it
 * may lie in a window now. Written as the miss handler writes an entry (E156: invalid while its address changes).
 * Interrupts off meanwhile, so a call from the audio path never sees half a set. */
static void install(const jim_op1_domain *d, uint32_t ctx)
{
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    current = d;
    current_ctx = ctx;
    DCPLB_DATA(12) = 0;
    DCPLB_DATA(13) = 0;
    if (ctx) {
        DCPLB_ADDR(13) = ctx;
        DCPLB_DATA(13) = PAGE_4KB | WINDOW;
    }
    for (uint32_t k = 0; k < 2u; k++) {
        DCPLB_DATA(14u + k) = 0;
        if (d && d->data[k]) {
            DCPLB_ADDR(14u + k) = d->addr[k];
            DCPLB_DATA(14u + k) = d->data[k];
        }
    }
    __asm__ volatile("SSYNC; CSYNC; STI %0;" : : "d"(mask));
}

static void clear(uint32_t from, uint32_t bytes)
{
    for (uint32_t a = from; a < from + bytes; a += 4u) {
        *(volatile uint32_t *)a = 0;
    }
}

void jim_op1_isolate_init(uint32_t page)
{
    if (arena || (page & (4u * MB - 1u)) || page >= 0x04000000u) {
        return;
    }
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    for (uint32_t n = 12; n < 16u; n++) {
        DCPLB_DATA(n) = 0; /* the rotation filled them (cache.c): its pages come back on their next miss */
    }
    jim_op1_dcplb_end = 12u;
    jim_op1_dcplb_arena = page;
    TCNTL = 1u; /* TMPWR: powered, stopped (HRM p11-5: TMREN only once TMPWR is set) */
    TSCALE = 0u; /* a count a cycle */
    EVT6 = (uint32_t)jim_op1_tick;
    EVT14 = (uint32_t)jim_op1_resume14;
    EVT15 = (uint32_t)jim_op1_resume15; /* crt0.S's entry to main, used once at start */
    jim_op1_ucall_top = 0;
    audio_level.busy = main_level.busy = 0;
    arena = page;
    __asm__ volatile("SSYNC; CSYNC; STI %0;" : : "d"(mask));
    small_used[0] = 3u; /* the two context pages */
    clear(page, 2u * SMALL); /* through entry 12's pages (supervisor writes) */
}

static int take_big(void)
{
    for (uint32_t p = 0; p < BIGS; p++) {
        if (!big_used[p]) {
            big_used[p] = 1;
            return (int)p;
        }
    }
    return -1;
}

int jim_op1_isolate_open(jim_op1_domain *d, uint32_t home_bytes, uint32_t bulk_bytes, uint32_t *bulk_got)
{
    home_bytes = (home_bytes + 31u) & ~31u;
    bulk_bytes = (bulk_bytes + 31u) & ~31u;
    for (uint32_t k = 0; k < 2u; k++) {
        d->addr[k] = d->data[k] = 0;
    }
    d->home = d->home_bytes = d->bulk = d->bulk_bytes = 0;
    if (bulk_got) {
        *bulk_got = 0;
    }
    if (!arena || home_bytes > MB) {
        return -1;
    }
    if (home_bytes <= SMALL) {
        uint32_t slot = SMALLS;
        for (uint32_t i = FIRST_HOME; i < SMALLS && slot == SMALLS; i++) {
            slot = small_used[i / 32u] & (1u << (i % 32u)) ? SMALLS : i;
        }
        if (slot == SMALLS) {
            return -1;
        }
        small_used[slot / 32u] |= 1u << (slot % 32u);
        d->home = arena + slot * SMALL;
        d->home_bytes = SMALL;
        d->data[0] = PAGE_4KB | WINDOW;
    } else {
        const int p = take_big();
        if (p < 0) {
            return -1;
        }
        d->home = arena + (1u + (uint32_t)p) * MB;
        d->home_bytes = MB;
        d->data[0] = PAGE_1MB | WINDOW;
    }
    d->addr[0] = d->home;
    if (bulk_bytes && d->home_bytes == MB && home_bytes + bulk_bytes <= MB) {
        d->bulk = d->home + home_bytes; /* in the big home */
        d->bulk_bytes = bulk_bytes;
    } else if (bulk_bytes) {
        const int p = take_big(); /* none left: no bulk, as the ABI allows */
        if (p >= 0) {
            d->bulk = arena + (1u + (uint32_t)p) * MB;
            d->bulk_bytes = bulk_bytes < MB ? bulk_bytes : MB;
            d->addr[1] = d->bulk;
            d->data[1] = PAGE_1MB | WINDOW;
        }
    }
    if (bulk_got) {
        *bulk_got = d->bulk_bytes;
    }
    /* Cleared through its own windows (the core may write them: CPLB_SUPV_WR), then the windows as they were. */
    const jim_op1_domain *was = current;
    const uint32_t was_ctx = current_ctx;
    install(d, was_ctx);
    clear(d->home, d->home_bytes == MB ? home_bytes : SMALL);
    clear(d->bulk, d->bulk_bytes);
    install(was, was_ctx);
    return 0;
}

void jim_op1_isolate_close(jim_op1_domain *d)
{
    if (!arena || !d->addr[0]) {
        return;
    }
    if (current == d) {
        install(0, current_ctx);
    }
    for (uint32_t k = 0; k < 2u; k++) {
        if (!d->addr[k]) {
            continue;
        }
        const uint32_t off = d->addr[k] - arena;
        if (off < MB) {
            const uint32_t slot = off / SMALL;
            small_used[slot / 32u] &= ~(1u << (slot % 32u));
        } else {
            big_used[off / MB - 1u] = 0;
        }
    }
    d->addr[0] = d->addr[1] = 0;
    d->data[0] = d->data[1] = 0;
}

void *jim_op1_isolate_exchange(uint32_t *bytes)
{
    const int audio = from_handler() != 0;
    if (bytes) {
        *bytes = arena ? SMALL - (audio ? JIM_OP1_STACK_AUDIO : JIM_OP1_STACK_MAIN) : 0u;
    }
    return arena ? (void *)(arena + (audio ? 0u : SMALL)) : 0;
}

static int inside(uint32_t p, uint32_t bytes, uint32_t lo, uint32_t hi)
{
    return p >= lo && p <= hi && bytes <= hi - p;
}

int jim_op1_readable(uint32_t p, uint32_t bytes)
{
    return inside(p, bytes, 0x00000000u, 0x04000000u) ||  /* SDRAM, 64 MB (ADR 0009) */
           inside(p, bytes, 0xFF800000u, 0xFF808000u) ||  /* L1 data bank A and A2 */
           inside(p, bytes, 0xFF900000u, 0xFF908000u) ||  /* bank B and B2 */
           inside(p, bytes, 0xFFB00000u, 0xFFB01000u);    /* the scratchpad (HRM rev 1.2 Fig. 2-1's memory map) */
}

int jim_op1_writable(const jim_op1_domain *d, uint32_t p, uint32_t bytes)
{
    if (!arena) {
        return 0;
    }
    const uint32_t ctx = context_now();
    return (d && d->home && inside(p, bytes, d->home, d->home + d->home_bytes)) ||
           (d && d->bulk && inside(p, bytes, d->bulk, d->bulk + d->bulk_bytes)) ||
           inside(p, bytes, ctx, ctx + SMALL);
}

static uint32_t finish(level_t *l, uint32_t status, jim_op1_ucall_result *out)
{
    /* E222: the windows stay as they are after a call (the next call of the same module, the audio path's next
     * block, puts in none), unless the audio path preempted a main-loop call still open (running, or in a service):
     * its windows back. Outside a call the core reaches the arena through entry 12 whatever the windows hold. */
    if (l == &audio_level && main_level.busy && (current != main_level.d || current_ctx != main_level.ctx)) {
        install(main_level.d, main_level.ctx);
    }
    l->busy = 0;
    if (out) {
        out->status = status;
        out->ret = l->f.ret;
        out->cause = l->f.cause;
        out->pc = l->f.pc;
        out->addr = l->f.addr;
        out->dstatus = l->f.dstatus;
        out->elapsed = l->spent;
        out->gates = l->gates;
        out->levels = l->f.levels;
        out->context = l->ctx;
    }
    return status;
}

/* A service refused (an unknown gate, its arguments refused, or none may be asked now): the call ends there, a fault
 * at the gate (cause 0x0E, EXCPT 14's), or an overrun if its budget is spent. */
static uint32_t refuse(level_t *l, jim_op1_ucall_result *out)
{
    l->f.cause = JIM_OP1_GATE_EXCPT;
    l->f.pc = l->f.pcg;
    l->f.addr = l->f.r[3];
    return finish(l, l->spent >= l->budget ? JIM_OP1_UCALL_OVERRUN : JIM_OP1_UCALL_FAULT, out);
}

/* Runs the call on until it ends or asks a service (isolate_entry.S takes a gate only from a main-loop call). */
static uint32_t go(level_t *l, jim_op1_ucall_result *out)
{
    const uint32_t status = jim_op1_ucall(&l->f);
    l->spent += l->f.elapsed;
    if (status != JIM_OP1_UCALL_SERVICE) {
        return finish(l, status, out);
    }
    l->gates++;
    /* Its arguments: R0-R2, then seven from the module's stack, which must be in this call's context page. */
    const uint32_t stack = l->f.uspg + 12u;
    if (!inside(stack, 28u, l->ctx, l->ctx + SMALL) || l->spent >= l->budget) {
        return refuse(l, out);
    }
    l->index = l->f.r[3];
    for (uint32_t i = 0; i < 3u; i++) {
        l->gate[i] = l->f.r[i];
    }
    for (uint32_t i = 0; i < 7u; i++) {
        l->gate[3u + i] = ((const uint32_t *)stack)[i];
    }
    if (out) {
        out->status = JIM_OP1_UCALL_SERVICE;
        out->elapsed = l->spent;
        out->gates = l->gates;
    }
    return JIM_OP1_UCALL_SERVICE; /* the windows stay: the service reads the module's memory through them */
}

uint32_t jim_op1_isolate_call(const jim_op1_domain *d, uint32_t fn, const uint32_t *args, uint32_t nargs,
                              uint32_t budget, jim_op1_ucall_result *out)
{
    const uint32_t ctx = context_now();
    level_t *l = ctx == arena ? &audio_level : &main_level;
    if (l->busy) { /* the main loop's, asked again from inside a service */
        if (out) {
            out->status = JIM_OP1_UCALL_REFUSED;
            out->elapsed = out->gates = out->levels = out->context = 0;
        }
        return JIM_OP1_UCALL_REFUSED;
    }
    l->f.fn = fn;
    for (uint32_t i = 0; i < 6u; i++) {
        l->f.args[i] = i < nargs ? args[i] : 0u;
    }
    l->f.usp = ctx + SMALL - 24u; /* 12 bytes for the callee, 3 arguments */
    l->budget = l->f.budget = budget ? budget : 1u;
    l->f.resume = 0;
    l->d = d;
    l->ctx = ctx;
    l->spent = l->gates = 0;
    __asm__ volatile("" : : : "memory"); /* its domain set before the audio path can see it open */
    l->busy = 1;
    if (current != d || current_ctx != ctx) {
        install(d, ctx);
    }
    return go(l, out);
}

const uint32_t *jim_op1_isolate_service(uint32_t *index)
{
    *index = main_level.index;
    return main_level.gate;
}

uint32_t jim_op1_isolate_resume(uint32_t ret, int ok, jim_op1_ucall_result *out)
{
    level_t *l = &main_level;
    if (!l->busy || l->f.status != JIM_OP1_UCALL_SERVICE) {
        if (out) {
            out->status = JIM_OP1_UCALL_REFUSED;
            out->elapsed = out->gates = out->levels = out->context = 0;
        }
        return JIM_OP1_UCALL_REFUSED;
    }
    if (!ok) {
        return refuse(l, out);
    }
    l->f.fn = l->f.pcg;
    l->f.args[0] = ret;
    l->f.budget = l->budget - l->spent;
    l->f.resume = 1;
    return go(l, out);
}
