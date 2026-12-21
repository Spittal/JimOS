/*
 * gallery: the UI kit's widget gallery (issue #112), a test utility with its own draw(). Each page shows one of the
 * kit's widgets (jim/ui.h) as a screen uses it, with its name in the bottom bar's crumbs; orange turns the pages (it
 * scrolls, as every list) and a blue click goes back, as on any utility. tests/ui/gallery.jss keeps a golden of every
 * page, and docs/ui-gallery.md shows them.
 *
 * Simulator only, never a module file for the unit: besides what modules may call, it draws the core's own widgets
 * (help, text entry, the two columns, the modal, the logo), which aren't in the export table. Each page says which.
 * The values shown are fixed, so the pages are the same on every run but for the icons' motion, which the session's
 * clock decides.
 */
#include "modules.h"

#include "jim/gfx.h"
#include "jim/path.h"
#include "jim/ui.h"

#ifndef TEST_ID
#define TEST_ID "test.gallery"
#define TEST_NAME "gallery"
#endif

typedef struct gallery_state {
    int32_t page;
} gallery_state;

/* The pages, in order: the record's "gallery" and the crumbs' name. */
enum {
    PAGE_TEXT, PAGE_BLOCKS, PAGE_PICTURE, PAGE_LIST, PAGE_COLUMNS, PAGE_MODAL, PAGE_PAGES, PAGE_SCOPE, PAGE_COLOURS,
    PAGE_ICONS, PAGE_KEYS, PAGE_MARKS, PAGE_HELP, PAGE_EMPTY, PAGE_CONFIRM, PAGE_ASK, PAGE_POPUP, PAGE_POPUP_MARKS,
    PAGE_TEXT_ENTRY, PAGE_LOGO, PAGE_COUNT
};
static const char *const page_names[PAGE_COUNT] = {
    "text", "blocks", "picture", "list", "columns", "modal", "pages", "scope", "colours", "icons", "keys", "marks",
    "help", "empty", "confirm", "ask", "pop-up", "pop-up marks", "text entry", "logo",
};

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    (void)config;
    ((gallery_state *)state)->page = 0;
}

static JIM_COLD void handle_event(void *state, const jim_event *e)
{
    gallery_state *s = state;
    if (e->type == JIM_EVENT_TURN && e->param == 3) {
        s->page = jim_ui_scroll((int)s->page, (int)e->value, PAGE_COUNT);
    }
}

/* The font: every character it has, at the sizes the kit uses. */
static JIM_COLD void page_text(const jim_canvas *c, jim_rect r)
{
    int y = r.y0 + 2;
    jim_text(c, r.x0, y, 1, "ABCDEFGHIJKLMNOPQRSTUVWXYZ", JIM_UI_TEXT);
    jim_text(c, r.x0, y += 10, 1, "0123456789 !'#%&()+,-./:<=>?_", JIM_UI_TEXT);
    jim_text(c, r.x0, y += 10, 1, "SMALL AND DIM: A LABEL, A CRUMB", JIM_UI_DIM);
    jim_text(c, r.x0, y += 14, 2, "VALUES 0.9 HZ", jim_ui_encoder_colour(JIM_ENCODER_1));
    jim_text(c, r.x0, y += 20, 2, "-6 DB  4.8 MS", jim_ui_encoder_colour(JIM_ENCODER_2));
    jim_text(c, r.x0, y += 22, 3, "BIG +12", jim_ui_encoder_colour(JIM_ENCODER_4));
    jim_ui_note("gallery.font", "5x7", r.x0, r.y0, r.x1 - r.x0, y + 21 - r.y0);
}

