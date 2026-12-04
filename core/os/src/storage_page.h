/*
 * The settings' storage page (the owner, 2026-12-04): where the storage is and what uses it. A bar across the whole
 * area split by what uses it, then a list (orange scrolls, as every list) of each part in MB: the stock firmware's,
 * itemised (its top-level files and directories: /content, /mod, /OP1_vdk.ldr...), JimOS's by kind, free, bad blocks,
 * the total and the small-file store's use. No actions yet; a row says what it is (jim_storage_page_row), so one can
 * attach later (removing a stock item, approved by the owner as separate work).
 *
 * The platform says what it knows (jim_hal_storage_info, jim_hal_storage_item); the host walks the store for JimOS's
 * files by kind (os.c); this file puts them together and draws them. Private to core/os; off the audio path.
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

/* A stock firmware item as the platform lists it. */
typedef struct jim_storage_item {
    char name[JIM_STORAGE_ITEM_NAME];
    uint32_t bytes;
} jim_storage_item;

/* The parts of the bar, in its order (left to right). */
enum {
    JIM_STORAGE_STOCK,   /* the stock firmware's (its items together) */
    JIM_STORAGE_SAMPLES, /* JimOS's, by kind */
    JIM_STORAGE_SOUNDS,
    JIM_STORAGE_ALBUM,
    JIM_STORAGE_SETUP,
    JIM_STORAGE_OTHER,   /* JimOS's other files, and its blocks' room not holding a file (old copies until reclaimed) */
    JIM_STORAGE_FREE,
    JIM_STORAGE_BAD,
    JIM_STORAGE_PARTS
};

enum { JIM_STORAGE_NONE, JIM_STORAGE_READING, JIM_STORAGE_READY };

typedef struct jim_storage_view {
    int state, simulated, area; /* area: there is a stock area (else the small-file store alone) */
    uint32_t whole;                    /* what the bar spans: the stock area, or without one the small-file store */
    uint32_t parts[JIM_STORAGE_PARTS]; /* bytes; they add up to `whole` */
    uint32_t reserve;                  /* of the free part, kept for the stock firmware */
    uint32_t store_capacity, store_used;
    int items;                         /* the stock firmware's items, largest first; -1: not known */
    jim_storage_item item[JIM_STORAGE_ITEMS_MAX];
    uint32_t stock_rest;               /* the stock firmware's blocks beyond its items' files: old copies, checkpoint */
} jim_storage_view;

/* The page's numbers from the platform's (`info`; null: no storage; `items` of `item_count`, -1 not known) and the
 * walk's. JimOS's part is what its blocks hold (at least the files the store lists: a file not saved yet comes out of
 * the free part); its kinds are their files' sizes and "other" the rest. The album's big file (info->streamed_bytes)
 * counts as the album. */
void jim_storage_view_of(const jim_storage_info *info, const jim_storage_use *use, const jim_storage_item *items,
                         int item_count, jim_storage_view *out);

/* "495.5 MB", "0.1 MB", "<0.1 MB", "0 MB": bytes in MB (2^20), a tenth. */
void jim_storage_format_mb(uint32_t bytes, char *out, int max);

/* The list's rows. */
enum {
    JIM_STORAGE_ROW_STOCK,   /* the stock firmware, all of it */
    JIM_STORAGE_ROW_ITEM,    /* one of its items (`item`): where a remove action would attach */
    JIM_STORAGE_ROW_REST,    /* its blocks beyond its items */
    JIM_STORAGE_ROW_UNKNOWN, /* its items not known yet */
    JIM_STORAGE_ROW_JIMOS,   /* JimOS's, all of it */
    JIM_STORAGE_ROW_PART,    /* a part of the bar (`part`): JimOS's kinds, free, bad blocks */
    JIM_STORAGE_ROW_TOTAL,
    JIM_STORAGE_ROW_STORE    /* the small-file store's use */
};
typedef struct jim_storage_row {
    int kind, item, part; /* part: its swatch's part, or -1 */
    int indent;
    char name[JIM_STORAGE_ITEM_NAME + 2];
    char key[JIM_UI_NAME_MAX]; /* recorded as "storage.<key>" */
    char value[16];
} jim_storage_row;
/* How many rows; row `index` (0 or -1 past the end). */
int jim_storage_page_rows(const jim_storage_view *view);
int jim_storage_page_row(const jim_storage_view *view, int index, jim_storage_row *out);

/* The page into `c`, inside the safe area above the bottom bar (the caller draws the bar), `selected` the row
 * orange's marker is on. Records "storage" (the state: "none", "reading", "ready"), and when ready "storage.rows" (the
 * count), "storage.selected" (its name), "storage.<key>" for each row shown (keys: stock, item.<name>, stock.rest,
 * stock.items, jimos, samples, sounds, album, setup, other, free, bad, total, store) and "storage.bar.<part>" for each
 * part of the bar (stock, samples, sounds, album, setup, other, free, bad), its width in pixels. */
void jim_storage_page_draw(const jim_canvas *c, const jim_storage_view *view, int selected);

/* Help for the page (after its title, the caller's): the controls, then what the parts are. `line` holds the text of
 * one of them (the reserve's size). Returns the number of hints written, at most `max`. */
int jim_storage_page_hints(const jim_storage_view *view, jim_ui_hint *hints, int max, char *line, int line_max);

#endif
