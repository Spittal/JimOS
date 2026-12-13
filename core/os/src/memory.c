#include "memory.h"

#include "arena.h"
#include "jim/gfx.h" /* jim_str_copy, jim_decimal */
#include "jim/hal.h"
#include "jim/module.h"
#include "jim/os.h"

#include "sdram.h"

/* The roles' shares (docs/memory.md): each sized for the biggest in-tree module of the role, rounded to the arena's
 * 32 bytes; big shares only where a role's memory is too big to share well (the multitrack's tracks) or would take
 * all there is (the album's ring). Tuned here, not in any module or platform. */
static const struct {
    uint8_t unit;
    uint32_t fast, big;
} roles[JIM_MEM_ROLES] = {
    [JIM_MEM_MULTITRACK] = { JIM_UNIT_TAPE, 5568u, 24u << 20 }, /* the tape: state 5600 (E303: past this share: SDRAM, as it was); E414: the unit's 24 MB */
    [JIM_MEM_SYNTH] = { JIM_UNIT_SYNTH, 1792u, 0u },            /* toad 1776, belt 1764, gears 1760 (E326: +112) */
    [JIM_MEM_DRUM] = { JIM_UNIT_DRUM, 1216u, 0u },              /* drumsynth 1184 (E163), drumsampler: see test_drumsampler (E162, E163) */
    [JIM_MEM_MIXER] = { JIM_UNIT_MIXER, 768u, 0u },             /* mixer 748 */
    [JIM_MEM_ALBUM] = { JIM_UNIT_RECORDER, 0u, 6u << 20 },      /* the album's ring: 35 s; sides stream past it */
};

#define REGIONS 4u
typedef struct {
    uint8_t *base;
    uint32_t size, carved; /* carved: the shares taken from its start */
} region_t;
static struct {
    region_t fast[REGIONS], big[REGIONS];
    uint8_t fast_count, big_count, carved;
    jim_arena fast_pool[REGIONS], big_pool[REGIONS]; /* what is left of each region: shared */
    jim_arena share_fast[JIM_MEM_ROLES], share_big[JIM_MEM_ROLES];
    /* each arena's blocks, in the order above */
    jim_arena_block blocks[2u * REGIONS + 2u * JIM_MEM_ROLES][JIM_ARENA_BLOCKS];
} mem MAIN_LOOP_DATA;
static uint8_t mem_ready; /* L1 .bss, zeroed at start: `mem` (SDRAM, not zeroed) set */

/* One of `mem`'s arenas over [base, base + bytes), with its own blocks. */
JIM_COLD static void arena(jim_arena *a, void *base, uint32_t bytes)
{
    const unsigned at = a >= mem.share_big    ? 2u * REGIONS + JIM_MEM_ROLES + (unsigned)(a - mem.share_big)
                        : a >= mem.share_fast ? 2u * REGIONS + (unsigned)(a - mem.share_fast)
                        : a >= mem.big_pool   ? REGIONS + (unsigned)(a - mem.big_pool)
                                              : (unsigned)(a - mem.fast_pool);
    jim_arena_init(a, mem.blocks[at], JIM_ARENA_BLOCKS, base, bytes);
}

JIM_COLD void jim_mem_reset(void)
{
    uint8_t *raw = (uint8_t *)&mem;
    for (uint32_t i = 0; i < sizeof mem; i++) {
        raw[i] = 0;
    }
    mem_ready = 1;
}

JIM_COLD static void ensure(void)
{
    if (!mem_ready) {
        jim_mem_reset();
    }
}

JIM_COLD static void add(region_t *list, uint8_t *count, jim_arena *pools, void *p, uint32_t bytes)
{
    ensure();
    uintptr_t a = (uintptr_t)p, end = a + bytes;
    a = (a + 31u) & ~(uintptr_t)31u;
    end &= ~(uintptr_t)31u;
    if (!p || end <= a || *count >= REGIONS) {
        return;
    }
    region_t *r = &list[*count];
    r->base = (uint8_t *)a;
    r->size = (uint32_t)(end - a);
    r->carved = 0;
    if (mem.carved) { /* after carving: shared as it is */
        arena(&pools[*count], r->base, r->size);
    }
    (*count)++;
}

JIM_COLD void jim_mem_add_fast(void *p, uint32_t bytes)
{
    add(mem.fast, &mem.fast_count, mem.fast_pool, p, bytes);
}

JIM_COLD void jim_mem_add_big(void *p, uint32_t bytes)
{
    add(mem.big, &mem.big_count, mem.big_pool, p, bytes);
}

