/*
 * The setup kept across restarts (the owner, 2026-12-04: "comes back as you left it", as stock does): each channel's
 * sounds 1-8 and the one in play, each channel's note effect (the sequencer's pattern; not a preset: the owner wants
 * none for sequences) and whether it is on, and the clock (the tempo). One file in the store, live/setup, written a
 * few seconds after a change has settled (never while a key is held: a sampler may be recording) and when the power
 * switch goes off; read back once the store is ready after start. Inside core/os; main loop only.
 */
#ifndef JIM_OS_LIVE_H
#define JIM_OS_LIVE_H

#include <stdint.h>

/* Every main-loop pass: restores once the store is ready, then saves when the setup has changed and settled.
 * `keys_held`: a keyboard key is down (no saving then). */
void jim_live_tick(uint32_t now_ms, int keys_held);
/* Saves now if anything changed since the last save (the power switch off). */
void jim_live_save(void);

#endif
