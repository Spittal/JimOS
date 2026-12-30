/*
 * The UI kit (issue #30): the widgets, layout and theme every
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
/* The whole screen, 0, 0, width, height (the shell sets it at start): for a page that measures the safe area. */
void jim_ui_set_screen(int width, int height);
jim_rect jim_ui_screen(void);
/* 1 if the item lies wholly inside the safe area. */
int jim_ui_item_visible(const jim_ui_item *item);

/* A track's colour (the multitrack's lanes, the mixer's strips: the owner, 2026-12-04), 0-7, round again past 8. */
jim_rgb565 jim_ui_track_colour(unsigned track);
/* A meter's length for a peak (16-bit, 0-32767): -48 dB to 0 dB across `span` pixels, 6 dB a doubling of the peak, linear
 * within it (the tape's record meter, the mixer's). */
int jim_ui_meter_db(int32_t peak, int span);

/* Layout: the regions every screen shares, inside the safe area. */
#define JIM_UI_MARGIN 6
#define JIM_UI_ABOVE_BAR 10 /* the gap kept clear above the bottom bar (the owner, 2026-12-01) */
#define JIM_UI_BAR_H 11 /* the bottom bar, its rule included (the owner, 2026-12-01: no top bar; the bezel's lip
                          * hides the screen's bottom edge from most angles, so only what isn't critical goes there) */


void jim_ui_begin(void);
/* Whether widgets record what they draw (on by default). The unit turns it off (E87): it draws the scene once per
 * tile and nothing there reads the record, which was a string copy per widget per tile. */
void jim_ui_set_recording(int on);
/* Records an item; widgets call it, and so can a module for something it draws itself. Long names and values
 * are cut; items past JIM_UI_MAX_ITEMS are dropped. */
void jim_ui_note(const char *name, const char *value, int x, int y, int w, int h);

/* The JimOS logo (the owner's face, then "JimOS"; tools/gen_logo.py) with its top left at (x, y), in one colour.
 * Not recorded: the caller notes what it means. */
#define JIM_UI_LOGO_W 137
#define JIM_UI_LOGO_H 36
void jim_ui_logo(const jim_canvas *c, int x, int y, jim_rgb565 colour);
/* The logo's pieces (the start screen animates them): the face, then each letter of "JimOS", as the box around its
 * pixels in the logo's coordinates. jim_ui_logo_part draws the logo's pixels inside `part` (logo coordinates), each
 * where jim_ui_logo would put it with its top left at (x, y). */
#define JIM_UI_LOGO_PIECES 6
extern const jim_rect jim_ui_logo_pieces[JIM_UI_LOGO_PIECES];
void jim_ui_logo_part(const jim_canvas *c, int x, int y, jim_rect part, jim_rgb565 colour);
int jim_ui_count(void);
const jim_ui_item *jim_ui_item_at(int index);
const jim_ui_item *jim_ui_find(const char *name); /* or 0 */

/* Widgets. */

/* A list (the settings page; the model for every list view, the owner, 2026-12-01): rows of a name and a value,
 * scrolled so `selected` shows, which is highlighted with an orange marker (orange scrolls every list) and its value in the orange
 * encoder's colour (orange edits). A row with no value opens something: a small orange arrow pointing right where
 * its value would be (an orange click opens it). Draws inside the safe area above the bottom bar. Records "list.selected"
 * (its name), "list.value" (its value), "list.rows" (the count) and "row.N" (each shown row's name).
 * jim_ui_list_marked: the same, with marks per row (or null): JIM_UI_MARK_CLICK(e), a row a click of encoder e acts on
 * (the owner, 2026-12-20: every list's actions say so, a turn being what a list expects): while it is the selected row,
 * help's click icon in e's colour at its right end, its value left of it; a row with no value and a click shows no
 * arrow (it does something, it opens nothing). Recorded as "list.press" (the row's name). */
typedef struct jim_ui_row {
    const char *name;
    const char *value; /* null or "": a row that opens something (drawn as an orange arrow; "list.value" records ">") */
    /* E100: small bars, one per encoder that turns something on this row: green, white, orange (the encoder's colour,
     * filled to the value), left of the value or the arrow. Each 1 + the value (0..100), or 0 for no bar. The
     * selected row's are recorded as "list.green", "list.white", "list.orange". */
    uint8_t bars[3];
} jim_ui_row;
void jim_ui_list(const jim_canvas *c, const jim_ui_row *rows, int row_count, int selected);
void jim_ui_list_marked(const jim_canvas *c, const jim_ui_row *rows, int row_count, int selected, const uint8_t *marks);
/* A modal box over the page, help's (the owner, 2026-12-20): black, a white frame inside the safe area above the bottom
 * bar, `title` small at its top and a rule under it. The room below the rule. */
