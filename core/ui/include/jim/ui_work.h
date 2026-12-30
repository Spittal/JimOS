/*
 * The core's side of the UI kit for an isolated module (ADR 0019, E234): not a module's header (tools/gen_exports.py
 * reads only jim/ui.h of the kit's), so nothing here is an export. While an isolated module draws, the kit's own code
 * runs in its user mode and writes what it keeps between calls (the record of what is drawn, whether an icon moved,
 * help's scroll) in a copy in the module's draw window; the core takes the records in after, each checked.
 */
#ifndef JIM_UI_WORK_H
#define JIM_UI_WORK_H

#include <stdint.h>

uint32_t jim_ui_work_bytes(void);
/* The kit's record and marks in `mem` from now on (4-byte aligned, jim_ui_work_bytes() long; emptied here); null: the
 * core's own again. Main loop only. */
void jim_ui_work_use(void *mem);
/* `mem`'s records added to the core's (each name and value cut to end in its field, as many as fit), and its icons'
 * motion (jim_ui_animated). Call with the core's own in use. */
void jim_ui_work_merge(const void *mem);

/* E483: the last frame drew the bottom bar's bolt charging: it moves a step each JIM_UI_BOLT_MS of the frame's clock, so
 * the shell draws again then, not at every frame (a page redrawn whole for five pixels). */
#define JIM_UI_BOLT_MS 128u
int jim_ui_bolt_moves(void);

#endif
