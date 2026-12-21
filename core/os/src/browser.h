/*
 * Sounds 1-8 and the sound browser (issue #41; the owner, 2026-12-02). Inside core/os; the shell (os.c)
 * opens the browser, routes input to it while it is open, and draws it.
 *
 * Sounds 1-8: each channel (synth, drum) has eight sounds; the number keys pick one. The one in play lives in the
 * channel; the other seven are kept as sound files in memory (until restart). A sound never picked starts as one of
 * the channel's presets: sound 1 what the channel held, 2-8 its factory presets in order.
 *
 * The browser: two columns, the channel's engines then the highlighted engine's presets (init, the factory presets,
 * the user's own, "save new preset"), navigated the JimOS way. Orange scrolls the engines; an orange click enters their
 * presets; orange scrolls those, loading each as it goes (play the keys to hear it); an orange click keeps it; a blue
 * click goes back (from the engines: out, keeping what was loaded last). On "save new preset" an orange click asks
 * for a name (the UI kit's text entry, jim_ui_text; E355), prefilled with "<engine> NN", and the next orange click
 * saves the sound as it was when the browser opened under that name (a blue click: not saved). The name keeps its
 * capitals in the file (NAME); the file is named by it in small letters, the store's ([a-z0-9 ._-]), with " NN" added
 * if that is taken. On a user's preset shift + orange click asks to delete it.
 */
#ifndef JIM_OS_BROWSER_H
#define JIM_OS_BROWSER_H

#include "jim/gfx.h"
#include "jim/input.h"
#include "jim/os.h"

#define JIM_SOUNDS 8

/* Picks sound `n` (0..7) of a channel: the sound in play kept, the picked one loaded. */
void jim_sounds_select(jim_unit channel, int n);
/* The channel's sound in play, 0..7. */
int jim_sounds_current(jim_unit channel);
/* The guide's "saving a sound" (5.8, 6.7): the channel's sound in play saved as a new preset of its engine, named by
 * the date and time ("1220 1941": month, day, hours, minutes), or the engine's automatic name when the clock was never
 * set; a name taken gets " 02" on. Its name into `out`. 0, or -1 (nothing saved: a log line says why). Main loop. */
int jim_sounds_save(jim_unit channel, char out[JIM_NAME_MAX + 1u]);
/* The channel's eight sounds as bytes, for the setup kept across restarts (live.c): u8 the sound in play, then for each
 * of the eight u16 length and its sound file (0: never picked); the one in play captured now (its sample written to
 * the library if recorded since). The length, or -1 if it doesn't fit. */
int32_t jim_sounds_export(jim_unit channel, uint8_t *out, uint32_t max);
/* Those bytes back: the eight sounds kept, the one in play applied. 0, or -1 (malformed: nothing changed). */
int jim_sounds_import(jim_unit channel, const uint8_t *in, uint32_t bytes);
/* Where sound `n` of a channel came from (the browser's dot, the breadcrumbs): its engine's id, whether a user's
 * preset, its name. 0, or -1 if from no preset. Set: the same back (an engine not installed: none). */
int jim_sounds_origin(jim_unit channel, int n, const char **module_id, int *user, const char **name);
void jim_sounds_set_origin(jim_unit channel, int n, const char *module_id, int user, const char *name);
/* Changes each time a channel's kept sounds do (a sound picked, or imported): live.c's cue to save. */
uint32_t jim_sounds_generation(void);

/* Opens the browser for a channel (JIM_UNIT_SYNTH or JIM_UNIT_DRUM), on its current preset (in the presets column),
 * or on its engine (in the engines column) when what it holds came from no preset. */
void jim_browser_open(jim_unit channel);
void jim_browser_close(void);
int jim_browser_is_open(void);
/* A module replaced by another (module files, ADR 0018) or gone (`now` null): what the browser holds of it follows. */
void jim_browser_module_replaced(const jim_module *old, const jim_module *now);
/* An input while it is open, with the shift key's state: 1 if the browser took it (the orange and blue encoders, turned
 * or clicked; the others turned do nothing; every key while the delete pop-up is up). Everything else is the shell's:
 * the keyboard plays, a mode key or T1/T3 leaves (the shell calls jim_browser_close). */
int jim_browser_input(const jim_input *event, int shift);
/* The whole page: the two columns, the bottom bar ("synth / sound 3 / gears", the back arrow), the delete pop-up and,
 * while help is held, its help. */
void jim_browser_draw(const jim_canvas *c, const char *mode, int battery, int charging, int help, int help_scroll);
/* The preset the channel's sound came from ("bass", "init"), or null: for the breadcrumbs. Kept while its parameters
 * are turned (it is still "bass", edited). */
const char *jim_browser_current(jim_unit channel);

#endif