/* The blocks: every gauge, the encoders' row lit and the shift layer's dim below it. */
static const jim_ui_block blocks_main[4] = {
    { "level", "72", JIM_UI_GAUGE_BAR, 72, 100, 0, "block.enc1" },
    { "pan", "L20", JIM_UI_GAUGE_CENTRE, 30, 100, 0, "block.enc2" },
    { "tempo", "120", JIM_UI_GAUGE_SLIDER, 120, 240, 0, "block.enc3" },
    { "beats", "3", JIM_UI_GAUGE_DOTS, 3, 4, 0, "block.enc4" },
};
static const jim_ui_block blocks_shift[4] = {
    { "wave", "saw", JIM_UI_GAUGE_PICK, 1, 4, 0, "block.shift.enc1" },
    { "drive", "6", JIM_UI_GAUGE_STAIRS, 6, 10, 0, "block.shift.enc2" },
    { "groove", "swing", JIM_UI_GAUGE_TEXT, 0, 0, "mpc 58%", "block.shift.enc3" },
    { 0, 0, JIM_UI_GAUGE_NONE, 0, 0, 0, 0 },
};

/* A page with a picture: the module's visual on top (here three rings and a wave, paths in the encoders' colours), the
 * encoders' blocks below. */
static const jim_ui_block picture_main[4] = {
    { "size", "40", JIM_UI_GAUGE_BAR, 40, 100, 0, "block.enc1" },
    { "wave", "50", JIM_UI_GAUGE_BAR, 50, 100, 0, "block.enc2" },
    { "depth", "+30", JIM_UI_GAUGE_CENTRE, 80, 100, 0, "block.enc3" },
    { "rate", "1/4", JIM_UI_GAUGE_PICK, 2, 6, 0, "block.enc4" },
};

static JIM_COLD void page_picture(const jim_canvas *c)
{
    const jim_rect r = jim_ui_blocks(c, picture_main, 0, 0, 1);
    const int cy = (r.y0 + r.y1) / 2 * JIM_SUB;
    const int cx = (r.x0 + 60) * JIM_SUB;
    jim_path p;
    for (int i = 0; i < 3; i++) {
        jim_path_begin(&p, 0, 0);
        jim_circle(&p, cx, cy, (8 + 7 * i) * JIM_SUB);
        jim_stroke(c, &p, &JIM_STYLE(jim_ui_encoder_colour(JIM_ENCODER_1)));
    }
    jim_path_begin(&p, 0, 0);
    const int x0 = r.x0 + 110, x1 = r.x1 - 20;
    jim_move(&p, x0 * JIM_SUB, cy);
    for (int x = x0; x < x1; x += 20) {
        jim_curve_to(&p, (x + 5) * JIM_SUB, cy - 18 * JIM_SUB, (x + 5) * JIM_SUB, cy - 18 * JIM_SUB, (x + 10) * JIM_SUB, cy);
        jim_curve_to(&p, (x + 15) * JIM_SUB, cy + 18 * JIM_SUB, (x + 15) * JIM_SUB, cy + 18 * JIM_SUB, (x + 20) * JIM_SUB,
                     cy);
    }
    jim_stroke(c, &p, &JIM_STYLE(jim_ui_encoder_colour(JIM_ENCODER_2)));
    jim_ui_note("gallery.picture", "rings and a wave", r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0);
}

/* A list: values, a row that opens something, a row's bars, a row a click acts on. */
static const jim_ui_row list_rows[] = {
    { "screen timeout", "10 min", { 0, 0, 0 } },
    { "drive", "", { 0, 41, 71 } },
    { "brightness", "80%", { 0, 0, 81 } },
    { "utilities", "", { 0, 0, 0 } },
    { "undo history", "", { 0, 0, 0 } },
    { "about", "0.3.1", { 0, 0, 0 } },
};
static const uint8_t list_marks[] = { 0, 0, 0, 0, JIM_UI_MARK_CLICK(JIM_ENCODER_3), 0 };

/* Two columns: engines on the left, their presets on the right (the browser's). */
static const char *const engine_names[] = { "gears", "bricks", "moon", "fabric", "sink" };
static const char *const preset_names[] = { "save new preset", "glass", "low hum", "my lead", "bell", "drone" };
static const uint8_t preset_marks[] = { 0, JIM_UI_MARK_CURRENT, 0, JIM_UI_MARK_USER | JIM_UI_MARK_CLICK(JIM_ENCODER_2), 0,
                                        0 };

