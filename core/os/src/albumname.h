/*
 * The album's name (E360; E362, the owner, 2026-12-11). Inside core/os. The name is the recorder's: it keeps it in its
 * own state and tells the core (the album service's tell(); services.h's jim_services_album_told), which writes it into
 * the WAV (audio.c). The core only lends its text entry: asked by the recorder through the album service (name()), the
 * UI kit's text entry (jim_ui_text, E355) opens over the album's page with the name told in it, or "ALBUM" while it has
 * none; the shell (os.c) routes input to it while the album's page shows, and draws it. An orange click gives the name
 * typed back to the recorder (the album service's `name`, `named` counted), a blue click leaves it as it was; a key
 * that leaves the page (a mode key, tempo, mic, COM) leaves the entry too, nothing given. The keyboard still plays,
 * rec, play and stop still work; every other key and turn is the entry's while it shows (the recorder's own keys and
 * encoders wait).
 */
#ifndef JIM_OS_ALBUMNAME_H
#define JIM_OS_ALBUMNAME_H

#include "jim/gfx.h"
#include "jim/input.h"
#include "jim/module.h"

#define JIM_ALBUM_NAME_DEFAULT "ALBUM"

/* Opens the entry (the album service's name(), main loop): 0. */
int jim_album_name_open(void);
void jim_album_name_close(void);
int jim_album_name_is_open(void);
/* One input while it is open and the album's page shows: 1 if the entry took it, 0 for the shell's. */
int jim_album_name_input(const jim_input *event, int shift);
/* The entry's page and the bottom bar; help's lines over it while help is held. */
void jim_album_name_draw(const jim_canvas *c, int battery, int charging, int help, int help_scroll);
/* `bytes` of `text` as a name into `out`: up to the first character outside ASCII 32-126, at most JIM_ALBUM_NAME_MAX,
 * the spaces at either end trimmed. */
void jim_album_name_clean(char out[JIM_ALBUM_NAME_MAX + 1u], const char *text, uint32_t bytes);

#endif