jim_rect jim_ui_modal(const jim_canvas *c, const char *title);
/* A list in a modal box (the history, issue #127): anchored to the bottom, so the last row (the newest) sits at the
 * bottom and the list is read upwards; with fewer rows than fit they sit at the bottom. Records "modal" (the title)
 * and the rows as jim_ui_list. */
void jim_ui_modal_list(const jim_canvas *c, const char *title, const jim_ui_row *rows, int row_count, int selected);
/* Two lists side by side (the preset browser, issue #41; the owner, 2026-12-02; the effects and modulators
 * lists on "add new", 2026-12-03): the left one narrow (2/5, wider for a long name, at most half; an
 * engine), the right one wide (its presets). `active` (0 left, 1 right) is the one orange scrolls: its selected row is
 * highlighted with the orange marker; the other's selected row stays highlighted, without it, and its text dim. The left
 * column's selected row has the orange arrow (an orange click enters the right one). Each column scrolls on its own so
 * its selected row shows. Marks per row: JIM_UI_MARK_CURRENT, a small yellow dot (what is loaded now);
 * JIM_UI_MARK_USER, a small hollow square (the user's own, not built in); JIM_UI_MARK_BUSY, loading: a small spinner
 * after the name, turning by jim_ui_time() (it keeps frames coming: jim_ui_animated), recorded as "left.busy" or
 * "right.busy" (the row's name); JIM_UI_MARK_CLICK(e), a row a click of encoder e acts on: while it is the selected
 * row of the active column, help's click icon in e's colour at its right end (one for each encoder marked), unless it
 * is busy too, recorded as "left.press" or "right.press" (the row's name).
 * Records "columns.active" ("left" or "right"),
 * "left.rows", "right.rows", "left.selected", "right.selected", "left.N" and "right.N" (each shown row's name),
 * "right.current" (the right row marked current, if shown) and "right.user" ("yes" or "no", for the selected row). */
#define JIM_UI_MARK_CURRENT 0x1u
#define JIM_UI_MARK_USER 0x2u
#define JIM_UI_MARK_BUSY 0x4u
#define JIM_UI_MARK_CLICK(encoder) ((uint8_t)(0x10u << (encoder))) /* JIM_ENCODER_1..4: bits 4-7 */
#define JIM_UI_MARK_CLICKS 0xF0u
typedef struct jim_ui_column {
    const char *const *names;
    const uint8_t *marks; /* per row (JIM_UI_MARK_*), or null */
    int count;
    int selected;
} jim_ui_column;
void jim_ui_columns(const jim_canvas *c, const jim_ui_column *left, const jim_ui_column *right, int active);
/* A small arrow, 4 x 7 pixels, (x, y) its top left: pointing right (`right`: an orange click opens) or left (a blue click
 * goes back), in `colour`. */
void jim_ui_arrow(const jim_canvas *c, int x, int y, int right, jim_rgb565 colour);
/* Where a page of several is (the owner, 2026-12-14): a short bar for each page, the one shown white, the others dim,
 * a blue arrow before them when a blue click goes back and an orange one after when an orange click goes on. Drawn
 * right-aligned to x1, its top at y, 7 pixels high; nothing for one page. The page's `name` (or none) shows before
 * them for a second after `switched_ms` (jim_ui_time() when the page changed), then fades (the owner: the picture
 * runs under it). Records "ui.pages" ("2 of 4"). */
void jim_ui_pages(const jim_canvas *c, int x1, int y, int count, int at, const char *name, uint32_t switched_ms);

/* The bottom bar, along the bottom of the safe area, small and dim: breadcrumbs on the left ("synth / gears") and the
 * battery's percent on the right ("94%"; nothing when `percent` is negative), then a lightning bolt while the unit is
 * plugged in (the owner, 2026-12-29; `power`, below): still, or filling up again and again while the battery charges
 * (recorded as "bar.power": "plugged in", "charging"). With `back`, a small
 * blue arrow pointing left before the crumbs: a blue click goes back (the owner, 2026-12-01). Records "bar.mode" (the
 * first crumb), "bar.crumbs" (all of them), "bar.back" and "bar.battery". `status`, if not null or empty, is shown
 * before the battery, brighter ("mic in"), and recorded as "bar.status". */