/* A share from the region that fits it most tightly (biggest shares first), or none. */
JIM_COLD static void carve_kind(region_t *list, unsigned count, jim_arena *shares, int big)
{
    uint8_t done[JIM_MEM_ROLES] = { 0 };
    for (unsigned n = 0; n < JIM_MEM_ROLES; n++) {
        int pick = -1;
        for (int r = 0; r < (int)JIM_MEM_ROLES; r++) {
            const uint32_t want = big ? roles[r].big : roles[r].fast;
            const uint32_t best = pick < 0 ? 0u : big ? roles[pick].big : roles[pick].fast;
            if (!done[r] && want && (pick < 0 || want > best)) {
                pick = r;
            }
        }
        if (pick < 0) {
            break;
        }
        done[pick] = 1;
        const uint32_t want = big ? roles[pick].big : roles[pick].fast;
        int at = -1;
        for (unsigned i = 0; i < count; i++) {
            const uint32_t left = list[i].size - list[i].carved;
            if (left >= want && (at < 0 || left < list[at].size - list[at].carved)) {
                at = (int)i;
            }
        }
        if (at >= 0) { /* else: no share; the role's module takes shared memory as any other */
            arena(&shares[pick], list[at].base + list[at].carved, want);
            list[at].carved += want;
        }
    }
}

JIM_COLD static void carve(void)
{
    ensure();
    if (mem.carved) {
        return;
    }
    mem.carved = 1;
    carve_kind(mem.fast, mem.fast_count, mem.share_fast, 0);
    carve_kind(mem.big, mem.big_count, mem.share_big, 1);
    for (unsigned i = 0; i < mem.fast_count; i++) {
        arena(&mem.fast_pool[i], mem.fast[i].base + mem.fast[i].carved, mem.fast[i].size - mem.fast[i].carved);
    }
    for (unsigned i = 0; i < mem.big_count; i++) {
        arena(&mem.big_pool[i], mem.big[i].base + mem.big[i].carved, mem.big[i].size - mem.big[i].carved);
    }
}

JIM_COLD int jim_mem_role(unsigned unit, unsigned place)
{
    for (int r = 0; place == 0u && r < (int)JIM_MEM_ROLES; r++) {
        if (roles[r].unit == unit) {
            return r;
        }
    }
    return -1;
}

JIM_COLD uint32_t jim_mem_share_fast(int role)
{
    carve();
    return role >= 0 && role < (int)JIM_MEM_ROLES ? mem.share_fast[role].size : 0u;
}

JIM_COLD uint32_t jim_mem_share_big(int role)
{
    carve();
    return role >= 0 && role < (int)JIM_MEM_ROLES ? mem.share_big[role].size : 0u;
}

JIM_COLD static int used(const jim_arena *a)
{
    for (uint32_t i = 0; i < a->count; i++) {
        if (a->blocks[i].used) {
            return 1;
        }
    }
    return 0;
}

JIM_COLD int jim_mem_share_busy_fast(int role)
{
    carve();
    return role >= 0 && role < (int)JIM_MEM_ROLES && used(&mem.share_fast[role]);
}

JIM_COLD int jim_mem_share_busy_big(int role)
{
    carve();
    return role >= 0 && role < (int)JIM_MEM_ROLES && used(&mem.share_big[role]);
}

JIM_COLD static void *from_pools(jim_arena *pools, unsigned count, uint32_t bytes, uint32_t align)
{
    for (unsigned i = 0; i < count; i++) {
        void *p = jim_arena_alloc(&pools[i], bytes, align);
        if (p) {
            return p;
        }
    }
    return 0;
}

/* The arena `p` was taken from (null: none). */
JIM_COLD static const jim_arena *owner(const void *p)
{
    for (unsigned r = 0; r < JIM_MEM_ROLES; r++) {
        if (jim_arena_owns(&mem.share_fast[r], p)) {
            return &mem.share_fast[r];
        }
        if (jim_arena_owns(&mem.share_big[r], p)) {
            return &mem.share_big[r];
        }
    }
    for (unsigned i = 0; i < REGIONS; i++) {
        if (jim_arena_owns(&mem.fast_pool[i], p)) {
            return &mem.fast_pool[i];
        }
        if (jim_arena_owns(&mem.big_pool[i], p)) {
            return &mem.big_pool[i];
        }
    }
    return 0;
}

/* `p` zeroed: what wasn't already (jim_mem_sweep clears freed memory in the background, E146). */
JIM_COLD static void *cleared(void *p, uint32_t bytes)
{
    if (p) {
        bytes = (bytes + 31u) & ~31u;
        const jim_arena *a = owner(p);
        const uint32_t clean = a ? jim_arena_clean(a, p) : 0u;
        if (clean >= bytes) {
            return p;
        }
        const uint32_t t0 = jim_hal_cycles(), hz = jim_hal_cycles_hz();
        jim_hal_clear((uint8_t *)p + clean, bytes - clean); /* the unit: by memory DMA in SDRAM (E40, E63) */
        const uint32_t us = hz ? (jim_hal_cycles() - t0) / (hz / 1000000u) : 0u;
        if (us > 4000u) { /* a main-loop pass's share: say so (docs/memory.md) */
            char line[48], n[12];
            jim_str_copy(line, sizeof line, "cleared KB ");
            jim_decimal(n, (int32_t)((bytes - clean) >> 10));
            jim_str_append(line, sizeof line, n);
            jim_str_append(line, sizeof line, " in us ");
            jim_decimal(n, (int32_t)us);
            jim_str_append(line, sizeof line, n);
            jim_hal_log(JIM_LOG_INFO, "memory", line);
        }
    }
    return p;
}