/* The modal list: read upwards, the newest at the bottom (the history). */
static const jim_ui_row modal_rows[] = {
    { "drive on", " ", { 0, 0, 0 } },
    { "tempo 120", " ", { 0, 0, 0 } },
    { "track 2 lifted", " ", { 0, 0, 0 } },
    { "preset glass", "undone", { 0, 0, 0 } },
};

/* Where a page of several is, and the two arrows. */
static JIM_COLD void page_pages(const jim_canvas *c, jim_rect r)
{
    jim_ui_pages(c, r.x1, r.y0 + 2, 4, 1, "envelope", jim_ui_time());
    jim_text(c, r.x0, r.y0 + 2, 1, "PAGES", JIM_UI_DIM);
    jim_ui_arrow(c, r.x0, r.y0 + 40, 0, jim_ui_encoder_colour(JIM_ENCODER_1));
    jim_text(c, r.x0 + 10, r.y0 + 40, 1, "BACK: A BLUE CLICK", JIM_UI_DIM);
    jim_ui_arrow(c, r.x0, r.y0 + 56, 1, jim_ui_encoder_colour(JIM_ENCODER_4));
    jim_text(c, r.x0 + 10, r.y0 + 56, 1, "OPEN: AN ORANGE CLICK", JIM_UI_DIM);
}

/* The scope: a ring of peaks, a swelling triangle wave. */
static JIM_COLD void page_scope(const jim_canvas *c, jim_rect r)
{
    static int16_t lo[64], hi[64];
    for (int i = 0; i < 64; i++) {
        const int tri = (i & 15) < 8 ? (i & 15) * 4096 : (16 - (i & 15)) * 4096; /* 0..32768 */
        const int level = (i + 1) * 512 - 1;                                       /* rising to 32767 */
        const int v = tri * (level >> 8) >> 7 >> 1;
        hi[i] = (int16_t)(v > 32767 ? 32767 : v);
        lo[i] = (int16_t)-hi[i];
    }
    jim_ui_scope(c, r.x0, r.y0 + 10, r.x1, r.y1 - 10, lo, hi, 64, 0, jim_ui_encoder_colour(JIM_ENCODER_2));
}

/* The colours: the encoders', the tracks', and the meters' lengths. */
static JIM_COLD void page_colours(const jim_canvas *c, jim_rect r)
{
    static const char *const encoders[4] = { "BLUE", "GREEN", "WHITE", "ORANGE" };
    const int w = (r.x1 - r.x0) / 4;
    for (int e = 0; e < 4; e++) {
        jim_fill(c, r.x0 + e * w, r.y0, r.x0 + e * w + w - 4, r.y0 + 14, jim_ui_encoder_colour((jim_encoder)e));
        jim_text(c, r.x0 + e * w, r.y0 + 18, 1, encoders[e], jim_ui_encoder_colour((jim_encoder)e));
    }
    const int tw = (r.x1 - r.x0) / 8;
    for (int t = 0; t < 8; t++) {
        char n[2] = { (char)('1' + t), 0 };
        jim_fill(c, r.x0 + t * tw, r.y0 + 36, r.x0 + t * tw + tw - 4, r.y0 + 48, jim_ui_track_colour((unsigned)t));
        jim_text(c, r.x0 + t * tw, r.y0 + 52, 1, n, jim_ui_track_colour((unsigned)t));
    }
    static const int32_t peaks[4] = { 32767, 16384, 4096, 256 };
    static const char *const db[4] = { "0 DB", "-6 DB", "-18 DB", "-42 DB" };
    for (int i = 0; i < 4; i++) {
        const int y = r.y0 + 68 + i * 9;
        jim_text(c, r.x0, y, 1, db[i], JIM_UI_DIM);
        jim_fill(c, r.x0 + 48, y + 1, r.x0 + 48 + jim_ui_meter_db(peaks[i], 160), y + 6,
                 jim_ui_encoder_colour(JIM_ENCODER_2));
    }
}