#define JIM_UI_POWER_CHARGING 1 /* `power`: plugged in and charging; 0 (or less): on the battery, or not known */
#define JIM_UI_POWER_PLUGGED 2  /* plugged in, not charging (full) */
void jim_ui_bar(const jim_canvas *c, const char *mode, const char *place, int percent, int power, int back,
                const char *status);
/* The audio's load for the bottom bar (the owner, 2026-12-03): per mille of the audio time, or -1 (not measured: no
 * meter). jim_ui_bar draws it as a small bar left of the battery, filled to the load: dim, yellow from
 * JIM_UI_LOAD_BUSY, red from JIM_UI_LOAD_HIGH (where the core refuses to add an effect). Records "bar.cpu" ("12%"). */
#define JIM_UI_LOAD_BUSY 600
#define JIM_UI_LOAD_HIGH 800
#define JIM_UI_LOAD_W 16
void jim_ui_set_load(int per_mille);

/*
 * Blocks: the default look (the owner, 2026-12-07; issue #30, "Blocks"). One block is one encoder's
 * control, drawn as the metronome's cards were: a strip of the encoder's colour along its top, its label small and
 * dim, its value large in the encoder's colour, and a gauge along its bottom (a bar, a slider, dots...). Four make a
 * row, blue to orange. A page is two rows, each half the space above the bottom bar:
 *   - with a picture (a module's visual): the picture on top, the encoders' blocks below, the shift layer's in their
 *     place while shift is held;
 *   - without one: the encoders' blocks on top and the shift layer's below, dim until shift is held, when the two
 *     swap: the shift row lit, the top one dim.
 */
typedef enum jim_ui_gauge {
    JIM_UI_GAUGE_NONE,
    JIM_UI_GAUGE_BAR,    /* a bar filled to `at` of `of` */
    JIM_UI_GAUGE_CENTRE, /* a bar filled from its middle to `at` of `of` (the middle none: a depth, a groove) */
    JIM_UI_GAUGE_SLIDER, /* a line with a mark at `at` of `of` (a tempo) */
    JIM_UI_GAUGE_DOTS,   /* `of` dots, the first `at` lit (a count: the beats in a bar) */
    JIM_UI_GAUGE_PICK,   /* `of` dots, the `at`-th (from 0) lit (a choice); a slider when they don't fit */
    JIM_UI_GAUGE_STAIRS, /* ten rising steps, lit to `at` of `of` (a level) */
    JIM_UI_GAUGE_TEXT,   /* `note`, a line of small text (the groove's name) */
} jim_ui_gauge;
typedef struct jim_ui_block {
    const char *label;  /* null: an empty block (the encoder does nothing here): its colour, faint, and nothing else */
    const char *value;  /* as shown; large, or small when it doesn't fit large */
    uint8_t gauge;      /* jim_ui_gauge */
    int16_t at, of;
    const char *note;   /* JIM_UI_GAUGE_TEXT's line */
    const char *record; /* the record's name for the value (the label goes in "<record>.label"); null: none */
} jim_ui_block;
/* A block in x0..x1, y0..y1, in `encoder`'s colour; `dim`: the layer the encoders don't reach now. */
void jim_ui_block_draw(const jim_canvas *c, int x0, int y0, int x1, int y1, jim_encoder encoder, const jim_ui_block *b,
                       int dim);
#define JIM_UI_BLOCK_GAP 4
/* A page of blocks (above). `primary` the encoders' four, `shifted` the shift layer's (null: none, every block of
 * that row empty); `shift` whether shift is held; `visual` whether the page has a picture. Returns where the picture
 * goes (empty, y1 == y0, without one). Records "blocks" ("main" or "shift": the row the encoders reach) and each
 * block's `record`. */
jim_rect jim_ui_blocks(const jim_canvas *c, const jim_ui_block primary[4], const jim_ui_block *shifted, int shift,
                       int visual);