JIM_COLD uint32_t jim_mem_sweep(uint32_t most)
{
    if (!mem_ready || !mem.carved) {
        return 0;
    }
    jim_arena *all[2u * JIM_MEM_ROLES + 2u * REGIONS];
    unsigned n = 0;
    for (unsigned r = 0; r < JIM_MEM_ROLES; r++) {
        all[n++] = &mem.share_fast[r];
        all[n++] = &mem.share_big[r];
    }
    for (unsigned i = 0; i < REGIONS; i++) {
        all[n++] = &mem.fast_pool[i];
        all[n++] = &mem.big_pool[i];
    }
    uint32_t done = 0;
    for (unsigned k = 0; k < n && done < most; k++) {
        void *p;
        uint32_t bytes;
        while (done < most && (bytes = jim_arena_dirty(all[k], most - done, &p)) != 0u) {
            jim_hal_clear(p, bytes);
            done += bytes;
        }
    }
    return done;
}

JIM_COLD void *jim_mem_state(int role, uint32_t bytes, uint32_t align)
{
    carve();
    void *p = 0;
    const int shared = role < 0 || role >= (int)JIM_MEM_ROLES || !mem.share_fast[role].size;
    if (!shared) {
        p = jim_arena_alloc(&mem.share_fast[role], bytes, align); /* null: held, or too big for it */
    } else {
        p = from_pools(mem.fast_pool, mem.fast_count, bytes, align);
    }
    p = p ? p : from_pools(mem.big_pool, mem.big_count, bytes, align);
    return cleared(p, bytes);
}

JIM_COLD void *jim_mem_bulk(int role, uint32_t want, uint32_t *got)
{
    carve();
    *got = 0;
    if (!want) {
        return 0;
    }
    want = (want + 31u) & ~31u;
    void *p = 0;
    if (role >= 0 && role < (int)JIM_MEM_ROLES && mem.share_big[role].size && !used(&mem.share_big[role])) {
        const uint32_t n = want < mem.share_big[role].size ? want : mem.share_big[role].size;
        p = jim_arena_alloc(&mem.share_big[role], n, 32u);
        *got = p ? n : 0u;
    }
    if (!p) {
        p = from_pools(mem.big_pool, mem.big_count, want, 32u);
        *got = p ? want : 0u;
    }
    return cleared(p, *got);
}

JIM_COLD int jim_mem_in_share_fast(int role, const void *p)
{
    ensure();
    return role >= 0 && role < (int)JIM_MEM_ROLES && p && jim_arena_owns(&mem.share_fast[role], p);
}

JIM_COLD int jim_mem_is_fast(const void *p)
{
    ensure();
    for (unsigned r = 0; p && r < JIM_MEM_ROLES; r++) {
        if (jim_arena_owns(&mem.share_fast[r], p)) {
            return 1;
        }
    }
    for (unsigned i = 0; p && i < mem.fast_count; i++) {
        if (jim_arena_owns(&mem.fast_pool[i], p)) {
            return 1;
        }
    }
    return 0;
}

JIM_COLD void jim_mem_free(void *p)
{
    ensure();
    if (!p) {
        return;
    }
    for (unsigned r = 0; r < JIM_MEM_ROLES; r++) { /* each ignores what isn't its own */
        jim_arena_free(&mem.share_fast[r], p);
        jim_arena_free(&mem.share_big[r], p);
    }
    for (unsigned i = 0; i < REGIONS; i++) {
        jim_arena_free(&mem.fast_pool[i], p);
        jim_arena_free(&mem.big_pool[i], p);
    }
}

JIM_COLD uint32_t jim_mem_big_largest(void)
{
    carve();
    uint32_t most = 0;
    for (unsigned i = 0; i < mem.big_count; i++) {
        const uint32_t n = jim_arena_largest(&mem.big_pool[i]);
        most = n > most ? n : most;
    }
    return most;
}

JIM_COLD void jim_mem_fast_free(uint32_t *free_bytes, uint32_t *size)
{
    carve();
    *free_bytes = *size = 0;
    for (unsigned i = 0; i < mem.fast_count; i++) {
        const jim_arena *a = &mem.fast_pool[i];
        *size += a->size;
        for (uint32_t b = 0; b < a->count; b++) {
            *free_bytes += a->blocks[b].used ? 0u : a->blocks[b].length;
        }
    }
}
