/* The instruction cache (op1_cache.h, E95). */
#include "jim/platform/op1_cache.h"

#define IMEM_CONTROL (*(volatile uint32_t *)0xFFE01004u)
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