/* E212: a scrolling min/max waveform (the input pages' top row): a ring of `ring` columns (a power of two) of peaks,
 * `lo` and `hi` (Q15: each column's lowest and highest sample), drawn oldest first from `first` (mod `ring`) across
 * x0..x1, a bar a column around a faint middle line, in y0..y1, in `colour` (the gain encoder's). Plain peaks, so the
 * kit needs nothing from the DSP (a module fills them with jim/dsp/scope.h). Records "scope" (the largest peak shown,
 * percent of full scale). */
void jim_ui_scope(const jim_canvas *c, int x0, int y0, int x1, int y1, const int16_t *lo, const int16_t *hi,
                  unsigned ring, unsigned first, jim_rgb565 colour);

/* The help overlay: a title and up to 8 lines, over the body (between the header and the status line). Records
 * "help" with the title. */
void jim_ui_help(const jim_canvas *c, const char *title, const char *const *lines, int count);

/* E100: help drawn with icons rather than words for the controls (the owner, 2026-12-02). An encoder's icon is a small
 * disc in its colour, 13 x 13 pixels centred on (cx, cy): turned, two arrows run round it; pressed (a click), rays come
 * off it, like a sun. Shift is an up arrow. */
void jim_ui_icon(const jim_canvas *c, int cx, int cy, jim_encoder encoder, int press);
/* The icons move (the owner): a turn's arrows go round, a click's rays burst. The shell sets the time (ms) before each
 * frame, the same for every part of it. Every icon drawn marks the frame as moving: jim_ui_animated() says whether the
 * frames since the last jim_ui_set_time drew any, and the shell keeps drawing frames while they do (E104: every icon
 * moves, wherever it is). */
void jim_ui_set_time(uint32_t ms);
int jim_ui_animated(void);
/* The time the shell last set (ms): the frame's, for a page's own motion (a utility's; docs/drawing.md 7: time, never
 * frames). The shell sets it before a utility's idle() and before each frame is drawn. */
uint32_t jim_ui_time(void);
void jim_ui_icon_shift(const jim_canvas *c, int cx, int cy);

/* E104: the keys' icons (the owner, 2026-12-02: every button an icon, never "T3"): a key cap, 9 x 11 pixels centred on
 * (cx, cy), with the key's mark, and rays bursting off it like an encoder's click. The T keys show their number; the
 * tape's keys their marks (in, out and loop in green; the tape tricks in orange). */
typedef enum jim_ui_key {
    JIM_UI_KEY_NONE,
    JIM_UI_KEY_T1, JIM_UI_KEY_T2, JIM_UI_KEY_T3, JIM_UI_KEY_T4,
    JIM_UI_KEY_IN, JIM_UI_KEY_OUT, JIM_UI_KEY_LOOP,                     /* number keys 1-3 */
    JIM_UI_KEY_TRICK_TAPE, JIM_UI_KEY_TRICK_REVERSE, JIM_UI_KEY_TRICK_DOTS, /* 4-6: the tape tricks */
    JIM_UI_KEY_M1, JIM_UI_KEY_M2,                                       /* 7, 8 */
    JIM_UI_KEY_LIFT, JIM_UI_KEY_DROP, JIM_UI_KEY_SPLIT,
    JIM_UI_KEY_REC, JIM_UI_KEY_PLAY, JIM_UI_KEY_STOP, JIM_UI_KEY_LEFT, JIM_UI_KEY_RIGHT,
    JIM_UI_KEY_MIC, JIM_UI_KEY_SEQ,
    JIM_UI_KEY_SYNTH, JIM_UI_KEY_DRUM, JIM_UI_KEY_TAPE, JIM_UI_KEY_MIXER,
    JIM_UI_KEY_HELP,
    JIM_UI_KEY_LINE,   /* not keys: the input's sources (shift + mic), a jack plug */
    JIM_UI_KEY_MODULE, /* and an input module (the library): a folder */
    JIM_UI_KEY_COM,    /* the COM key (the recorders): a record */
    JIM_UI_KEY_BOUNCE, /* the tape's states: a bounce (out to in), an arrow turning back */
    JIM_UI_KEY_COUNT_IN, /* and the count-in, a metronome */
    JIM_UI_KEY_TEMPO,    /* the tempo key (E336): the same metronome */
    JIM_UI_KEY_COUNT
} jim_ui_key;
void jim_ui_key_icon(const jim_canvas *c, int cx, int cy, jim_ui_key key);
/* A key's mark alone, no cap, `scale` times its 5 x 7 pixels, its top left at (x, y), in `colour` (a status icon: the
 * tape's transport lit or dim). Not recorded, and it doesn't move. */
