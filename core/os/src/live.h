/*
 * The setup kept across restarts (the owner, 2026-12-04: "comes back as you left it"): each channel's
 * sounds 1-8 and the one in play, each channel's note effect (the sequencer's pattern; not a preset: the owner wants
 * none for sequences) and whether it is on, the clock (the tempo), and which module fills each fixed place. One file
 * in the store, live/setup, written a few seconds after a change has settled (never while a key is held: a sampler
 * may be recording) and when the power switch goes off; read back once the store is ready after start. Inside
 * core/os; main loop only.
 */
#ifndef JIM_OS_LIVE_H
#define JIM_OS_LIVE_H

#include <stdint.h>

#include "jim/os.h"

/* Every main-loop pass: restores once the store is ready, then saves when the setup has changed and settled.
 * `keys_held`: a keyboard key is down (no saving then). */
void jim_live_tick(uint32_t now_ms, int keys_held);
/* Saves now if anything changed since the last save, the mode on screen included (the power switch off). */
void jim_live_save(void);
/* E359: the master's two snapshots, M1 and M2 (its effects, their values and states, and its modulators): the other
 * one in use now, this one kept (the first flip: the other starts as a copy). The one now in use, 0 (M1) or 1 (M2), or
 * -1 if this one couldn't be kept. Main loop. */
int jim_live_master_flip(void);
/* The id of the module the saved setup names for a fixed place (a channel's source: place 0; the tape, the mixer, the
 * clock, the recorder, the input; a channel's expression page: JIM_STYLE_PLACE), or null: it names none, there is no
 * setup, or it has been restored already (from then on a place is filled as the owner chooses). The string is good
 * until the next call. Main loop. */
const char *jim_live_names(jim_unit unit, unsigned place);
/* Whether a place is empty because the owner chose so (a list's "none": the clock's, the master module's, a
 * send's), by the saved setup before it is restored and as the owner left it since: such a place is left empty at
 * a start and when a module arrives, where one never filled takes the first of its kind (modules.c's
 * apply_defaults). jim_live_set_emptied: the owner just chose none there (kept until a module fills the place). */
int jim_live_emptied(jim_unit unit, unsigned place);
void jim_live_set_emptied(jim_unit unit, unsigned place);
/* Whether the setup has been read back (or found missing) since the start: the start screen waits for it. */
int jim_live_restored(void);

#endif
