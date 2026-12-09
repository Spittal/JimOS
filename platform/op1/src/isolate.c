/* Isolated calls (op1_isolate.h, ADR 0019, E220): the arena, the windows, the vectors. The mechanism is
 * isolate_entry.S. */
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
#define SMALLS 256u /* the arena's first 1 MB, in 4 KB windows */
#define STACK 1024u
#define MB (1u << 20)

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
static uint8_t bulk_used[3]; /* the arena's 1 MB pages 1-3 */
static const jim_op1_domain *current; /* whose windows entries 13-15 hold */

int jim_op1_isolate_on(void)
{
    return arena != 0;
}

/* Entries 12-15 for `d` (or none): 12, the arena's supervisor page, dropped first since it may lie in a window now.
 * Written as the miss handler writes an entry (E156: invalid while its address changes). Interrupts off meanwhile, so
 * a call from the audio path never sees half a set. */
static void install(const jim_op1_domain *d)
{
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    current = d;
    DCPLB_DATA(12) = 0;
    for (uint32_t k = 0; k < 3u; k++) {
        DCPLB_DATA(13u + k) = 0;
        if (d && d->data[k]) {
            DCPLB_ADDR(13u + k) = d->addr[k];
            DCPLB_DATA(13u + k) = d->data[k];
        }
    }
    __asm__ volatile("SSYNC; CSYNC; STI %0;" : : "d"(mask));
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
    arena = page;
    __asm__ volatile("SSYNC; CSYNC; STI %0;" : : "d"(mask));
}

int jim_op1_isolate_open(jim_op1_domain *d, uint32_t state_bytes, uint32_t exchange_bytes, uint32_t bulk_bytes)
{
    state_bytes = (state_bytes + 31u) & ~31u;
    exchange_bytes = (exchange_bytes + 31u) & ~31u;
    if (!arena || state_bytes + exchange_bytes > SMALL - 2u * STACK || bulk_bytes > 2u * MB) {
        return -1;
    }
    uint32_t slot = SMALLS;
    for (uint32_t i = 0; i < SMALLS; i++) {
        if (!(small_used[i / 32u] & (1u << (i % 32u)))) {
            slot = i;
            break;
        }
    }
    const uint32_t pages = (bulk_bytes + MB - 1u) / MB;
    uint32_t first = 3;
    for (uint32_t p = 0; p + pages <= 3u && pages; p++) {
        if (!bulk_used[p] && (pages < 2u || !bulk_used[p + 1u])) {
            first = p;
            break;
        }
    }
    if (slot == SMALLS || (pages && first == 3u)) {
        return -1;
    }
    small_used[slot / 32u] |= 1u << (slot % 32u);
    for (uint32_t p = 0; p < pages; p++) {
        bulk_used[first + p] = 1;
    }
    const uint32_t base = arena + slot * SMALL;
    for (uint32_t k = 0; k < 3u; k++) {
        d->addr[k] = d->data[k] = 0;
    }
    d->addr[0] = base;
    d->data[0] = PAGE_4KB | WINDOW;
    d->state = base;
    d->state_bytes = state_bytes;
    d->exchange = base + state_bytes;
    d->exchange_bytes = exchange_bytes;
    d->stack_main = base + SMALL - STACK;
    d->stack_audio = base + SMALL;
    d->bulk = pages ? arena + (1u + first) * MB : 0u;
    d->bulk_bytes = pages ? bulk_bytes : 0u;
    for (uint32_t p = 0; p < pages; p++) {
        d->addr[1u + p] = d->bulk + p * MB;
        d->data[1u + p] = PAGE_1MB | WINDOW;
    }
    /* Cleared through its own windows (the core may write them: CPLB_SUPV_WR), then the windows as they were. */
    const jim_op1_domain *was = current;
    install(d);
    for (uint32_t a = base; a < base + SMALL; a += 4u) {
        *(volatile uint32_t *)a = 0;
    }
    for (uint32_t a = d->bulk; a < d->bulk + pages * MB; a += 4u) {
        *(volatile uint32_t *)a = 0;
    }
    install(was);
    return 0;
}

void jim_op1_isolate_close(jim_op1_domain *d)
{
    if (!arena || !d->addr[0]) {
        return;
    }
    if (current == d) {
        install(0);
    }
    const uint32_t slot = (d->addr[0] - arena) / SMALL;
    small_used[slot / 32u] &= ~(1u << (slot % 32u));
    for (uint32_t k = 1; k < 3u; k++) {
        if (d->addr[k]) {
            bulk_used[(d->addr[k] - arena) / MB - 1u] = 0;
        }
    }
    d->addr[0] = 0;
}

static uint32_t from_handler(void)
{
    return (MMR32(0xFFE02108u) & 0x7FC0u) != 0u; /* IPEND: a handler's level (IVG6-14) in service */
}

uint32_t jim_op1_isolate_call(const jim_op1_domain *d, uint32_t fn, const uint32_t *args, uint32_t nargs,
                              uint32_t budget, jim_op1_ucall_result *out)
{
    jim_op1_ucall_frame f;
    f.fn = fn;
    for (uint32_t i = 0; i < 6u; i++) {
        f.args[i] = i < nargs ? args[i] : 0u;
    }
    f.usp = (from_handler() ? d->stack_audio : d->stack_main) - 24u; /* 12 bytes for the callee, 3 arguments */
    f.budget = budget ? budget : 1u;
    const jim_op1_domain *was = current;
    if (was != d) {
        install(d);
    }
    const uint32_t status = jim_op1_ucall(&f);
    if (was && was != d) {
        install(was); /* an outer call's (a module's draw the audio preempted) */
    }
    if (out) {
        out->status = status;
        out->ret = f.ret;
        out->cause = f.cause;
        out->pc = f.pc;
        out->addr = f.addr;
        out->dstatus = f.dstatus;
        out->elapsed = f.elapsed;
    }
    return status;
}
