/* Memory for modules added while the OS runs (arena.h, ADR 0008). */
#include "arena.h"

#include "jim/module.h" /* JIM_COLD: main loop only, so in SDRAM on the unit (E95) */

#define GRAIN 32u

JIM_COLD void jim_arena_init(jim_arena *a, jim_arena_block *blocks, uint32_t most, void *base, uint32_t size)
{
    a->blocks = blocks;
    a->most = most;
    a->base = base;
    a->size = base && most ? size & ~(GRAIN - 1u) : 0u;
    a->count = a->size ? 1u : 0u;
    if (a->count) {
        a->blocks[0].offset = 0;
        a->blocks[0].length = a->size;
        a->blocks[0].clean = 0; /* not known: memory as the platform gave it */
        a->blocks[0].used = 0;
    }
}

JIM_COLD void *jim_arena_alloc(jim_arena *a, uint32_t bytes, uint32_t align)
{
    if (!bytes || align > GRAIN || (align & (align - 1u))) {
        return 0;
    }
    bytes = (bytes + GRAIN - 1u) & ~(GRAIN - 1u); /* every block starts on 32, so any align up to 32 holds */
    for (uint32_t i = 0; i < a->count; i++) {
        if (a->blocks[i].used || a->blocks[i].length < bytes) {
            continue;
        }
        if (a->blocks[i].length > bytes) { /* split: the rest stays free, after it */
            if (a->count >= a->most) {
                continue; /* no room to record the split: try a block that fits exactly */
            }
            for (uint32_t j = a->count; j > i + 1u; j--) {
                a->blocks[j] = a->blocks[j - 1u];
            }
            a->count++;
            a->blocks[i + 1u].offset = a->blocks[i].offset + bytes;
            a->blocks[i + 1u].length = a->blocks[i].length - bytes;
            a->blocks[i + 1u].clean = a->blocks[i].clean > bytes ? a->blocks[i].clean - bytes : 0u;
            a->blocks[i + 1u].used = 0;
            a->blocks[i].length = bytes;
            a->blocks[i].clean = a->blocks[i].clean < bytes ? a->blocks[i].clean : bytes;
        }
        a->blocks[i].used = 1;
        return a->base + a->blocks[i].offset;
    }
    return 0;
}

JIM_COLD static void merge(jim_arena *a, uint32_t i) /* block i with the one after it, both free */
{
    if (a->blocks[i].clean == a->blocks[i].length) { /* clean to its end: the next one's clean start joins it */
        a->blocks[i].clean += a->blocks[i + 1u].clean;
    }
    a->blocks[i].length += a->blocks[i + 1u].length;
    for (uint32_t j = i + 1u; j + 1u < a->count; j++) {
        a->blocks[j] = a->blocks[j + 1u];
    }
    a->count--;
}

JIM_COLD void jim_arena_free(jim_arena *a, void *p)
{
    if (!p || !a->base || (uint8_t *)p < a->base) {
        return;
    }
    const uint32_t offset = (uint32_t)((uint8_t *)p - a->base);
    for (uint32_t i = 0; i < a->count; i++) {
        if (a->blocks[i].offset != offset || !a->blocks[i].used) {
            continue;
        }
        a->blocks[i].used = 0;
        a->blocks[i].clean = 0; /* its module wrote in it */
        if (i + 1u < a->count && !a->blocks[i + 1u].used) {
            merge(a, i);
        }
        if (i > 0 && !a->blocks[i - 1u].used) {
            merge(a, i - 1u);
        }
        return;
    }
}

JIM_COLD uint32_t jim_arena_largest(const jim_arena *a)
{
    uint32_t largest = 0;
    for (uint32_t i = 0; i < a->count; i++) {
        largest = !a->blocks[i].used && a->blocks[i].length > largest ? a->blocks[i].length : largest;
    }
    return largest;
}

JIM_COLD int jim_arena_owns(const jim_arena *a, const void *p)
{
    return a->base && (const uint8_t *)p >= a->base && (const uint8_t *)p < a->base + a->size;
}

JIM_COLD uint32_t jim_arena_clean(const jim_arena *a, const void *p)
{
    if (!a->base || (const uint8_t *)p < a->base) {
        return 0;
    }
    const uint32_t offset = (uint32_t)((const uint8_t *)p - a->base);
    for (uint32_t i = 0; i < a->count; i++) {
        if (a->blocks[i].offset == offset && a->blocks[i].used) {
            return a->blocks[i].clean;
        }
    }
    return 0;
}

JIM_COLD uint32_t jim_arena_dirty(jim_arena *a, uint32_t most, void **p)
{
    for (uint32_t i = 0; most && i < a->count; i++) {
        const uint32_t left = a->blocks[i].length - a->blocks[i].clean;
        if (a->blocks[i].used || !left) {
            continue;
        }
        const uint32_t n = left < most ? left : most;
        *p = a->base + a->blocks[i].offset + a->blocks[i].clean;
        a->blocks[i].clean += n;
        return n;
    }
    return 0;
}