void jim_ui_mark(const jim_canvas *c, int x, int y, jim_ui_key key, int scale, jim_rgb565 colour);
/* The same stretched to `w` x `h` pixels (nearest pixel of the 5 x 7: an icon between the whole scales). */
void jim_ui_mark_sized(const jim_canvas *c, int x, int y, jim_ui_key key, int w, int h, jim_rgb565 colour);

typedef struct jim_ui_hint {
    uint8_t shift;       /* 1: with shift held (its arrow first) */
    int8_t encoder;      /* a jim_encoder, or -1: a key (below), or a line of text */
    uint8_t press;       /* an encoder's: 1 a click, 0 a turn */
    uint8_t key;         /* a jim_ui_key when encoder is -1; JIM_UI_KEY_NONE: a line of text */
    const char *text;    /* what it does: a word or two; null or "": nothing without shift */
    const char *shifted; /* what the same control does with shift held, on the same line; null: nothing */
} jim_ui_hint;
/* A line of help for an encoder's turn (press 0) or click (press 1), a key, or a note (text only). */
static inline jim_ui_hint jim_ui_enc_hint(jim_encoder encoder, int press, const char *text, const char *shifted)
{
    return (jim_ui_hint){ 0, (int8_t)encoder, (uint8_t)press, JIM_UI_KEY_NONE, text, shifted };
}
static inline jim_ui_hint jim_ui_key_hint(jim_ui_key key, const char *text, const char *shifted)
{
    return (jim_ui_hint){ 0, -1, 0, (uint8_t)key, text, shifted };
}
static inline jim_ui_hint jim_ui_note_hint(const char *text)
{
    return (jim_ui_hint){ 0, -1, 0, JIM_UI_KEY_NONE, text, 0 };
}
/* A help pop-up as jim_ui_help (the help conventions: issue #30): the title small at the top, a line per
 * control, its icon then its text, its shift variant after it on the same line; the T keys in a row along the bottom
 * (the keys sit below the screen: "1: sound", shift's below). Lines that don't fit scroll: `scroll` is the first shown
 * (clamped), and an orange turn icon at the top right says so (the shell scrolls with orange, as every list). Records "help" (the title),
 * "help.scroll" ("first/most") when it scrolls, and "hint.N" for each line shown, for example "orange click: open it |
 * shift: delete it", "1: sound", "lift: lift take | shift: lift all tracks". */
void jim_ui_hints(const jim_canvas *c, const char *title, const jim_ui_hint *hints, int count, int scroll);
/* The most `scroll` can be for the help drawn last: 0 if it all fits. */
int jim_ui_hints_scroll_max(void);

/* An empty page (the owner, 2026-12-02: "no effect"): `title` large in the middle, each hint centred on a line below
 * it (its icon, then its words in the control's colour), and T-key hints above their keys along the bottom, lined up
 * with help's. Records "empty" (the title) and "empty.hint.N" as jim_ui_hints records "hint.N". */
void jim_ui_empty(const jim_canvas *c, const char *title, const jim_ui_hint *hints, int count);
/* Asking before something is deleted (the effects and modulators lists, the browser's presets; the owner, E100): a
 * pop-up titled "delete <name>?", a blue click keeps it, an orange click deletes it, any other key keeps it. Records
 * "confirm" (the title) and its hints as jim_ui_hints. The caller answers the keys. */
void jim_ui_confirm(const jim_canvas *c, const char *name);
/* The same pop-up for another action (issue #85: "overwrite <name>?"): titled "<verb> <name>?", an orange click
 * "<verb> it". jim_ui_confirm is jim_ui_ask with "delete". */
