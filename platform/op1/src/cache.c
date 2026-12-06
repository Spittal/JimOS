/* The instruction cache (op1_cache.h, E95). */
#include "jim/platform/op1_cache.h"

#define IMEM_CONTROL (*(volatile uint32_t *)0xFFE01004u)
#define DMEM_CONTROL (*(volatile uint32_t *)0xFFE00004u) /* PRM rev 2.2 p6-29 */
#define DCPLB_ADDR(n) (*(volatile uint32_t *)(0xFFE00100u + 4u * (n)))
#define DCPLB_DATA(n) (*(volatile uint32_t *)(0xFFE00200u + 4u * (n)))
#define ICPLB_ADDR(n) (*(volatile uint32_t *)(0xFFE01100u + 4u * (n)))
#define ICPLB_DATA(n) (*(volatile uint32_t *)(0xFFE01200u + 4u * (n)))
#define ICPLBS 16u

#define IMEM_RESET 0x00000001u /* as every boot finds it (E88: "l1: imem 00000001") */
#define ENICPLB 0x00000002u
#define IMC 0x00000004u /* the upper 16 KB a cache */

/* CPLB data bits, as TE-BOOT writes them (E88's trace) */
#define CPLB_VALID 0x00000001u
#define CPLB_LOCK 0x00000002u
#define CPLB_USER_RD 0x00000004u
#define CPLB_L1_CHBL 0x00001000u /* cacheable */
#define PAGE_1MB 0x00020000u
#define PAGE_4MB 0x00030000u
/* E156: data CPLB bits (PRM rev 2.2 p6-63, Figure 6-24) */
#define CPLB_USER_WR 0x00000008u
#define CPLB_SUPV_WR 0x00000010u
#define CPLB_DIRTY 0x00000080u /* set: a store to the page is never a protection exception */
#define CPLB_WT 0x00004000u    /* write-through */
#define DMEM_RESET 0x00001001u /* as every boot finds it ("l1: dmem 00001001") */
#define DMEM_CACHE 0x0000101Bu /* the stock application's (E11): ENDCPLB, DMC 10 (bank A's upper 16 KB a cache) */
#define DMC_MASK 0x0000000Cu
#define LINE 32u
#define CACHE_BYTES 16384u

/* The code in SDRAM (op1.ld): one 4 MB page from 0, cacheable. */
extern const char __text_sdram_start[], __text_sdram_end[];

/* TE-BOOT's own map (its menu path, E88's op1emu trace), entry for entry: L1 code, the async memory banks, and every
 * 4 MB of SDRAM to 0x02FFFFFF, cacheable: the configuration TE's own code runs with. (E95 tried a narrower one, L1
 * and .text_sdram's page only; the map turned out not to matter to the hang path's trouble.) */
static const uint32_t map_addr[ICPLBS] = {
    0xFFA00000u, 0x20200000u, 0x20100000u, 0x20000000u, 0x00000000u, 0x00400000u, 0x00800000u, 0x00C00000u,
    0x01000000u, 0x01400000u, 0x01800000u, 0x01C00000u, 0x02000000u, 0x02400000u, 0x02800000u, 0x02C00000u,
};
static const uint32_t map_data[ICPLBS] = {
    PAGE_1MB | CPLB_LOCK | CPLB_VALID,                                   /* 0x20003 */
    PAGE_1MB | CPLB_USER_RD | CPLB_VALID,                                /* 0x20005 */
    PAGE_1MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID,                 /* 0x21005 */
    PAGE_1MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID,                 /* 0x21005 */
    PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID, PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID,
    PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID, PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID,
    PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID, PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID,
    PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID, PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID,
    PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID, PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID,
    PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID, PAGE_4MB | CPLB_L1_CHBL | CPLB_USER_RD | CPLB_VALID,
};

void jim_op1_cache_on(void)
{
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    IMEM_CONTROL = IMEM_RESET; /* off while the map changes */
    __asm__ volatile("SSYNC; CSYNC;");
    for (uint32_t n = 0; n < ICPLBS; n++) {
        ICPLB_DATA(n) = 0; /* as TE-BOOT: every entry invalid first */
    }
    for (uint32_t n = 0; n < ICPLBS; n++) {
        ICPLB_ADDR(n) = map_addr[n];
        ICPLB_DATA(n) = map_data[n];
    }
    __asm__ volatile("SSYNC; CSYNC;");
    IMEM_CONTROL = IMEM_RESET | ENICPLB | IMC; /* 0x7, the stock application's value (E11); IMC 0 -> 1 invalidates */
    __asm__ volatile("SSYNC; CSYNC; STI %0;" : : "d"(mask));
}

void jim_op1_cache_off(void)
{
    IMEM_CONTROL = IMEM_RESET;
    __asm__ volatile("SSYNC; CSYNC;");
    DMEM_CONTROL = DMEM_RESET; /* E156: write-through, so nothing to flush; DMC 00 invalidates every line */
    __asm__ volatile("SSYNC; CSYNC;");
}

