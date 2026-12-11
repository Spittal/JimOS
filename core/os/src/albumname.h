/*
 * The album's name (E360; the owner, 2026-12-10). Inside core/os. The name is the core's, as the album's recording is:
 * kept beside it in the storage (album/name, a line of text), published in the album service's state (`name`, for the
 * recorder's page) and asked for by the recorder through the album service (name()). Asked, the UI kit's text entry
 * (jim_ui_text, E355) opens over the album's page with the name in it, or "ALBUM" while it has none; the shell (os.c)
 * routes input to it while the album's page shows, and draws it. An orange click keeps the name typed (written to the
 * storage at once), a blue click leaves it as it was; a key that leaves the page (a mode key, tempo, mic, COM) leaves
 * the entry too, nothing kept. The keyboard still plays, rec, play and stop still work; every other key and turn is
 * the entry's while it shows (the recorder's own keys and encoders wait).
 */
#ifndef JIM_OS_ALBUMNAME_H
#define JIM_OS_ALBUMNAME_H

#include "jim/gfx.h"
#include "jim/input.h"

#define JIM_ALBUM_NAME_FILE "name"
#define JIM_ALBUM_NAME_DEFAULT "ALBUM"

/* Opens the entry (the album service's name(), main loop): 0. */
int jim_album_name_open(void);
void jim_album_name_close(void);
int jim_album_name_is_open(void);
/* One input while it is open and the album's page shows: 1 if the entry took it, 0 for the shell's. */
int jim_album_name_input(const jim_input *event, int shift);
/* The entry's page and the bottom bar; help's lines over it while help is held. */
void jim_album_name_draw(const jim_canvas *c, int battery, int charging, int help, int help_scroll);
/* At start (audio.c, when the recorder is put): the name read from the storage into the album service's state; 1 if
 * the storage isn't ready yet (ask again), else 0 (read, or none kept). */
int jim_album_name_read(void);

#endif
