/*
 * Module memory by role (the owner, 2026-12-05; docs/memory.md). Two kinds: fast (L1 on the unit: what process()
 * reads every sample) and big (SDRAM: samples, tracks, delay lines). The platform hands the core regions of each, and
 * names no module. The core keeps a share of each kind for a few roles, whatever module holds the role (the
 * multitrack, the synth's and the drum's source, the mixer, the album's recorder); every other module shares the rest,
 * first come, first served. A module bigger than its role's share runs from the shared memory (big) or slow memory
 * (fast), and the log says so. Main loop only; the audio path never allocates.
 */
#ifndef JIM_OS_MEMORY_H
#define JIM_OS_MEMORY_H

#include <stdint.h>

enum { JIM_MEM_MULTITRACK, JIM_MEM_SYNTH, JIM_MEM_DRUM, JIM_MEM_MIXER, JIM_MEM_ALBUM, JIM_MEM_ROLES };

/* Forgets every region and share (the platform's memory starts again). */
void jim_mem_reset(void);
/* A region of fast or big memory, 32-byte aligned (both rounded inward otherwise). Shares are carved at the first
 * allocation from the regions given by then; a region given later is shared. */
void jim_mem_add_fast(void *p, uint32_t bytes);
void jim_mem_add_big(void *p, uint32_t bytes);

/* The role of a place: JIM_MEM_* or -1. */
int jim_mem_role(unsigned unit, unsigned place);
/* A role's shares in bytes (0: none carved). */
uint32_t jim_mem_share_fast(int role);
uint32_t jim_mem_share_big(int role);

/* State for a module at a place of `role` (or -1): the role's fast share if it is free and big enough; else, for a
 * place without a share, the shared fast memory; else big memory. Null if none. Cleared. */
void *jim_mem_state(int role, uint32_t bytes, uint32_t align);
/* Big memory for a module of `role` asking `want` bytes: the role's share (all of it the module asked, up to the
 * share: a module may get less than it asks); else the shared big memory, whole or nothing. *got: its bytes.
 * Null if none (the module runs without, as the ABI allows). Cleared (by memory DMA on the unit). */
void *jim_mem_bulk(int role, uint32_t want, uint32_t *got);
/* Whether a role's share of that kind is held (by the module there now, or one being let go). */
int jim_mem_share_busy_fast(int role);
int jim_mem_share_busy_big(int role);
/* Whether `p` is in a role's fast share; in any fast memory. */
int jim_mem_in_share_fast(int role, const void *p);
int jim_mem_is_fast(const void *p);
/* Gives back anything from jim_mem_state or jim_mem_bulk; anything else (null, the platform's) is ignored. */
void jim_mem_free(void *p);
/* Clears up to `most` bytes of free memory not yet known to be zero, so what is taken next comes clean at once (a
 * freed sampler's 1 MB took 42 ms at its successor's put: E144, E146). The bytes cleared; 0: all free memory is clean.
 * Main loop, a slice a pass. */
uint32_t jim_mem_sweep(uint32_t most);
/* The shared big memory's largest free block; the shared fast memory's free bytes and size. */
uint32_t jim_mem_big_largest(void);
void jim_mem_fast_free(uint32_t *free_bytes, uint32_t *size);

#endif
