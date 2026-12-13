/* Memory for modules added while the OS runs (ADR 0008): first-fit blocks in a region the platform gave, merged
 * with their free neighbours when freed. Main loop only; the audio path never allocates. */
#ifndef JIM_OS_ARENA_H
#define JIM_OS_ARENA_H

#include <stdint.h>

#define JIM_ARENA_BLOCKS 48u /* the blocks most regions are given: a few modules' states and bulks */

typedef struct jim_arena_block {
    uint32_t offset, length;
    uint32_t clean; /* bytes from its start known to be zero (a free block's; a used one's when it was taken) */
    uint8_t used;
} jim_arena_block;

typedef struct jim_arena {
    uint8_t *base;
    uint32_t size;
    uint32_t count, most;    /* blocks now, and the most `blocks` holds */
    jim_arena_block *blocks; /* the caller's table: as many blocks (used or free) as the region can be split into */
} jim_arena;

/* The region [base, base + size), base aligned to 32, split into at most `most` blocks recorded in `blocks` (the
 * caller's, kept as long as the arena). Empty if base is null. A region holding one block for each of N things needs
 * 2 N + 1: a free block between each two and one at the end. */
void jim_arena_init(jim_arena *a, jim_arena_block *blocks, uint32_t most, void *base, uint32_t size);
/* `bytes` (rounded up to 32) aligned to `align` (a power of two, at most 32), or null if none fits. */
void *jim_arena_alloc(jim_arena *a, uint32_t bytes, uint32_t align);
/* Gives back a block from jim_arena_alloc; anything else (null too) is ignored. */
void jim_arena_free(jim_arena *a, void *p);
/* Whether `p` is inside the arena. */
int jim_arena_owns(const jim_arena *a, const void *p);
/* How many bytes from the start of `p` (a block from jim_arena_alloc) were zero when it was taken. */
uint32_t jim_arena_clean(const jim_arena *a, const void *p);
/* Some free memory not known to be zero: its address and bytes (at most `most`), now counted as clean (the caller
 * clears it before anything is taken: main loop only). 0 bytes: every free byte is clean. */
uint32_t jim_arena_dirty(jim_arena *a, uint32_t most, void **p);
/* The largest free block's bytes. */
uint32_t jim_arena_largest(const jim_arena *a);

#endif
