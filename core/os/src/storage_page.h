/*
 * The settings' storage page (the owner, 2026-12-04): what the storage holds. A bar across the whole drive split by
 * what uses it, then a list (orange scrolls, as every list) of each part in MB: what is used and by which kind of file,
 * free, bad blocks, the total. ADR 0011: the platform says only total, free, bad and the reserve
 * (jim_hal_storage_info); the host walks the files by kind (os.c); this file puts them together and draws them.
 * Private to core/os; off the audio path.
 */
#ifndef JIM_OS_STORAGE_PAGE_H
#define JIM_OS_STORAGE_PAGE_H

#include <stdint.h>

#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/ui.h"

/* JimOS's files by kind, from the store's listing: samples/, sounds/ (the presets), album/, live/ (the setup). */
typedef struct jim_storage_use {
    uint32_t samples, sounds, album, setup;
} jim_storage_use;

/* The parts of the bar, in its order (left to right). */
enum {
    JIM_STORAGE_SAMPLES, /* by kind */
    JIM_STORAGE_SOUNDS,
    JIM_STORAGE_ALBUM,
    JIM_STORAGE_SETUP,
    JIM_STORAGE_OTHER,   /* every other file, and old copies until reclaimed */
    JIM_STORAGE_FREE,
    JIM_STORAGE_BAD,
    JIM_STORAGE_PARTS
};

enum { JIM_STORAGE_NONE, JIM_STORAGE_READING, JIM_STORAGE_READY };

typedef struct jim_storage_view {
    int state, simulated;
    uint32_t whole;                    /* what the bar spans: the drive, bad blocks included */
    uint32_t parts[JIM_STORAGE_PARTS]; /* bytes; they add up to `whole` */
    uint32_t reserve;                  /* of the free part, kept for TE-BOOT's installer */
} jim_storage_view;

/* The page's numbers from the platform's (`info`; null: no storage) and the walk's: the used part is what isn't free;
 * its kinds are their files' sizes and "other" the rest. */
void jim_storage_view_of(const jim_storage_info *info, const jim_storage_use *use, jim_storage_view *out);

/* "495.5 MB", "0.1 MB", "<0.1 MB", "0 MB": bytes in MB (2^20), a tenth. */
void jim_storage_format_mb(uint32_t bytes, char *out, int max);

/* The list's rows. */
enum {
    JIM_STORAGE_ROW_USED,  /* all that is used */
    JIM_STORAGE_ROW_PART,  /* a part of the bar (`part`): the kinds, free, bad blocks */
    JIM_STORAGE_ROW_TOTAL
};
typedef struct jim_storage_row {
    int kind, part; /* part: its swatch's part, or -1 */
    int indent;
    char name[24];
    char key[JIM_UI_NAME_MAX]; /* recorded as "storage.<key>" */
    char value[16];
} jim_storage_row;
/* How many rows; row `index` (0 or -1 past the end). */
int jim_storage_page_rows(const jim_storage_view *view);
int jim_storage_page_row(const jim_storage_view *view, int index, jim_storage_row *out);

/* The page into `c`, inside the safe area above the bottom bar (the caller draws the bar), `selected` the row
 * orange's marker is on. Records "storage" (the state: "none", "reading", "ready"), and when ready "storage.rows" (the
 * count), "storage.selected" (its name), "storage.<key>" for each row shown (keys: used, samples, sounds, album,
 * setup, other, free, bad, total) and "storage.bar.<part>" for each part of the bar (samples, sounds, album, setup,
 * other, free, bad), its width in pixels. */
void jim_storage_page_draw(const jim_canvas *c, const jim_storage_view *view, int selected);

/* Help for the page (after its title, the caller's): the controls, then what the parts are. `line` holds the text of
 * one of them (the reserve's size). Returns the number of hints written, at most `max`. */
int jim_storage_page_hints(const jim_storage_view *view, jim_ui_hint *hints, int max, char *line, int line_max);

/* Disk mode's page (docs/further-reading/plans/disk-mode.md): what the computer has done, and how to leave. `asked`: a mode key was
 * pressed before the computer ejected (press again to leave anyway). */
void jim_disk_page_draw(const jim_canvas *c, const jim_disk_info *info, int asked);
int jim_disk_page_hints(const jim_disk_info *info, jim_ui_hint *hints, int max);

#endif