void jim_ui_ask(const jim_canvas *c, const char *verb, const char *name);
/* A list's cursor moved `delta` rows, kept on one of `count` rows (0 when there are none): every list scrolls so. */
static inline int jim_ui_scroll(int at, int delta, int count)
{
    const int to = at + delta;
    return count < 1 || to < 0 ? 0 : to >= count ? count - 1 : to;
}
/* Shown big in the middle of the page for a moment, over whatever is there: one pop-up for every such moment, the
 * shell's (the octave as the arrows move it, the OP-1's) and a module's (the tape's zoom); the owner, 2026-12-03 and
 * 2026-12-04. `label` small at the top; then `value` large; or, with no value, a row of `count` marks (jim_ui_key's,
 * drawn three times their size, no cap), the `chosen` one bright in a frame, the others dim, and `name` below them.
 * In a black box with a frame. Records `record` (the value, or the name) and, with marks, "<record>.N" (each mark's
 * name). A caller shows it for about a second (JIM_UI_POPUP_MS) after what it shows changed. */
#define JIM_UI_POPUP_MS 1000u
typedef struct jim_ui_popup {
    const char *label;
    const char *value;       /* large; null: the marks and `name` */
    const jim_ui_key *marks;
    int count, chosen;
    const char *name;
} jim_ui_popup;
void jim_ui_big(const jim_canvas *c, const jim_ui_popup *p, const char *record);

/* Text entry (E355; the owner, 2026-12-10): a name typed with the encoders and the arrow keys, first used to name a
 * preset as it is saved. The caller keeps a jim_ui_text, starts it with jim_ui_text_begin, gives it the keys while it
 * is shown (jim_ui_text_input) and draws it (jim_ui_text_draw); its help lines come from jim_ui_text_hints.
 *   - a flashing cursor on a character cell (the cell after the last when it is at the end);
 *   - blue turned: the cell's character scrolls through the letters (JIM_UI_TEXT_LETTERS); green through the digits,
 *     then '-' and '_' (JIM_UI_TEXT_DIGITS). Names are in capitals only (E363, the owner, 2026-12-11: nothing draws
 *     small letters): the text given to begin is put in capitals. At the end, a turn adds a character (up to `max`);
 *   - left and right move the cursor; right also commits the character being chosen and moves on, and at the end makes
 *     a space;
 *   - shift + left deletes (the character being chosen, otherwise the one before the cursor), shift + right inserts a
 *     space at the cursor: the endless sequencer's own "delete last" and "insert space" (OP-1 guide, 7.4);
 *   - an orange click finishes (the name trimmed of spaces; not while it is empty), a blue click cancels (ui-kit.md:
 *     a blue click goes back).
 * Everything else (the shift key itself, the musical keys, the mode keys) is left to the caller: JIM_UI_TEXT_IGNORED. */
#define JIM_UI_TEXT_MAX 24
#define JIM_UI_TEXT_LETTERS "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
#define JIM_UI_TEXT_DIGITS "0123456789-_"
typedef struct jim_ui_text {
    char text[JIM_UI_TEXT_MAX + 1];
    uint8_t length, cursor, max;
    int8_t choosing;   /* the encoder choosing the cursor's character (a jim_encoder), or -1 */
    uint32_t moved_ms; /* jim_ui_time() at the last key: the cursor flashes from there, lit first */
} jim_ui_text;
enum { JIM_UI_TEXT_IGNORED, JIM_UI_TEXT_USED, JIM_UI_TEXT_DONE, JIM_UI_TEXT_CANCEL };
/* Starts with `text` (cut to `max`, at most JIM_UI_TEXT_MAX), the cursor after its last character. */
void jim_ui_text_begin(jim_ui_text *t, const char *text, int max);
/* One event: JIM_UI_TEXT_IGNORED (not the entry's), _USED, _DONE (t->text is the name) or _CANCEL. */
int jim_ui_text_input(jim_ui_text *t, const jim_input *event, int shift);
/* The page above the bottom bar: `title` small at the top, the text large in the middle, the cursor under its cell, flashing (every 512 ms, lit after each key), in the colour of
 * the encoder choosing (white when none); dim marks for the cells left. Records "text" (the text), "text.title",
 * "text.cursor" (the cell, from 0), "text.choosing" ("blue", "green" or "none") and "text.lit" ("yes" or "no"), and
 * keeps frames coming while it is shown (jim_ui_animated). */
void jim_ui_text_draw(const jim_canvas *c, const jim_ui_text *t, const char *title);
/* Its help lines into `out` (JIM_UI_TEXT_HINTS of them), `done` what the orange click does ("save it"): the count. */
#define JIM_UI_TEXT_HINTS 7
int jim_ui_text_hints(jim_ui_hint out[JIM_UI_TEXT_HINTS], const char *done);

#endif