/* The encoders' icons, turned and clicked, and shift. */
static JIM_COLD void page_icons(const jim_canvas *c, jim_rect r)
{
    const int w = (r.x1 - r.x0) / 4;
    for (int e = 0; e < 4; e++) {
        const int cx = r.x0 + e * w + w / 2;
        jim_ui_icon(c, cx, r.y0 + 16, (jim_encoder)e, 0);
        jim_ui_icon(c, cx, r.y0 + 46, (jim_encoder)e, 1);
    }
    jim_text(c, r.x0, r.y0 + 62, 1, "TURN ABOVE, CLICK BELOW", JIM_UI_DIM);
    jim_ui_icon_shift(c, r.x0 + w / 2, r.y0 + 84);
    jim_text(c, r.x0 + w / 2 + 12, r.y0 + 81, 1, "SHIFT", JIM_UI_DIM);
}

/* Every key's icon, in jim_ui_key's order. */
static JIM_COLD void page_keys(const jim_canvas *c, jim_rect r)
{
    const int per_row = 12, dx = (r.x1 - r.x0) / per_row;
    for (int k = JIM_UI_KEY_T1; k < JIM_UI_KEY_COUNT; k++) {
        const int i = k - JIM_UI_KEY_T1;
        jim_ui_key_icon(c, r.x0 + (i % per_row) * dx + dx / 2, r.y0 + 12 + (i / per_row) * 26, (jim_ui_key)k);
    }
}

/* Keys' marks alone, at one, two and three times their size (a status icon). */
static JIM_COLD void page_marks(const jim_canvas *c, jim_rect r)
{
    static const jim_ui_key keys[] = { JIM_UI_KEY_PLAY, JIM_UI_KEY_REC, JIM_UI_KEY_STOP, JIM_UI_KEY_LOOP, JIM_UI_KEY_TEMPO };
    int x = r.x0;
    for (int scale = 1; scale <= 3; scale++) {
        for (unsigned i = 0; i < sizeof keys / sizeof keys[0]; i++) {
            jim_ui_mark(c, x, r.y0 + 10, keys[i], scale, i == 0 ? JIM_UI_TEXT : JIM_UI_DIM);
            x += 6 * scale + 4;
        }
        x += 10;
    }
    jim_ui_mark_sized(c, r.x0, r.y0 + 50, JIM_UI_KEY_MIC, 20, 20, jim_ui_encoder_colour(JIM_ENCODER_4));
    jim_text(c, r.x0 + 28, r.y0 + 57, 1, "STRETCHED TO 20 X 20", JIM_UI_DIM);
}

/* Help: a line a control, blue to orange, turn before click, shift beside; the keys; a note. */
static JIM_COLD void page_help(const jim_canvas *c)
{
    const jim_ui_hint hints[] = {
        jim_ui_enc_hint(JIM_ENCODER_1, 0, "size", "fine"),
        jim_ui_enc_hint(JIM_ENCODER_1, 1, "back", 0),
        jim_ui_enc_hint(JIM_ENCODER_2, 0, "wave", 0),
        jim_ui_enc_hint(JIM_ENCODER_3, 0, "depth", "rate"),
        jim_ui_enc_hint(JIM_ENCODER_4, 0, "scroll list", 0),
        jim_ui_enc_hint(JIM_ENCODER_4, 1, "open it", "delete it"),
        jim_ui_key_hint(JIM_UI_KEY_LIFT, "lift take", "lift all tracks"),
        jim_ui_key_hint(JIM_UI_KEY_T1, "sound", "envelope"),
        jim_ui_key_hint(JIM_UI_KEY_T2, "play", 0),
        jim_ui_key_hint(JIM_UI_KEY_T3, "effect", "list"),
        jim_ui_key_hint(JIM_UI_KEY_T4, "modulator", "list"),
        jim_ui_note_hint("a note comes last"),
    };
    jim_ui_hints(c, "gallery / help", hints, (int)(sizeof hints / sizeof hints[0]), 0);
}

static JIM_COLD void page_empty(const jim_canvas *c)
{
    const jim_ui_hint hints[] = {
        jim_ui_enc_hint(JIM_ENCODER_4, 1, "add one", 0),
        { 1, -1, 0, JIM_UI_KEY_T3, "effects list", 0 },
    };
    jim_ui_empty(c, "no effect", hints, 2);
}