/* E156: the data CPLBs. Entry 0, L1 data (banks A and B; the scratchpad and the MMRs have default descriptors, PRM
 * p6-53), never replaced; entries 1-15, SDRAM's 4 MB pages but 0x02800000 (the RAM run's staging: crash_entry.S
 * loads it when touched, replacing one). Shared with crash_entry.S's miss handler. */
#define DATA_SDRAM (PAGE_4MB | CPLB_L1_CHBL | CPLB_WT | CPLB_DIRTY | CPLB_SUPV_WR | CPLB_USER_WR | CPLB_USER_RD | CPLB_VALID)
#define DATA_UNCACHED (PAGE_4MB | CPLB_DIRTY | CPLB_SUPV_WR | CPLB_USER_WR | CPLB_USER_RD | CPLB_VALID)
#define PERSIST_PAGE 0x02400000u /* .persist (op1.ld): the frame buffer, the log, the crash record */
const uint32_t jim_op1_dcplb_cached = DATA_SDRAM, jim_op1_dcplb_uncached = DATA_UNCACHED;
uint32_t jim_op1_dcplb_victim = 1u;  /* crash_entry.S: the next entry it replaces, 1-15 */
uint32_t jim_op1_dcplb_misses;      /* crash_entry.S counts them */

void jim_op1_dcache_on(void)
{
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    DMEM_CONTROL = DMEM_RESET; /* off (and DMC 00: every line invalid) while the map changes */
    __asm__ volatile("SSYNC; CSYNC;");
    for (uint32_t n = 0; n < 16u; n++) {
        DCPLB_DATA(n) = 0;
    }
    DCPLB_ADDR(0) = 0xFF800000u;
    DCPLB_DATA(0) = PAGE_4MB | CPLB_DIRTY | CPLB_SUPV_WR | CPLB_USER_WR | CPLB_USER_RD | CPLB_LOCK | CPLB_VALID;
    uint32_t n = 1;
    for (uint32_t page = 0; page < 0x04000000u; page += 0x00400000u) {
        if (page == 0x02800000u) {
            continue;
        }
        DCPLB_ADDR(n) = page;
        DCPLB_DATA(n) = page == PERSIST_PAGE ? DATA_UNCACHED : DATA_SDRAM;
        n++;
    }
    __asm__ volatile("SSYNC; CSYNC;");
    DMEM_CONTROL = DMEM_CACHE;
    __asm__ volatile("SSYNC; CSYNC; STI %0;" : : "d"(mask));
}

uint32_t jim_op1_cache_dmem(void)
{
    return DMEM_CONTROL;
}

uint32_t jim_op1_dcache_misses(void)
{
    return jim_op1_dcplb_misses;
}

void jim_op1_dcache_invalidate(const void *p, uint32_t bytes)
{
    if ((DMEM_CONTROL & DMC_MASK) == 0 || !bytes) {
        return;
    }
    if (bytes >= CACHE_BYTES) { /* PRM p6-43: DMC cleared and set again invalidates every line */
        uint32_t mask;
        __asm__ volatile("CLI %0; SSYNC;" : "=d"(mask));
        const uint32_t was = DMEM_CONTROL;
        DMEM_CONTROL = was & ~DMC_MASK;
        __asm__ volatile("CSYNC;");
        DMEM_CONTROL = was;
        __asm__ volatile("CSYNC; STI %0;" : : "d"(mask));
        return;
    }
    uintptr_t a = (uintptr_t)p & ~(uintptr_t)(LINE - 1u);
    const uintptr_t end = (uintptr_t)p + bytes;
    __asm__ volatile("SSYNC;");
    for (; a < end; a += LINE) {
        __asm__ volatile("FLUSHINV [%0];" : : "a"(a) : "memory");
    }
    __asm__ volatile("SSYNC;");
}

uint32_t jim_op1_cache_imem(void)
{
    return IMEM_CONTROL;
}

/* Written by tools/mkldr.py into the image it builds (E95); zero in the ELF. In L1 data (.rodata). */
const volatile uint32_t jim_op1_text_sdram_sum __attribute__((used)) = 0;

int jim_op1_text_sdram_check(uint32_t *sum, uint32_t *bytes)
{
    const volatile uint32_t *p = (const volatile uint32_t *)__text_sdram_start;
    const volatile uint32_t *end = (const volatile uint32_t *)__text_sdram_end;
    uint32_t s = 0;
    for (; p < end; p++) {
        s = ((s << 1) | (s >> 31)) + *p;
    }
    *sum = s;
    *bytes = (uint32_t)(__text_sdram_end - __text_sdram_start);
    const uint32_t want = jim_op1_text_sdram_sum;
    return want == 0 ? -1 : want == s;
}
