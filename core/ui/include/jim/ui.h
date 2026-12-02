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

/* The record. */
#define JIM_UI_NAME_MAX 32
#define JIM_UI_VALUE_MAX 48
#define JIM_UI_MAX_ITEMS 64

typedef struct jim_ui_item {
    char name[JIM_UI_NAME_MAX];   /* dotted: "header.mode", "encoder.enc1", "help" */
    char value[JIM_UI_VALUE_MAX]; /* as shown */
    int16_t x, y, w, h;
} jim_ui_item;

/* Theme. The encoders' colours mean position: blue first, orange last. */
jim_rgb565 jim_ui_encoder_colour(jim_encoder encoder);
#define JIM_UI_TEXT JIM_WHITE
#define JIM_UI_DIM JIM_GREY
#define JIM_UI_LINE JIM_DARK
#define JIM_UI_ACCENT JIM_YELLOW

/*
 * The safe area: the part of the canvas the user can see. A panel can drive
 * pixels its bezel covers (the Samsung panel: the right column and about the
 * bottom 15 rows, E35 and the owner's eye), like a TV's overscan. The kit lays
 * its widgets out inside it; drawing may still use the whole canvas (a
 * background, an animation running off the edge). Set by the core from what
 * the platform says (jim_os_start); until then, the canvas drawn into (set it before drawing in tiles).
 */
void jim_ui_set_safe(jim_rect safe);
jim_rect jim_ui_safe(void);
/* 1 if the item lies wholly inside the safe area. */
int jim_ui_item_visible(const jim_ui_item *item);

/* Layout: the regions every screen shares, inside the safe area. */
#define JIM_UI_MARGIN 6
#define JIM_UI_HEADER_H 25 /* the header, its rule included */
#define JIM_UI_STATUS_H 14 /* the status line at the bottom */


void jim_ui_begin(void);
/* Records an item; widgets call it, and so can a module for something it draws itself. Long names and values
 * are cut; items past JIM_UI_MAX_ITEMS are dropped. */
void jim_ui_note(const char *name, const char *value, int x, int y, int w, int h);
int jim_ui_count(void);
const jim_ui_item *jim_ui_item_at(int index);
const jim_ui_item *jim_ui_find(const char *name); /* or 0 */

/* Widgets. */

/* The header, along the top of the safe area: `title` on the left, `mode` on the right in the accent colour, and
 * the rule under them.
 * Records "header.title" and "header.mode". */
void jim_ui_header(const jim_canvas *c, const char *title, const char *mode);
/* The battery's percent in the header's middle, dim ("94%"), with a "+" while it charges (`charging` 1; E70);
 * nothing when `percent` is negative (no estimate). Records "header.battery". */
void jim_ui_header_battery(const jim_canvas *c, int percent, int charging);

/* A vertical bar for an encoder's value (0..max) in the encoder's colour, with the value under it, centred in
 * the column x..x+w, from y to y+h. Records "encoder.<name>" (encoder.enc1 ... enc4) with the value. */
void jim_ui_encoder_bar(const jim_canvas *c, jim_encoder encoder, int x, int y, int w, int h, int value, int max);
/* The same with what the encoder controls named above the bar (M4.2: a module's parameter name), dim, scale 1; the
 * bar starts below it. Also records "label.<enc>" with the name. */
void jim_ui_param_bar(const jim_canvas *c, jim_encoder encoder, int x, int y, int w, int h, int value, int max,
                      const char *label);

/* The status line along the bottom of the safe area. Records "status". */
void jim_ui_status(const jim_canvas *c, const char *text);

/* The help overlay: a title and up to 8 lines, over the body (between the header and the status line). Records
 * "help" with the title. */
void jim_ui_help(const jim_canvas *c, const char *title, const char *const *lines, int count);

#endif