static JIM_COLD void page_popup(const jim_canvas *c)
{
    const jim_ui_popup p = { "octave", "+2", 0, 0, 0, 0 };
    jim_ui_big(c, &p, "big");
}

static JIM_COLD void page_popup_marks(const jim_canvas *c)
{
    static const jim_ui_key marks[] = { JIM_UI_KEY_MIC, JIM_UI_KEY_LINE, JIM_UI_KEY_MODULE };
    const jim_ui_popup p = { "input", 0, marks, 3, 1, "line in" };
    jim_ui_big(c, &p, "big");
}

static JIM_COLD void page_text_entry(const jim_canvas *c)
{
    jim_ui_text t;
    jim_ui_text_begin(&t, "glass bell", JIM_UI_TEXT_MAX);
    t.moved_ms = jim_ui_time(); /* the cursor lit */
    jim_ui_text_draw(c, &t, "name the new preset");
}

static JIM_COLD void draw(const void *state, const struct jim_canvas *canvas)
{
    const gallery_state *s = state;
    const jim_canvas *c = canvas;
    const int page = (int)s->page;
    const jim_rect safe = jim_ui_safe();
    /* The page's room: the safe area above the bottom bar, inside the margin. */
    const jim_rect r = { safe.x0 + JIM_UI_MARGIN, safe.y0 + JIM_UI_MARGIN, safe.x1 - JIM_UI_MARGIN,
                         safe.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR };
    const jim_rect screen = jim_ui_screen();
    jim_fill(c, screen.x0, screen.y0, screen.x1, screen.y1, JIM_BLACK); /* the whole screen is this page's */
    jim_ui_note("gallery", page_names[page], 0, 0, 0, 0);
    switch (page) {
    case PAGE_TEXT: page_text(c, r); break;
    case PAGE_BLOCKS: jim_ui_blocks(c, blocks_main, blocks_shift, 0, 0); break;
    case PAGE_PICTURE: page_picture(c); break;
    case PAGE_LIST: jim_ui_list_marked(c, list_rows, 6, 4, list_marks); break;
    case PAGE_COLUMNS: {
        const jim_ui_column left = { engine_names, 0, 5, 0 };
        const jim_ui_column right = { preset_names, preset_marks, 6, 3 };
        jim_ui_columns(c, &left, &right, 1);
        break;
    }
    case PAGE_MODAL: jim_ui_modal_list(c, "history", modal_rows, 4, 3); break;
    case PAGE_PAGES: page_pages(c, r); break;
    case PAGE_SCOPE: page_scope(c, r); break;
    case PAGE_COLOURS: page_colours(c, r); break;
    case PAGE_ICONS: page_icons(c, r); break;
    case PAGE_KEYS: page_keys(c, r); break;
    case PAGE_MARKS: page_marks(c, r); break;
    case PAGE_HELP: page_help(c); break;
    case PAGE_EMPTY: page_empty(c); break;
    case PAGE_CONFIRM: jim_ui_confirm(c, "glass"); break;
    case PAGE_ASK: jim_ui_ask(c, "overwrite", "glass"); break;
    case PAGE_POPUP: page_popup(c); break;
    case PAGE_POPUP_MARKS: page_popup_marks(c); break;
    case PAGE_TEXT_ENTRY: page_text_entry(c); break;
    case PAGE_LOGO:
        jim_ui_logo(c, (safe.x0 + safe.x1 - JIM_UI_LOGO_W) / 2, (r.y0 + r.y1 - JIM_UI_LOGO_H) / 2, JIM_UI_TEXT);
        jim_ui_note("logo", "jimos", 0, 0, 0, 0);
        break;
    default: break;
    }
    jim_ui_bar(c, "gallery", page_names[page], -1, 0, 1, 0);
}

const jim_module jim_test_gallery = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_UTILITY,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(gallery_state),
    .state_align = _Alignof(gallery_state),
    .endless = 1u << 3,
    .params = { { 0, 0 }, { 0, 0 }, { 0, 0 }, { "widget", 0 } },
    .help = { "the ui kit's widgets, a page each" },
    .init = init,
    .handle_event = handle_event,
    .draw = draw,
};
