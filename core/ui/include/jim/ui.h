/*
 * The UI kit (docs/plans/ui-kit.md): the widgets, layout and theme every
 * JimOS screen is built from, so modules look and behave alike.
 *
 * Every widget records what it drew (name, value as shown, bounds) in the
 * frame's record, read back with jim_ui_count/jim_ui_item/jim_ui_find: that
 * is what `jimos ui --json` and the simulator's `expect ui` see. A screen
 * starts a frame with jim_ui_begin, then draws widgets.
 *
 * Early: the widgets the first shell needs. More come with M4.
 */
#ifndef JIM_UI_H
#define JIM_UI_H

#include <stdint.h>

#include "jim/gfx.h"
#include "jim/input.h"

/* Theme. The encoders' colours mean position: blue first, orange last. */
jim_rgb565 jim_ui_encoder_colour(jim_encoder encoder);
#define JIM_UI_TEXT JIM_WHITE
#define JIM_UI_DIM JIM_GREY
#define JIM_UI_LINE JIM_DARK
#define JIM_UI_ACCENT JIM_YELLOW

/* Layout: the regions every screen shares. */
#define JIM_UI_MARGIN 6
#define JIM_UI_HEADER_H 25 /* the header, its rule included */
#define JIM_UI_STATUS_H 14 /* the status line at the bottom */

/* The record. */
#define JIM_UI_NAME_MAX 32
#define JIM_UI_VALUE_MAX 48
#define JIM_UI_MAX_ITEMS 64

typedef struct jim_ui_item {
    char name[JIM_UI_NAME_MAX];   /* dotted: "header.mode", "encoder.blue", "help" */
    char value[JIM_UI_VALUE_MAX]; /* as shown */
    int16_t x, y, w, h;
} jim_ui_item;

void jim_ui_begin(void);
/* Records an item; widgets call it, and so can a module for something it draws itself. Long names and values
 * are cut; items past JIM_UI_MAX_ITEMS are dropped. */
void jim_ui_note(const char *name, const char *value, int x, int y, int w, int h);
int jim_ui_count(void);
const jim_ui_item *jim_ui_item_at(int index);
const jim_ui_item *jim_ui_find(const char *name); /* or 0 */

/* Widgets. */

/* The header: `title` on the left, `mode` on the right in the accent colour, and the rule under them.
 * Records "header.title" and "header.mode". */
void jim_ui_header(const jim_canvas *c, const char *title, const char *mode);

/* A vertical bar for an encoder's value (0..max) in the encoder's colour, with the value under it, centred in
 * the column x..x+w, from y to y+h. Records "encoder.<colour>" with the value. */
void jim_ui_encoder_bar(const jim_canvas *c, jim_encoder encoder, int x, int y, int w, int h, int value, int max);

/* The status line along the bottom. Records "status". */
void jim_ui_status(const jim_canvas *c, const char *text);

/* The help overlay: a title and up to 8 lines, over the body. Records "help" with the title. */
void jim_ui_help(const jim_canvas *c, const char *title, const char *const *lines, int count);

#endif
