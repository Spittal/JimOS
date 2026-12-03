/* Memory for modules added while the OS runs (arena.h, ADR 0008). */
#include "arena.h"

#include "jim/module.h" /* JIM_COLD: main loop only, so in SDRAM on the unit (E95) */

#define GRAIN 32u

JIM_COLD void jim_arena_init(jim_arena *a, void *base, uint32_t size)
{
    a->base = base;
    a->size = base ? size & ~(GRAIN - 1u) : 0u;
    a->count = a->size ? 1u : 0u;
    if (a->count) {
        a->blocks[0].offset = 0;
        a->blocks[0].length = a->size;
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
            if (a->count >= JIM_ARENA_BLOCKS) {
                continue; /* no room to record the split: try a block that fits exactly */
            }
            for (uint32_t j = a->count; j > i + 1u; j--) {
                a->blocks[j] = a->blocks[j - 1u];
            }
            a->count++;
            a->blocks[i + 1u].offset = a->blocks[i].offset + bytes;
            a->blocks[i + 1u].length = a->blocks[i].length - bytes;
            a->blocks[i + 1u].used = 0;
            a->blocks[i].length = bytes;
        }
        a->blocks[i].used = 1;
        return a->base + a->blocks[i].offset;
    }
    return 0;
}

JIM_COLD static void merge(jim_arena *a, uint32_t i) /* block i with the one after it, both free */
{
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
