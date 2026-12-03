/*
 * The sound browser (docs/plans/m5-presets.md; the owner, 2026-12-02): two columns, the channel's engines then the
 * highlighted engine's presets, navigated the JimOS way. Orange scrolls the engines; an orange click enters their
 * presets; orange scrolls those, loading each as it goes (play the keys to hear it); an orange click keeps it; a blue
 * click goes back (from the engines: out, keeping what was loaded last, as stock). Inside core/os; the shell (os.c)
 * opens it, routes input to it while it is open, and draws it.
 */
#ifndef JIM_OS_BROWSER_H
#define JIM_OS_BROWSER_H

#include "jim/gfx.h"
#include "jim/input.h"
#include "jim/os.h"

/* Opens the browser for a channel (JIM_UNIT_SYNTH or JIM_UNIT_DRUM), on its current preset (in the presets column),
 * or on its engine (in the engines column) when what it holds came from no preset. */
void jim_browser_open(jim_unit channel);
void jim_browser_close(void);
int jim_browser_is_open(void);
/* An input while it is open: 1 if the browser took it (the orange and blue encoders, turned or clicked; the others
 * turned do nothing). Everything else is the shell's: the keyboard plays, a mode key or T1/T3 leaves (the shell calls
 * jim_browser_close). Closes itself on an orange click on a preset, or a blue click on the engines. */
int jim_browser_input(const jim_input *event);
/* The whole page: the two columns, the bottom bar ("synth / sound / sub", the back arrow) and, while help is held,
 * its help. */
void jim_browser_draw(const jim_canvas *c, const char *mode, int battery, int charging, int help, int help_scroll);
/* The preset the channel's sound came from ("bass", "init"), or null: for the breadcrumbs. Forgotten when the channel
 * changes otherwise (a turn of its parameters doesn't: it is still "bass", edited). */
const char *jim_browser_current(jim_unit channel);

#endif
