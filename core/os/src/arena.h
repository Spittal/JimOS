/* Memory for modules added while the OS runs (ADR 0008): first-fit blocks in a region the platform gave, merged
 * with their free neighbours when freed. Main loop only; the audio path never allocates. */
#ifndef JIM_OS_ARENA_H
#define JIM_OS_ARENA_H

#include <stdint.h>

#define JIM_ARENA_BLOCKS 48u /* blocks (used or free) a region can be split into */

typedef struct jim_arena {
    uint8_t *base;
    uint32_t size;
    uint32_t count;
    struct {
        uint32_t offset, length;
        uint8_t used;
    } blocks[JIM_ARENA_BLOCKS];
} jim_arena;

/* The region [base, base + size); base aligned to 32. Empty if base is null. */
void jim_arena_init(jim_arena *a, void *base, uint32_t size);
/* `bytes` (rounded up to 32) aligned to `align` (a power of two, at most 32), or null if none fits. */
void *jim_arena_alloc(jim_arena *a, uint32_t bytes, uint32_t align);
/* Gives back a block from jim_arena_alloc; anything else (null too) is ignored. */
void jim_arena_free(jim_arena *a, void *p);
/* Whether `p` is inside the arena. */
int jim_arena_owns(const jim_arena *a, const void *p);
/* The largest free block's bytes. */
uint32_t jim_arena_largest(const jim_arena *a);

#endif
