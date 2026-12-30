#include "jim/ui.h"
#include "jim/ui_work.h"

/* E234 (ADR 0019): what drawing writes besides the canvas: the record, whether an icon moved, help's scroll. `ui` is the
 * core's own, or while an isolated module draws, a copy in its draw window (jim/ui_work.h): the module runs the kit's
 * own code in its user mode, writing only that; the core takes its records in after, each checked. */
#define ICON_DRAWN 1 /* E104: an icon: every frame moves */
#define BOLT_DRAWN 2 /* E483: the bar's bolt, charging: a frame each JIM_UI_BOLT_MS (jim_ui_bolt_moves) */
typedef struct ui_work {
    int count;
    int icons_drawn;     /* since the clock was last set: ICON_DRAWN, BOLT_DRAWN */
    int help_scroll_max; /* the most jim_ui_hints' scroll can be */
    jim_ui_item items[JIM_UI_MAX_ITEMS];
    int help_body[64], help_height[64]; /* help's lines (not on the stack: E179) */
} ui_work;
static ui_work core_ui;
static ui_work *ui = &core_ui;
static jim_rect safe = { 0, 0, 1 << 14, 1 << 14 }; /* everything, until set */
static jim_rect screen = { 0, 0, 320, 160 };        /* the OP-1's, until set */

void jim_ui_set_screen(int width, int height)
{
    screen = (jim_rect){ 0, 0, width, height };
}

jim_rect jim_ui_screen(void)
{
    return screen;
}
static int safe_set;

jim_rgb565 jim_ui_track_colour(unsigned track)
{
    static const jim_rgb565 colours[8] = {
        JIM_RGB(60, 140, 255), JIM_RGB(60, 210, 90), JIM_RGB(240, 210, 60), JIM_RGB(255, 140, 40),
        JIM_RGB(240, 90, 170), JIM_RGB(160, 110, 255), JIM_RGB(40, 200, 190), JIM_RGB(170, 220, 60),
    };
    return colours[track & 7u];
}

int jim_ui_meter_db(int32_t peak, int span)
{
    if (peak <= 128) { /* -48 dB: sixteenth 7 * 16 and below */
        return 0;
    }
    int b = 7;
    while (b < 15 && (peak >> (b + 1))) {
        b++;
    }
    const int above = (b - 7) * 16 + (int)(((peak - (1 << b)) * 16) >> b); /* sixteenths over it: 143 is 0 dB */
    /* a waveform asks for a column each, so no division (the Blackfin has none): n / 144 exactly, for n under 72,000 */
    const uint32_t n = (uint32_t)(above * span);
    return n < 72000u ? (int)((n * 58255u) >> 23) : above * span / 144;
}

void jim_ui_set_safe(jim_rect area)
{
    safe = area;
    safe_set = 1;
}

jim_rect jim_ui_safe(void)
{
    return safe;
}

int jim_ui_item_visible(const jim_ui_item *item)
{
    return item->x >= safe.x0 && item->y >= safe.y0 && item->x + item->w <= safe.x1 && item->y + item->h <= safe.y1;
}

static jim_rect area_of(const jim_canvas *c)
{
    if (!safe_set) {
        const jim_rect whole = { c->x0, c->y0, c->x0 + c->width, c->y0 + c->height };
        return whole;
    }
    return safe;
}

jim_rgb565 jim_ui_encoder_colour(jim_encoder encoder)
{
    static const jim_rgb565 colours[JIM_ENCODER_COUNT] = { JIM_RGB(40, 120, 255), JIM_RGB(40, 220, 90),
                                                           JIM_RGB(230, 230, 230), JIM_ORANGE };
    return (unsigned)encoder < JIM_ENCODER_COUNT ? colours[encoder] : JIM_UI_TEXT;
}

void jim_ui_begin(void)
{
    ui->count = 0;
}

static int recording = 1;

void jim_ui_set_recording(int on)
{
    recording = on;
}

void jim_ui_note(const char *name, const char *value, int x, int y, int w, int h)
{
    const int count = ui->count;
    if (!recording || count < 0 || count >= JIM_UI_MAX_ITEMS) {
        return;
    }
    ui->count = count + 1;
    jim_ui_item *item = &ui->items[count];
    jim_str_copy(item->name, JIM_UI_NAME_MAX, name);
    jim_str_copy(item->value, JIM_UI_VALUE_MAX, value);
    item->x = (int16_t)x;
    item->y = (int16_t)y;
    item->w = (int16_t)w;
    item->h = (int16_t)h;
}

int jim_ui_count(void)
{
    return ui->count;
}

const jim_ui_item *jim_ui_item_at(int index)
{
    return index >= 0 && index < ui->count && index < JIM_UI_MAX_ITEMS ? &ui->items[index] : 0;
}

const jim_ui_item *jim_ui_find(const char *name)
{
    for (int i = 0; i < ui->count && i < JIM_UI_MAX_ITEMS; i++) {
        if (jim_str_equal(ui->items[i].name, name)) {
            return &ui->items[i];
        }
    }
    return 0;
}

void jim_ui_arrow(const jim_canvas *c, int x, int y, int right, jim_rgb565 colour)
{
    for (int i = 0; i < 4; i++) {
        const int col = right ? x + i : x + 3 - i;
        jim_fill(c, col, y + i, col + 1, y + 7 - i, colour);
    }
}

#define PAGE_BAR 7 /* a page's bar: 7 x 2 pixels, 3 apart */
#define PAGE_GAP 3
#define PAGE_NAME_MS 1000u /* the name shown, then faded */
#define PAGE_FADE_MS 512u /* a shift, not a division (no __umulsi3_highpart on the Blackfin) */

void jim_ui_pages(const jim_canvas *c, int x1, int y, int count, int at, const char *name, uint32_t switched_ms)
{
    if (count < 2) {
        return;
    }
    at = at < 0 ? 0 : at >= count ? count - 1 : at;
    const int bars = count * PAGE_BAR + (count - 1) * PAGE_GAP;
    const int x0 = x1 - 4 - 4 - bars - 4 - 4; /* an arrow, a gap, the bars, a gap, an arrow */
    const uint32_t age = jim_ui_time() - switched_ms;
    if (name && age < PAGE_NAME_MS + PAGE_FADE_MS) {
        jim_rgb565 colour = JIM_BLACK;
        jim_blend(&colour, JIM_UI_TEXT,
                  age < PAGE_NAME_MS ? 256 : (int)((PAGE_NAME_MS + PAGE_FADE_MS - age) >> 1));
        jim_text(c, x0 - 4 - jim_text_width(1, name), y, 1, name, colour);
        ui->icons_drawn |= ICON_DRAWN; /* the frames go on while it fades */
    }
    if (at > 0) {
        jim_ui_arrow(c, x0, y, 0, jim_ui_encoder_colour(JIM_ENCODER_1));
    }
    for (int i = 0; i < count; i++) {
        const int bx = x0 + 8 + i * (PAGE_BAR + PAGE_GAP);
        jim_fill(c, bx, y + 3, bx + PAGE_BAR, y + 5, i == at ? JIM_UI_TEXT : JIM_UI_DIM);
    }
    if (at + 1 < count) {
        jim_ui_arrow(c, x1 - 4, y, 1, jim_ui_encoder_colour(JIM_ENCODER_4));
    }
    char text[12];
    int n = 0;
    text[n++] = (char)('0' + (at + 1) % 10);
    jim_str_copy(text + n, sizeof text - (unsigned)n, " of ");
    n += 4;
    text[n++] = (char)('0' + count % 10);
    text[n] = 0;
    jim_ui_note("ui.pages", text, x0, y, x1 - x0, 7);
}

#define ROW_H 15

/* JIM_UI_MARK_CLICK's icons on a selected row, (right, y) its right end and top: help's click icon for each encoder
 * marked, orange rightmost, as the encoders sit. Returns where the row's other things end. */
static int click_icons(const jim_canvas *c, uint8_t mark, int right, int y)
{
    for (int e = JIM_ENCODER_4; e >= JIM_ENCODER_1; e--) {
        if (mark & JIM_UI_MARK_CLICK(e)) {
            jim_ui_icon(c, right - 2, y + (ROW_H - 2) / 2, (jim_encoder)e, 1);
            right -= 16;
        }
    }
    return right;
}

void jim_ui_list(const jim_canvas *c, const jim_ui_row *rows, int row_count, int selected)
{
    jim_ui_list_marked(c, rows, row_count, selected, 0);
}

/* The rows of a list in r (rows from r.x0 to r.x1, from r.y0 down to r.y1). `bottom`: anchored to the bottom, as a
 * history is: rows fewer than fit sit at the bottom, and the view shows the last rows until the selected one is above
 * them. Otherwise from the top, scrolled so the selected row is the last shown. */
static void list_in(const jim_canvas *c, jim_rect r, const jim_ui_row *rows, int row_count, int selected,
                    const uint8_t *marks, int bottom)
{
    const int y0 = r.y0, y1 = r.y1;
    const int fits = (y1 - y0) / ROW_H;
    selected = selected < 0 ? 0 : selected >= row_count ? row_count - 1 : selected;
    int first = selected - fits + 1, top = y0;
    if (bottom) {
        const int last_page = row_count - fits;
        first = last_page < 0 ? 0 : selected < last_page ? selected : last_page;
        top = row_count < fits ? y0 + (fits - row_count) * ROW_H : y0;
    }
    first = first < 0 ? 0 : first;
    char n[12];
    jim_decimal(n, row_count);
    jim_ui_note("list.rows", n, r.x0, y0, r.x1 - r.x0, y1 - y0);
    for (int i = first; i < row_count && i < first + fits; i++) {
        const int y = top + (i - first) * ROW_H;
        const int x0 = r.x0, x1 = r.x1;
        if (i == selected) {
            jim_fill(c, x0, y, x1, y + ROW_H - 2, JIM_UI_LINE);
            jim_fill(c, x0, y, x0 + 3, y + ROW_H - 2, jim_ui_encoder_colour(JIM_ENCODER_4)); /* orange scrolls */
        }
        const int ty = y + (ROW_H - 2 - JIM_GLYPH_H) / 2;
        jim_text(c, x0 + 8, ty, 1, rows[i].name, i == selected ? JIM_UI_TEXT : JIM_UI_DIM);
        const jim_rgb565 value_colour = i == selected ? jim_ui_encoder_colour(JIM_ENCODER_3) : JIM_UI_DIM; /* white edits */
        int right = x1 - 10; /* where the value or the arrow starts */
        const uint8_t clicks = marks ? (uint8_t)(marks[i] & JIM_UI_MARK_CLICKS) : 0u;
        const int end = clicks && i == selected ? click_icons(c, clicks, x1 - 8, y) + 8 : x1; /* an action: its click */
        if (rows[i].value && rows[i].value[0]) {
            const int w = jim_text_width(1, rows[i].value);
            right = end - 6 - w;
            jim_text(c, right, ty, 1, rows[i].value, value_colour);
        } else if (clicks) {
            right = end - 4; /* it does something, it opens nothing: no arrow */
        } else {
            jim_ui_arrow(c, right, ty, 1, jim_ui_encoder_colour(JIM_ENCODER_4)); /* opens something: an orange click, always orange */
        }
        /* E100: the row's bars, right to left: white next to the arrow, then green, then blue (ABI 5) */
        static const char *const bar_names[3] = { "list.blue", "list.green", "list.white" };
        for (int b = 2; b >= 0; b--) {
            if (!rows[i].bars[b]) {
                continue;
            }
            const int v = rows[i].bars[b] - 1, bw = 24, bx = right - 6 - bw, by = ty + 1, bh = JIM_GLYPH_H - 2;
            const jim_rgb565 colour = jim_ui_encoder_colour((jim_encoder)(JIM_ENCODER_1 + b));
            jim_fill(c, bx, by, bx + bw, by + bh, JIM_UI_LINE);
            jim_fill(c, bx, by, bx + (bw * (v < 0 ? 0 : v > 100 ? 100 : v) + 50) / 100, by + bh,
                     i == selected ? colour : JIM_UI_DIM);
            right = bx;
            if (i == selected) {
                char vn[12];
                jim_decimal(vn, v);
                jim_ui_note(bar_names[b], vn, bx, by, bw, bh);
            }
        }
        char name[JIM_UI_NAME_MAX];
        jim_str_copy(name, JIM_UI_NAME_MAX, "row.");
        jim_decimal(n, i);
        jim_str_append(name, JIM_UI_NAME_MAX, n);
        jim_ui_note(name, rows[i].name, x0, y, x1 - x0, ROW_H - 2);
        if (i == selected) {
            jim_ui_note("list.selected", rows[i].name, x0, y, x1 - x0, ROW_H - 2);
            jim_ui_note("list.value", rows[i].value && rows[i].value[0] ? rows[i].value : ">", x0, y, x1 - x0, ROW_H - 2);
            if (clicks) {
                jim_ui_note("list.press", rows[i].name, x0, y, x1 - x0, ROW_H - 2);
            }
        }
    }
}

void jim_ui_list_marked(const jim_canvas *c, const jim_ui_row *rows, int row_count, int selected, const uint8_t *marks)
{
    const jim_rect a = area_of(c);
    const jim_rect r = { a.x0 + JIM_UI_MARGIN, a.y0 + 6, a.x1 - JIM_UI_MARGIN, a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR };
    list_in(c, r, rows, row_count, selected, marks, 0);
}

jim_rect jim_ui_modal(const jim_canvas *c, const char *title)
{
    const jim_rect a = area_of(c);
    const int x0 = a.x0 + 16, y0 = a.y0 + 6, x1 = a.x1 - 16, y1 = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR;
    jim_fill(c, x0, y0, x1, y1, JIM_BLACK);
    jim_frame(c, x0, y0, x1, y1, JIM_UI_TEXT);
    /* E104: the title small (a path overflowed at twice the size), a rule under it */
    jim_text(c, x0 + 8, y0 + 6, 1, title, JIM_UI_TEXT);
    jim_fill(c, x0 + 1, y0 + 17, x1 - 1, y0 + 18, JIM_UI_LINE);
    const jim_rect body = { x0 + 1, y0 + 20, x1 - 1, y1 - 1 };
    return body;
}

void jim_ui_modal_list(const jim_canvas *c, const char *title, const jim_ui_row *rows, int row_count, int selected)
{
    const jim_rect b = jim_ui_modal(c, title);
    const jim_rect r = { b.x0 + 4, b.y0, b.x1 - 4, b.y1 - 2 };
    jim_ui_note("modal", title, b.x0, b.y0, b.x1 - b.x0, b.y1 - b.y0);
    list_in(c, r, rows, row_count, selected, 0, 1);
}

/* JIM_UI_MARK_BUSY's spinner, 10 x 10 pixels, (x, y) its top left: eight places round a ring, a white dot (2 x 2)
 * going round clockwise a place every 128 ms (jim_ui_time) with two grey ones behind it. It moves: the frame is marked
 * as moving (jim_ui_animated), so frames keep coming while it shows. */
static void spinner(const jim_canvas *c, int x, int y)
{
    static const int8_t ring[8][2] = { { 4, 0 }, { 7, 1 }, { 8, 4 }, { 7, 7 }, { 4, 8 }, { 1, 7 }, { 0, 4 }, { 1, 1 } };
    const unsigned head = (jim_ui_time() >> 7) & 7u; /* 128 ms a place: powers of two only, no division here */
    ui->icons_drawn |= ICON_DRAWN;
    for (unsigned behind = 0; behind < 3u; behind++) {
        const unsigned i = (head - behind) & 7u;
        jim_fill(c, x + ring[i][0], y + ring[i][1], x + ring[i][0] + 2, y + ring[i][1] + 2,
                 behind ? JIM_UI_DIM : JIM_UI_TEXT);
    }
}

/* One column of jim_ui_columns, between x0 and x1; `side` "left" or "right". */
static void column(const jim_canvas *c, const jim_ui_column *col, int x0, int x1, int y0, int y1, int active,
                   int arrow, const char *side)
{
    char name[JIM_UI_NAME_MAX], n[12];
    const int fits = (y1 - y0) / ROW_H;
    const int rows = col->count < 0 ? 0 : col->count;
    const int selected = rows ? (col->selected < 0 ? 0 : col->selected >= rows ? rows - 1 : col->selected) : -1;
    int first = selected - fits + 1;
    first = first < 0 ? 0 : first;
    jim_str_copy(name, JIM_UI_NAME_MAX, side);
    jim_str_append(name, JIM_UI_NAME_MAX, ".rows");
    jim_decimal(n, rows);
    jim_ui_note(name, n, x0, y0, x1 - x0, y1 - y0);
    for (int i = first; i < rows && i < first + fits; i++) {
        const int y = y0 + (i - first) * ROW_H, ty = y + (ROW_H - 2 - JIM_GLYPH_H) / 2;
        const uint8_t mark = col->marks ? col->marks[i] : 0u;
        if (i == selected) {
            jim_fill(c, x0, y, x1, y + ROW_H - 2, JIM_UI_LINE);
            if (active) {
                jim_fill(c, x0, y, x0 + 3, y + ROW_H - 2, jim_ui_encoder_colour(JIM_ENCODER_4)); /* orange scrolls */
            }
        }
        const char *text = col->names[i] ? col->names[i] : "";
        jim_text(c, x0 + 8, ty, 1, text, i == selected && active ? JIM_UI_TEXT : JIM_UI_DIM);
        int right = x1 - 10;
        if (arrow && i == selected) {
            jim_ui_arrow(c, right, ty, 1, active ? jim_ui_encoder_colour(JIM_ENCODER_4) : JIM_UI_DIM);
            right -= 8;
        }
        const int clicks = (mark & JIM_UI_MARK_CLICKS) && !(mark & JIM_UI_MARK_BUSY) && i == selected && active;
        if (clicks) { /* a click does it: help's icon, moving; not while at work (its spinner says so) */
            right = click_icons(c, mark, right, y);
        }
        if (mark & JIM_UI_MARK_CURRENT) {
            jim_fill(c, right, ty + 2, right + 3, ty + 5, JIM_UI_ACCENT);
            right -= 7;
        }
        if (mark & JIM_UI_MARK_USER) {
            const int ux = x0 + 8 + jim_text_width(1, text) + 4;
            jim_frame(c, ux, ty + 1, ux + 4, ty + 5, JIM_UI_DIM);
        }
        if (mark & JIM_UI_MARK_BUSY) {
            spinner(c, x0 + 8 + jim_text_width(1, text) + 5, ty - 1);
        }
        jim_str_copy(name, JIM_UI_NAME_MAX, side);
        jim_str_append(name, JIM_UI_NAME_MAX, ".");
        jim_decimal(n, i);
        jim_str_append(name, JIM_UI_NAME_MAX, n);
        jim_ui_note(name, text, x0, y, x1 - x0, ROW_H - 2);
        if (i == selected) {
            jim_str_copy(name, JIM_UI_NAME_MAX, side);
            jim_str_append(name, JIM_UI_NAME_MAX, ".selected");
            jim_ui_note(name, text, x0, y, x1 - x0, ROW_H - 2);
            if (!arrow) {
                jim_ui_note("right.user", mark & JIM_UI_MARK_USER ? "yes" : "no", x0, y, x1 - x0, ROW_H - 2);
            }
        }
        if (clicks) {
            jim_str_copy(name, JIM_UI_NAME_MAX, side);
            jim_str_append(name, JIM_UI_NAME_MAX, ".press");
            jim_ui_note(name, text, x0, y, x1 - x0, ROW_H - 2);
        }
        if (mark & JIM_UI_MARK_BUSY) {
            jim_str_copy(name, JIM_UI_NAME_MAX, side);
            jim_str_append(name, JIM_UI_NAME_MAX, ".busy");
            jim_ui_note(name, text, x0, y, x1 - x0, ROW_H - 2);
        }
        if (!arrow && (mark & JIM_UI_MARK_CURRENT)) {
            jim_ui_note("right.current", text, x0, y, x1 - x0, ROW_H - 2);
        }
    }
}

void jim_ui_columns(const jim_canvas *c, const jim_ui_column *left, const jim_ui_column *right, int active)
{
    const jim_rect a = area_of(c);
    const int y0 = a.y0 + 6, y1 = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR;
    const int x0 = a.x0 + JIM_UI_MARGIN, x1 = a.x1 - JIM_UI_MARGIN;
    int split = x0 + (x1 - x0) * 2 / 5; /* the engines narrow, their presets wide */
    for (int i = 0; i < left->count; i++) { /* wider for a long name ("add new modulator"), up to half */
        const int need = x0 + 8 + jim_text_width(1, left->names[i] ? left->names[i] : "") + 16 + 3;
        split = need > split ? need : split;
    }
    split = split > x0 + (x1 - x0) / 2 ? x0 + (x1 - x0) / 2 : split;
    jim_ui_note("columns.active", active ? "right" : "left", x0, y0, x1 - x0, y1 - y0);
    column(c, left, x0, split - 3, y0, y1, !active, 1, "left");
    jim_fill(c, split, y0, split + 1, y1, JIM_UI_LINE);
    column(c, right, split + 4, x1, y0, y1, active, 0, "right");
}

static int bar_load = -1; /* jim_ui_set_load */

void jim_ui_set_load(int per_mille)
{
    bar_load = per_mille;
}

/* E483: the bolt at (x, y), 5 x 7: whole when only plugged in; charging, dark and filling from its foot a row each
 * JIM_UI_BOLT_MS, a second in all, held full for another, then again. */
static void bar_bolt(const jim_canvas *c, int x, int y, int charging)
{
    static const uint8_t rows[JIM_GLYPH_H] = { 0x02, 0x06, 0x0C, 0x1F, 0x06, 0x0C, 0x08 }; /* bit 4 the leftmost */
    const int at = (int)(jim_ui_time() / JIM_UI_BOLT_MS & 15u); /* powers of two only: no division here (as the icons) */
    const int step = at > JIM_GLYPH_H ? JIM_GLYPH_H : at;
    const int dark = charging ? JIM_GLYPH_H - step : 0; /* the rows from the top not filled yet */
    for (int r = 0; r < JIM_GLYPH_H; r++) {
        int from = 0;
        while (!(rows[r] & (0x10u >> from))) {
            from++;
        }
        int to = from;
        while (to < 5 && (rows[r] & (0x10u >> to))) {
            to++;
        }
        jim_fill(c, x + from, y + r, x + to, y + r + 1, r < dark ? JIM_RGB(80, 72, 24) : JIM_UI_ACCENT);
    }
    if (charging) {
        ui->icons_drawn |= BOLT_DRAWN;
    }
    jim_ui_note("bar.power", charging ? "charging" : "plugged in", x, y, 5, JIM_GLYPH_H);
}

void jim_ui_bar(const jim_canvas *c, const char *mode, const char *place, int percent, int power, int back,
                const char *status)
{
    const jim_rect a = area_of(c);
    const int y = a.y1 - JIM_UI_BAR_H + 3;
    int x = a.x0 + JIM_UI_MARGIN;
    if (back) { /* a blue click goes back */
        jim_ui_arrow(c, x, y, 0, jim_ui_encoder_colour(JIM_ENCODER_1));
        jim_ui_note("bar.back", "blue", x, y, 4, JIM_GLYPH_H);
        x += 8;
    }
    jim_fill(c, a.x0, a.y1 - JIM_UI_BAR_H, a.x1, a.y1 - JIM_UI_BAR_H + 1, JIM_UI_LINE);
    char crumbs[JIM_UI_VALUE_MAX];
    jim_str_copy(crumbs, JIM_UI_VALUE_MAX, mode);
    if (place && place[0]) {
        jim_str_append(crumbs, JIM_UI_VALUE_MAX, " / ");
        jim_str_append(crumbs, JIM_UI_VALUE_MAX, place);
    }
    jim_text(c, x, y, 1, crumbs, JIM_UI_DIM);
    jim_ui_note("bar.mode", mode, x, y, jim_text_width(1, mode), JIM_GLYPH_H);
    jim_ui_note("bar.crumbs", crumbs, x, y, jim_text_width(1, crumbs), JIM_GLYPH_H);
    int right = a.x1 - JIM_UI_MARGIN;
    if (percent >= 0) {
        if (power > 0) {
            right -= 5;
            bar_bolt(c, right, y, power == JIM_UI_POWER_CHARGING);
            right -= 3;
        }
        char text[8];
        const int n = jim_decimal(text, percent > 100 ? 100 : percent);
        text[n] = '%';
        text[n + 1] = 0;
        const int w = jim_text_width(1, text);
        right -= w;
        jim_text(c, right, y, 1, text, JIM_UI_DIM);
        jim_ui_note("bar.battery", text, right, y, w, JIM_GLYPH_H);
        right -= 10;
    }
    if (bar_load >= 0) { /* the audio's load: a small bar, red when it's getting too much */
        const int v = bar_load > 1000 ? 1000 : bar_load, x0 = right - JIM_UI_LOAD_W, y0 = y + 1, y1 = y + JIM_GLYPH_H - 1;
        const jim_rgb565 colour = v >= JIM_UI_LOAD_HIGH ? JIM_RGB(235, 60, 50) : v >= JIM_UI_LOAD_BUSY ? JIM_UI_ACCENT
                                                                                                  : JIM_UI_DIM;
        jim_frame(c, x0, y0, right, y1, JIM_UI_LINE);
        jim_fill(c, x0 + 1, y0 + 1, x0 + 1 + (JIM_UI_LOAD_W - 2) * v / 1000, y1 - 1, colour);
        char text[8];
        const int n = jim_decimal(text, (v + 5) / 10);
        text[n] = '%';
        text[n + 1] = 0;
        jim_ui_note("bar.cpu", text, x0, y0, JIM_UI_LOAD_W, y1 - y0);
        right = x0 - 8;
    }
    if (status && status[0]) {
        const int w = jim_text_width(1, status);
        jim_text(c, right - w, y, 1, status, JIM_UI_TEXT);
        jim_ui_note("bar.status", status, right - w, y, w, JIM_GLYPH_H);
    }
}

/* ---- blocks: the default look (the owner, 2026-12-07) ---- */

static jim_rgb565 mix(jim_rgb565 a, jim_rgb565 b, int t) /* t 0..256: a to b */
{
    const int r = ((a >> 11) * (256 - t) + (b >> 11) * t) >> 8;
    const int g = (((a >> 5) & 63) * (256 - t) + ((b >> 5) & 63) * t) >> 8;
    const int bl = ((a & 31) * (256 - t) + (b & 31) * t) >> 8;
    return (jim_rgb565)((r << 11) | (g << 5) | bl);
}

static int clamp_to(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* The gauge along a block's bottom: x..x+w, its baseline at y. */
static void gauge(const jim_canvas *c, int x, int y, int w, const jim_ui_block *b, jim_rgb565 on, jim_rgb565 off)
{
    const int of = b->of > 0 ? b->of : 1, at = clamp_to(b->at, 0, of);
    int kind = b->gauge;
    if (kind == JIM_UI_GAUGE_PICK && of * 9 - 4 > w) {
        kind = JIM_UI_GAUGE_SLIDER; /* too many to show as dots */
    }
    switch (kind) {
    case JIM_UI_GAUGE_BAR:
        jim_fill(c, x, y - 2, x + w, y + 1, off);
        jim_fill(c, x, y - 2, x + at * w / of, y + 1, on);
        break;
    case JIM_UI_GAUGE_CENTRE: {
        const int m = x + w / 2, to = x + at * w / of;
        jim_fill(c, x, y - 2, x + w, y + 1, off);
        jim_fill(c, to < m ? to : m, y - 2, to < m ? m : to, y + 1, on);
        jim_fill(c, m, y - 4, m + 1, y + 3, on); /* the middle: none */
        break;
    }
    case JIM_UI_GAUGE_SLIDER: {
        jim_fill(c, x, y, x + w, y + 1, off);
        const int to = x + at * (w - 1) / of;
        jim_fill(c, to - 1, y - 2, to + 1, y + 3, on);
        break;
    }
    case JIM_UI_GAUGE_DOTS:
    case JIM_UI_GAUGE_PICK:
        for (int i = 0; i < of && i * 9 + 5 <= w; i++) {
            const int lit = kind == JIM_UI_GAUGE_DOTS ? i < at : i == at;
            jim_fill(c, x + i * 9, y - 2, x + i * 9 + 5, y + 2, lit ? on : off);
        }
        break;
    case JIM_UI_GAUGE_STAIRS:
        for (int i = 0; i < 10; i++) { /* a rising staircase of ten steps */
            const int sx = x + i * w / 10, ex = x + (i + 1) * w / 10 - 2;
            jim_fill(c, sx, y - 1 - i * 2 / 3, ex, y + 2, at * 10 > i * of ? on : off);
        }
        break;
    case JIM_UI_GAUGE_TEXT:
        if (b->note) {
            jim_text(c, x, y - JIM_GLYPH_H + 2, 1, b->note, on);
        }
        break;
    default:
        break;
    }
}

void jim_ui_block_draw(const jim_canvas *c, int x0, int y0, int x1, int y1, jim_encoder encoder, const jim_ui_block *b,
                       int dim)
{
    const jim_rgb565 col = jim_ui_encoder_colour(encoder);
    const int w = x1 - x0, h = y1 - y0;
    if (!b || !b->label) { /* empty: the encoder does nothing here */
        jim_fill(c, x0, y0, x1, y1, mix(JIM_BLACK, col, 8));
        jim_fill(c, x0, y0, x1, y0 + 2, mix(JIM_BLACK, col, 40));
        return;
    }
    jim_fill(c, x0, y0, x1, y1, mix(JIM_BLACK, col, dim ? 10 : 22));
    jim_fill(c, x0, y0, x1, y0 + 2, dim ? mix(JIM_BLACK, col, 80) : col);
    const jim_rgb565 ink = dim ? mix(JIM_BLACK, col, 96) : col;
    jim_text(c, x0 + 5, y0 + 7, 1, b->label, dim ? mix(JIM_BLACK, JIM_UI_DIM, 140) : JIM_UI_DIM);
    const char *value = b->value ? b->value : "";
    const int room = w - 8;
    const int scale = jim_text_width(2, value) <= room ? 2 : 1;
    const int vy = y0 + 7 + JIM_GLYPH_H + (h >= 56 ? 7 : 4) + (scale == 1 ? JIM_GLYPH_H / 2 : 0);
    if (scale == 2 || jim_text_width(1, value) <= room) {
        jim_text(c, x0 + 5, vy, scale, value, ink);
    } else { /* too long even small: cut to fit */
        char cut[JIM_UI_VALUE_MAX];
        jim_str_copy(cut, sizeof cut, value);
        int n = 0;
        while (cut[n]) {
            n++;
        }
        while (n > 0 && jim_text_width(1, cut) > room) {
            cut[--n] = 0;
        }
        jim_text(c, x0 + 5, vy, 1, cut, ink);
    }
    gauge(c, x0 + 5, y1 - (h >= 56 ? 9 : 7), w - 10, b, ink, dim ? mix(JIM_BLACK, JIM_UI_LINE, 160) : JIM_UI_LINE);
    if (b->record) {
        char name[JIM_UI_NAME_MAX];
        jim_ui_note(b->record, value, x0, y0, w, h);
        jim_str_copy(name, sizeof name, b->record);
        jim_str_append(name, sizeof name, ".label");
        jim_ui_note(name, b->label, x0, y0, w, h);
    }
}

/* The space a page's blocks and picture share: the safe area inside the margins, above the bottom bar. */
static jim_rect page_area(void)
{
    const jim_rect a = safe;
    const jim_rect r = { a.x0 + JIM_UI_MARGIN, a.y0 + JIM_UI_MARGIN, a.x1 - JIM_UI_MARGIN,
                         a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR };
    return r;
}

/* Four blocks across x0..x1, y0..y1. */
static void block_row(const jim_canvas *c, const jim_rect *r, int y0, int y1, const jim_ui_block *blocks, int dim)
{
    const int w = (r->x1 - r->x0 - 3 * JIM_UI_BLOCK_GAP) / 4;
    for (int e = 0; e < 4; e++) {
        const int x = r->x0 + e * (w + JIM_UI_BLOCK_GAP);
        jim_ui_block_draw(c, x, y0, e == 3 ? r->x1 : x + w, y1, (jim_encoder)e, blocks ? &blocks[e] : 0, dim);
    }
}

jim_rect jim_ui_blocks(const jim_canvas *c, const jim_ui_block primary[4], const jim_ui_block *shifted, int shift,
                       int visual)
{
    const jim_rect r = page_area();
    const int half = (r.y1 - r.y0 - JIM_UI_BLOCK_GAP) / 2;
    const int mid = r.y0 + half, low = mid + JIM_UI_BLOCK_GAP;
    jim_rect picture = { r.x0, r.y0, r.x1, r.y0 };
    shift = shift && shifted;
    if (visual) {
        picture.y1 = mid;
        block_row(c, &r, low, r.y1, shift ? shifted : primary, 0);
    } else {
        block_row(c, &r, r.y0, mid, primary, shift);
        block_row(c, &r, low, r.y1, shifted, !shift);
    }
    jim_ui_note("blocks", shift ? "shift" : "main", r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0);
    return picture;
}

void jim_ui_scope(const jim_canvas *c, int x0, int y0, int x1, int y1, const int16_t *lo, const int16_t *hi,
                  unsigned ring, unsigned first, jim_rgb565 colour)
{
    const int w = x1 - x0, h = y1 - y0, mid = y0 + h / 2, half = h / 2 - 1;
    if (!ring || w < (int)ring || half < 1) {
        return;
    }
    jim_fill(c, x0, mid, x1, mid + 1, mix(JIM_BLACK, colour, 96)); /* the middle: silence, faint */
    int peak = 0;
    for (unsigned i = 0; i < ring; i++) {
        const unsigned at = (first + i) & (ring - 1u);
        const int a = x0 + (int)i * w / (int)ring, b = x0 + (int)(i + 1u) * w / (int)ring - (w >= 3 * (int)ring);
        const int top = mid - hi[at] * half / 32768, bottom = mid - lo[at] * half / 32768;
        const int y_top = top < bottom ? top : bottom, y_bottom = (top < bottom ? bottom : top) + 1;
        if (hi[at] > 0 || lo[at] < -1) { /* a column holding sound (a quiet one's floor, -1, is silence) */
            jim_fill(c, a, y_top, b, y_bottom, colour);
        }
        const int p = hi[at] > -lo[at] ? hi[at] : -lo[at];
        peak = p > peak ? p : peak;
    }
    char text[8];
    jim_decimal(text, peak * 100 / 32768);
    jim_ui_note("scope", text, x0, y0, w, h);
}

void jim_ui_help(const jim_canvas *c, const char *title, const char *const *lines, int lines_count)
{
    const jim_rect a = area_of(c);
    const int x0 = a.x0 + 16, y0 = a.y0 + 6, x1 = a.x1 - 16, y1 = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR;
    jim_fill(c, x0, y0, x1, y1, JIM_BLACK);
    jim_frame(c, x0, y0, x1, y1, JIM_UI_TEXT);
    jim_text(c, x0 + 8, y0 + 6, 1, title, JIM_UI_TEXT); /* E104: small, so a long path fits (the owner) */
    jim_fill(c, x0 + 1, y0 + 17, x1 - 1, y0 + 18, JIM_UI_LINE);
    for (int i = 0; i < lines_count && i < 8; i++) {
        jim_text(c, x0 + 8, y0 + 24 + i * 12, 1, lines[i], JIM_UI_DIM);
    }
    jim_ui_note("help", title, x0, y0, x1 - x0, y1 - y0);
}

/* ---- icons (E100) ---- */

static void dot(const jim_canvas *c, int x, int y, jim_rgb565 colour)
{
    jim_fill(c, x, y, x + 1, y + 1, colour);
}

static void disc(const jim_canvas *c, int cx, int cy, jim_rgb565 colour) /* radius 3 */
{
    static const int8_t half[7] = { 1, 2, 3, 3, 3, 2, 1 }; /* half-widths, rows -3..3 */
    for (int r = 0; r < 7; r++) {
        jim_fill(c, cx - half[r], cy - 3 + r, cx + half[r] + 1, cy - 2 + r, colour);
    }
}

static uint32_t icon_ms; /* the animation's clock (jim_ui_set_time) */

void jim_ui_set_time(uint32_t ms)
{
    icon_ms = ms;
    ui->icons_drawn = 0;
}

uint32_t jim_ui_time(void)
{
    return icon_ms;
}

int jim_ui_animated(void)
{
    return (ui->icons_drawn & ICON_DRAWN) != 0;
}

int jim_ui_bolt_moves(void)
{
    return (ui->icons_drawn & BOLT_DRAWN) != 0;
}

void jim_ui_icon(const jim_canvas *c, int cx, int cy, jim_encoder encoder, int press)
{
    const jim_rgb565 colour = jim_ui_encoder_colour(encoder);
    ui->icons_drawn |= ICON_DRAWN;
    disc(c, cx, cy, colour);
    if (press) { /* a burst: eight rays fly out from the disc, two pixels long, then a pause; every 512 ms. Within
                  * 6 pixels of the centre, so it stays on its own line of help. Powers of two only: no division here
                  * (on Blackfin it needs a helper the UI kit doesn't link) */
        static const int8_t rays[8][2] = { { 0, -1 }, { 1, -1 }, { 1, 0 }, { 1, 1 }, { 0, 1 }, { -1, 1 }, { -1, 0 },
                                           { -1, -1 } };
        const int t = (int)((icon_ms >> 7) & 3u);
        if (t > 1) {
            return;
        }
        for (int r = 0; r < 8; r++) {
            const int near = (rays[r][0] && rays[r][1] ? 3 : 4) + t;
            dot(c, cx + rays[r][0] * near, cy + rays[r][1] * near, colour);
            dot(c, cx + rays[r][0] * (near + 1), cy + rays[r][1] * (near + 1), colour);
        }
        return;
    }
    /* turned: two arcs on a circle of radius 5, opposite, each with a head, going round clockwise (a full turn in
     * about a second: 16 steps of 64 ms) */
    static const int8_t ring[16][2] = { { 0, -5 }, { 2, -5 }, { 4, -4 }, { 5, -2 }, { 5, 0 }, { 5, 2 }, { 4, 4 },
                                        { 2, 5 },  { 0, 5 },  { -2, 5 }, { -4, 4 }, { -5, 2 }, { -5, 0 }, { -5, -2 },
                                        { -4, -4 }, { -2, -5 } };
    const unsigned step = (icon_ms >> 6) & 15u;
    for (unsigned arc = 0; arc < 2u; arc++) {
        const unsigned start = (step + arc * 8u) & 15u;
        for (unsigned k = 0; k < 5u; k++) {
            const unsigned at = (start + k) & 15u;
            dot(c, cx + ring[at][0], cy + ring[at][1], colour);
        }
        const unsigned lead = (start + 5u) & 15u, back = (start + 4u) & 15u; /* the head: a hook in, at the front */
        dot(c, cx + (ring[lead][0] * 3 >> 2), cy + (ring[lead][1] * 3 >> 2), colour);
        dot(c, cx + (ring[back][0] * 5 >> 2), cy + (ring[back][1] * 5 >> 2), colour);
    }
}

void jim_ui_icon_shift(const jim_canvas *c, int cx, int cy)
{
    for (int r = 0; r < 4; r++) { /* the head */
        jim_fill(c, cx - r, cy - 5 + r, cx + r + 1, cy - 4 + r, JIM_UI_TEXT);
    }
    jim_fill(c, cx - 1, cy - 1, cx + 2, cy + 6, JIM_UI_TEXT); /* the stem */
}

/* ---- the keys' icons (E104) ---- */

/* Each key's mark: 7 rows of `width` pixels (5 if 0; the top bit the leftmost), drawn inside its cap, which grows with
 * it; or a character of the font. */
typedef struct {
    const char *name;
    char glyph;           /* a character of the font, or 0: the rows */
    uint16_t rows[7];
    uint8_t colour;       /* 0 white, 1 green, 2 orange, 3 red, 4 blue */
    uint8_t width;        /* the rows' pixels, up to 11; 0: 5 */
} key_mark;

static int mark_width(const key_mark *m)
{
    return m->width ? m->width : 5;
}

static const key_mark marks[JIM_UI_KEY_COUNT] = {
    [JIM_UI_KEY_NONE] = { "", ' ', { 0 }, 0, 0 },
    [JIM_UI_KEY_T1] = { "1", '1', { 0 }, 0, 0 },
    [JIM_UI_KEY_T2] = { "2", '2', { 0 }, 0, 0 },
    [JIM_UI_KEY_T3] = { "3", '3', { 0 }, 0, 0 },
    [JIM_UI_KEY_T4] = { "4", '4', { 0 }, 0, 0 },
    /* in and out: the words, as the keys show them (the owner, 2026-12-07), in a 3 x 5 letter (N 4 wide) */
    [JIM_UI_KEY_IN] = { "in", 0, { 0x00, 0x29, 0x2D, 0x2B, 0x29, 0x29, 0x00 }, 1, 6 },
    [JIM_UI_KEY_OUT] = { "out", 0, { 0x00, 0x757, 0x552, 0x552, 0x552, 0x772, 0x00 }, 1, 11 },
    [JIM_UI_KEY_LOOP] = { "loop", 0, { 0x04, 0x0F, 0x15, 0x11, 0x11, 0x11, 0x0E }, 1, 0 }, /* the key's: a loop, its arrow left */
    [JIM_UI_KEY_TRICK_TAPE] = { "tape trick", 0, { 0x00, 0x0A, 0x15, 0x0A, 0x00, 0x1F, 0x00 }, 2, 0 }, /* two reels */
    [JIM_UI_KEY_TRICK_REVERSE] = { "reverse", 0, { 0x0F, 0x11, 0x11, 0x0F, 0x05, 0x09, 0x11 }, 2, 0 }, /* a backwards R */
    /* the key's: three dots in a line, the first bolder (the owner, 2026-12-07) */
    [JIM_UI_KEY_TRICK_DOTS] = { "dots", 0, { 0x00, 0x00, 0x20, 0x75, 0x20, 0x00, 0x00 }, 2, 7 },
    [JIM_UI_KEY_M1] = { "m1", 'M', { 0 }, 0, 0 },
    [JIM_UI_KEY_M2] = { "m2", 'M', { 0 }, 0, 0 },
    [JIM_UI_KEY_LIFT] = { "lift", 0, { 0x04, 0x0E, 0x15, 0x04, 0x04, 0x00, 0x1F }, 0, 0 },  /* up, off the line */
    [JIM_UI_KEY_DROP] = { "drop", 0, { 0x04, 0x04, 0x15, 0x0E, 0x04, 0x00, 0x1F }, 0, 0 },  /* down, onto it */
    [JIM_UI_KEY_SPLIT] = { "split", 0, { 0x11, 0x0A, 0x04, 0x0A, 0x1B, 0x1B, 0x00 }, 0, 0 }, /* scissors */
    [JIM_UI_KEY_REC] = { "rec", 0, { 0x00, 0x0E, 0x1F, 0x1F, 0x1F, 0x0E, 0x00 }, 3, 0 },
    [JIM_UI_KEY_PLAY] = { "play", 0, { 0x10, 0x18, 0x1C, 0x1E, 0x1C, 0x18, 0x10 }, 0, 0 },
    [JIM_UI_KEY_STOP] = { "stop", 0, { 0x00, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x00 }, 0, 0 },
    [JIM_UI_KEY_LEFT] = { "left", 0, { 0x00, 0x04, 0x08, 0x1F, 0x08, 0x04, 0x00 }, 0, 0 },
    [JIM_UI_KEY_RIGHT] = { "right", 0, { 0x00, 0x04, 0x02, 0x1F, 0x02, 0x04, 0x00 }, 0, 0 },
    [JIM_UI_KEY_MIC] = { "mic", 0, { 0x0E, 0x0E, 0x0E, 0x11, 0x0E, 0x04, 0x0E }, 0, 0 },
    /* the key's: four dots in a line, the second raised (the owner, 2026-12-07) */
    [JIM_UI_KEY_SEQ] = { "seq", 0, { 0x00, 0x00, 0x10, 0x00, 0x45, 0x00, 0x00 }, 4, 7 },
    [JIM_UI_KEY_SYNTH] = { "synth", 0, { 0x00, 0x08, 0x14, 0x15, 0x05, 0x02, 0x00 }, 0, 0 }, /* a wave */
    [JIM_UI_KEY_DRUM] = { "drum", 0, { 0x00, 0x0E, 0x11, 0x1F, 0x11, 0x0E, 0x00 }, 0, 0 },
    [JIM_UI_KEY_TAPE] = { "tape", 0, { 0x00, 0x0A, 0x15, 0x0A, 0x00, 0x1F, 0x00 }, 0, 0 },
    [JIM_UI_KEY_MIXER] = { "mixer", 0, { 0x15, 0x15, 0x1D, 0x15, 0x17, 0x15, 0x15 }, 0, 0 }, /* faders */
    [JIM_UI_KEY_HELP] = { "help", '?', { 0 }, 0, 0 },
    [JIM_UI_KEY_LINE] = { "line", 0, { 0x04, 0x04, 0x0E, 0x04, 0x0E, 0x0E, 0x0E }, 0, 0 },    /* a jack plug */
    [JIM_UI_KEY_MODULE] = { "module", 0, { 0x18, 0x1F, 0x11, 0x11, 0x11, 0x1F, 0x00 }, 0, 0 }, /* a folder */
    [JIM_UI_KEY_COM] = { "com", 0, { 0x0E, 0x11, 0x15, 0x1B, 0x15, 0x11, 0x0E }, 0, 0 },        /* a record */
    [JIM_UI_KEY_BOUNCE] = { "bounce", 0, { 0x04, 0x04, 0x04, 0x04, 0x15, 0x0E, 0x04 }, 0, 0 }, /* down: out to in */
    [JIM_UI_KEY_COUNT_IN] = { "count in", 0, { 0x04, 0x05, 0x0E, 0x0A, 0x12, 0x11, 0x1F }, 0, 0 }, /* a metronome */
    [JIM_UI_KEY_TEMPO] = { "tempo", 0, { 0x04, 0x05, 0x0E, 0x0A, 0x12, 0x11, 0x1F }, 0, 0 }, /* the key's, E336 */
};

/* A key's mark, `scale` times its size, its top left at (x, y): its width x 7 pixels at scale 1. */
static void mark(const jim_canvas *c, int x, int y, const key_mark *m, int scale, jim_rgb565 colour)
{
    if (m->glyph) {
        const char text[2] = { m->glyph, 0 };
        jim_text(c, x, y, scale, text, colour);
        return;
    }
    const int w = mark_width(m);
    for (int r = 0; r < 7; r++) {
        for (int b = 0; b < w; b++) {
            if (m->rows[r] & (1u << (w - 1 - b))) {
                jim_fill(c, x + b * scale, y + r * scale, x + (b + 1) * scale, y + (r + 1) * scale, colour);
            }
        }
    }
}

void jim_ui_mark(const jim_canvas *c, int x, int y, jim_ui_key key, int scale, jim_rgb565 colour)
{
    if ((unsigned)key < JIM_UI_KEY_COUNT && key != JIM_UI_KEY_NONE) {
        mark(c, x, y, &marks[key], scale, colour);
    }
}

void jim_ui_mark_sized(const jim_canvas *c, int x, int y, jim_ui_key key, int w, int h, jim_rgb565 colour)
{
    if ((unsigned)key >= JIM_UI_KEY_COUNT || key == JIM_UI_KEY_NONE || w < 1 || h < 1) {
        return;
    }
    const key_mark *m = &marks[key];
    if (m->glyph) { /* a character: the nearest whole scale */
        mark(c, x, y, m, h >= 14 ? 2 : 1, colour);
        return;
    }
    const int mw = mark_width(m);
    const unsigned top = 1u << (mw - 1);
    for (int oy = 0; oy < h; oy++) {
        const int r = oy * 7 / h;
        for (int ox = 0; ox < w;) {
            if (!(m->rows[r] & (top >> (ox * mw / w)))) {
                ox++;
                continue;
            }
            int run = ox + 1; /* a run of lit pixels on the row, one fill */
            while (run < w && (m->rows[r] & (top >> (run * mw / w)))) {
                run++;
            }
            jim_fill(c, x + ox, y + oy, x + run, y + oy + 1, colour);
            ox = run;
        }
    }
}

/* Its name in the record ("1", "in", "lift"...). */
static const char *key_name(jim_ui_key key)
{
    return (unsigned)key < JIM_UI_KEY_COUNT ? marks[key].name : "";
}

void jim_ui_key_icon(const jim_canvas *c, int cx, int cy, jim_ui_key key)
{
    if ((unsigned)key >= JIM_UI_KEY_COUNT || key == JIM_UI_KEY_NONE) {
        return;
    }
    const key_mark *m = &marks[key];
    const jim_rgb565 colour = m->colour == 1   ? jim_ui_encoder_colour(JIM_ENCODER_2)
                              : m->colour == 2 ? jim_ui_encoder_colour(JIM_ENCODER_4)
                              : m->colour == 3 ? JIM_RGB(235, 60, 50)
                              : m->colour == 4 ? jim_ui_encoder_colour(JIM_ENCODER_1)
                                               : JIM_UI_TEXT;
    ui->icons_drawn |= ICON_DRAWN;
    const int mx = cx - mark_width(m) / 2, x0 = mx - 2, x1 = mx + mark_width(m) + 2; /* 5 wide: cx - 4 .. cx + 4 */
    jim_frame(c, x0, cy - 5, x1, cy + 6, JIM_UI_DIM); /* the cap */
    mark(c, mx, cy - 3, m, 1, colour);
    /* pressed: rays burst off the cap, as an encoder's click (every 512 ms), within its line of help */
    const int t = (int)((icon_ms >> 7) & 3u);
    if (t > 1) {
        return;
    }
    for (int side = -1; side <= 1; side += 2) { /* each side: straight out, and up and down at the corners */
        const int near = side < 0 ? x0 - 2 - t : x1 + 1 + t, far = near + side; /* the cap spans x0 .. x1 - 1 */
        dot(c, near, cy, colour);
        dot(c, far, cy, colour);
        dot(c, near - side, cy - 5, colour);
        dot(c, near, cy - 6, colour);
        dot(c, near - side, cy + 5, colour);
        dot(c, near, cy + 6, colour);
    }
}

/* ---- help (E100, E104) ---- */


int jim_ui_hints_scroll_max(void)
{
    return ui->help_scroll_max;
}

static const char *const encoder_names[JIM_ENCODER_COUNT] = { "blue", "green", "white", "orange" };

/* What a line says, for the record: "orange click: open it | shift: delete it", "1: sound", "shift+3: list". */
static void hint_note(const jim_ui_hint *h, char *note)
{
    note[0] = 0;
    const int encoder = h->encoder >= 0 && h->encoder < (int)JIM_ENCODER_COUNT;
    const int key = !encoder && h->key != JIM_UI_KEY_NONE && h->key < JIM_UI_KEY_COUNT;
    if (!encoder && !key) {
        jim_str_copy(note, JIM_UI_VALUE_MAX, h->text ? h->text : "");
        return;
    }
    char control[24];
    if (encoder) {
        jim_str_copy(control, sizeof control, encoder_names[h->encoder]);
        jim_str_append(control, sizeof control, h->press ? " click" : " turn");
    } else {
        jim_str_copy(control, sizeof control, key_name((jim_ui_key)h->key));
    }
    if (h->text && h->text[0]) {
        jim_str_copy(note, JIM_UI_VALUE_MAX, h->shift ? "shift+" : "");
        jim_str_append(note, JIM_UI_VALUE_MAX, control);
        jim_str_append(note, JIM_UI_VALUE_MAX, ": ");
        jim_str_append(note, JIM_UI_VALUE_MAX, h->text);
    }
    if (h->shifted && h->shifted[0]) {
        if (note[0]) {
            jim_str_append(note, JIM_UI_VALUE_MAX, " | shift: ");
        } else {
            jim_str_copy(note, JIM_UI_VALUE_MAX, "shift+");
            jim_str_append(note, JIM_UI_VALUE_MAX, control);
            jim_str_append(note, JIM_UI_VALUE_MAX, ": ");
        }
        jim_str_append(note, JIM_UI_VALUE_MAX, h->shifted);
    }
}

static void control_icon(const jim_canvas *c, int cx, int cy, const jim_ui_hint *h)
{
    if (h->encoder >= 0 && h->encoder < (int)JIM_ENCODER_COUNT) {
        jim_ui_icon(c, cx, cy, (jim_encoder)h->encoder, h->press);
    } else {
        jim_ui_key_icon(c, cx, cy, (jim_ui_key)h->key);
    }
}

static int is_t_key(const jim_ui_hint *h)
{
    return h->encoder < 0 && h->key >= JIM_UI_KEY_T1 && h->key <= JIM_UI_KEY_T4;
}

static void record_hint(int index, const jim_ui_hint *h, int x0, int y, int w)
{
    char note[JIM_UI_VALUE_MAX], name[JIM_UI_NAME_MAX], n[12];
    hint_note(h, note);
    jim_str_copy(name, JIM_UI_NAME_MAX, "hint.");
    jim_decimal(n, index);
    jim_str_append(name, JIM_UI_NAME_MAX, n);
    jim_ui_note(name, note, x0, y, w, 12);
}

#define HELP_LINE 13
#define NOTE_GAP 6 /* E104: above a module's notes, after its controls */
#define WRAP_ROW (JIM_GLYPH_H + 2) /* a wrapped line's further rows */
#define WRAP_MAX 80 /* characters in one: narrow ones fit more than JIM_UI_VALUE_MAX across the screen */

/* Text wrapped to `width` pixels at its spaces (a word longer than a row is cut), its rows WRAP_ROW apart from y (the
 * owner, 2026-12-04: help's text overflowed its column). With no canvas nothing is drawn. Its rows: 1 at least. */
static int wrapped(const jim_canvas *c, int x, int y, int width, const char *text, jim_rgb565 colour)
{
    int rows = 0;
    while (text && *text) {
        /* as much as fits by the glyphs' widths (issue #113), broken at the last space that does; at least a character */
        int take = 0, used = 0, space = 0;
        for (int k = 0; text[k]; k++) {
            used += jim_glyph_width(text[k]) + (k ? 1 : 0);
            if (used > width && k) {
                take = text[k] == ' ' ? k : space ? space : k;
                break;
            }
            space = text[k] == ' ' ? k : space;
            take = k + 1;
        }
        take = take < WRAP_MAX ? take : WRAP_MAX; /* a row's characters, at most */
        if (c) {
            char row[WRAP_MAX + 1];
            const int n = take;
            for (int k = 0; k < n; k++) {
                row[k] = text[k];
            }
            row[n] = 0;
            jim_text(c, x, y + rows * WRAP_ROW, 1, row, colour);
        }
        rows++;
        text += take;
        while (*text == ' ') {
            text++;
        }
    }
    return rows ? rows : 1;
}

static int is_control(const jim_ui_hint *h)
{
    return (h->encoder >= 0 && h->encoder < (int)JIM_ENCODER_COUNT) ||
           (h->key != JIM_UI_KEY_NONE && h->key < JIM_UI_KEY_COUNT);
}

/* The height the T keys' row takes along the bottom: a line for those with text, one for their shift variants (just
 * one if none has text), and 4 pixels; 0 if no T key is among the hints. */
static int t_key_rows(const jim_ui_hint *hints, int hint_count)
{
    int plain = 0, shifted = 0;
    for (int i = 0; i < hint_count; i++) {
        if (is_t_key(&hints[i])) {
            plain |= hints[i].text && hints[i].text[0];
            shifted |= hints[i].shifted && hints[i].shifted[0];
        }
    }
    return plain || shifted ? 4 + HELP_LINE * (plain + shifted) : 0;
}

/* The T keys' row from `top`, between x0 and x1 in four columns, a key's column above the key. */
static void t_key_row(const jim_canvas *c, const jim_ui_hint *hints, int hint_count, int x0, int x1, int top,
                      const char *record)
{
    int plain = 0;
    for (int i = 0; i < hint_count; i++) {
        plain |= is_t_key(&hints[i]) && hints[i].text && hints[i].text[0];
    }
    const int column = (x1 - x0 - 8) / 4;
    for (int i = 0; i < hint_count; i++) {
        const jim_ui_hint *h = &hints[i];
        if (!is_t_key(h)) {
            continue;
        }
        const int x = x0 + 4 + (h->key - JIM_UI_KEY_T1) * column, cy = top + 2 + HELP_LINE / 2 + 1;
        if (h->text && h->text[0]) {
            if (h->shift) {
                jim_ui_icon_shift(c, x + 4, cy);
            }
            jim_ui_key_icon(c, x + (h->shift ? 17 : 8), cy, (jim_ui_key)h->key); /* rays reach 7 either side */
            jim_text(c, x + (h->shift ? 28 : 19), cy - JIM_GLYPH_H / 2, 1, h->text, JIM_UI_DIM);
        }
        if (h->shifted && h->shifted[0]) {
            const int sy = cy + (plain ? HELP_LINE : 0);
            jim_ui_icon_shift(c, x + 4, sy);
            jim_ui_key_icon(c, x + 17, sy, (jim_ui_key)h->key);
            jim_text(c, x + 28, sy - JIM_GLYPH_H / 2, 1, h->shifted, JIM_UI_DIM);
        }
        char note[JIM_UI_VALUE_MAX], name[JIM_UI_NAME_MAX], n[12];
        hint_note(h, note);
        jim_str_copy(name, JIM_UI_NAME_MAX, record);
        jim_decimal(n, i);
        jim_str_append(name, JIM_UI_NAME_MAX, n);
        jim_ui_note(name, note, x, cy - 6, column, 12);
    }
}

void jim_ui_hints(const jim_canvas *c, const char *title, const jim_ui_hint *hints, int hint_count, int scroll)
{
    const jim_rect a = area_of(c);
    const int x0 = a.x0 + 16, y0 = a.y0 + 6, x1 = a.x1 - 16, y1 = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR;
    (void)jim_ui_modal(c, title); /* the box, its title and the rule under it */
    /* The T keys along the bottom, a column each, as they sit below the screen; their shift variants a row below. */
    const int strip_top = y1 - t_key_rows(hints, hint_count);
    if (strip_top < y1) {
        jim_fill(c, x0 + 1, strip_top, x1 - 1, strip_top + 1, JIM_UI_LINE);
        t_key_row(c, hints, hint_count, x0, x1, strip_top, "hint.");
    }
    /* The other lines, scrolled: as many as fit between the title and the T keys. A module's notes come after its
     * controls with a gap above them, so they read as apart (the owner, E104). */
    /* A line whose text is wider than its column wraps onto further rows (the owner, 2026-12-04). The columns: a
     * note's the whole width; a control's from its icon to the shift variant's column, or to the edge without one. */
    const int half = x0 + (x1 - x0) / 2, right = x1 - 10; /* the shift variant's column; clear of the scroll bar */
    /* not on the stack (E179): help is drawn in the present, on the unit's 4 KB stack the audio interrupt shares; it
     * went to 128 bytes free. Main loop only. */
    int *const body = ui->help_body, *const height = ui->help_height;
    int lines = 0;
    for (int i = 0; i < hint_count && lines < 64; i++) {
        const jim_ui_hint *h = &hints[i];
        if (!is_t_key(h)) {
            const int gap = lines && !is_control(h) && is_control(&hints[body[lines - 1]]) ? NOTE_GAP : 0;
            const int has_shift = h->shifted && h->shifted[0];
            int rows = 1;
            if (!is_control(h)) {
                rows = wrapped(0, 0, 0, right - (x0 + 8), h->text, 0);
            } else {
                const int plain = h->text && h->text[0]
                                      ? wrapped(0, 0, 0, (has_shift ? half - 4 : right) - (x0 + 42), h->text, 0) : 1;
                const int shifted = has_shift ? wrapped(0, 0, 0, right - (half + 28), h->shifted, 0) : 1;
                rows = plain > shifted ? plain : shifted;
            }
            body[lines] = i;
            height[lines++] = HELP_LINE + gap + (rows - 1) * WRAP_ROW;
        }
    }
    const int body_top = y0 + 20, room = strip_top - 2 - body_top;
    int most = lines; /* the first line from which the rest fits */
    for (int used = 0; most > 0 && used + height[most - 1] <= room;) {
        used += height[--most];
    }
    ui->help_scroll_max = most;
    scroll = scroll < 0 ? 0 : scroll > most ? most : scroll;
    if (most) { /* it scrolls: orange turned at the top right, and where the view is down the right edge */
        jim_ui_icon(c, x1 - 10, y0 + 9, JIM_ENCODER_4, 0); /* orange scrolls every list (the owner) */
        const int track = strip_top - 4 - (body_top + 2), thumb = track * (lines - most) / lines;
        const int at = body_top + 2 + (track - thumb) * scroll / most;
        jim_fill(c, x1 - 4, body_top + 2, x1 - 3, strip_top - 4, JIM_UI_LINE);
        jim_fill(c, x1 - 5, at, x1 - 2, at + thumb, jim_ui_encoder_colour(JIM_ENCODER_4));
        char sn[24], n[12];
        jim_decimal(sn, scroll);
        jim_str_append(sn, sizeof sn, "/");
        jim_decimal(n, most);
        jim_str_append(sn, sizeof sn, n);
        jim_ui_note("help.scroll", sn, x1 - 16, y0 + 2, 14, 14);
    }
    for (int k = scroll, top = body_top; k < lines && top + height[k] <= body_top + room; top += height[k++]) {
        const jim_ui_hint *h = &hints[body[k]];
        const int gap = k && !is_control(h) && is_control(&hints[body[k - 1]]) ? NOTE_GAP : 0;
        const int cy = top + gap + HELP_LINE / 2 + 1; /* the first row's middle: the icons sit on it */
        const int has_shift = h->shifted && h->shifted[0];
        if (!is_control(h)) { /* a line of text */
            wrapped(c, x0 + 8, cy - JIM_GLYPH_H / 2, right - (x0 + 8), h->text ? h->text : "", JIM_UI_DIM);
        } else {
            /* columns: shift's arrow, the control's icon, the text: the same on every line */
            if (h->text && h->text[0]) {
                if (h->shift) {
                    jim_ui_icon_shift(c, x0 + 14, cy);
                }
                control_icon(c, x0 + 26, cy, h);
                wrapped(c, x0 + 42, cy - JIM_GLYPH_H / 2, (has_shift ? half - 4 : right) - (x0 + 42), h->text, JIM_UI_DIM);
            }
            if (has_shift) { /* the same control with shift: after it, on the same line */
                jim_ui_icon_shift(c, half, cy);
                control_icon(c, half + 12, cy, h);
                wrapped(c, half + 28, cy - JIM_GLYPH_H / 2, right - (half + 28), h->shifted, JIM_UI_DIM);
            }
        }
        record_hint(body[k], h, x0, cy - 6, x1 - x0);
    }
    jim_ui_note("help", title, x0, y0, x1 - x0, y1 - y0);
}

void jim_ui_empty(const jim_canvas *c, const char *title, const jim_ui_hint *hints, int hint_count)
{
    const jim_rect a = area_of(c);
    const int x0 = a.x0 + 16, x1 = a.x1 - 16, y1 = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR;
    const int row = t_key_rows(hints, hint_count), bottom = y1 - row; /* the T keys sit above their keys */
    if (row) {
        t_key_row(c, hints, hint_count, x0, x1, bottom, "empty.hint.");
    }
    int lines = 0;
    for (int i = 0; i < hint_count; i++) {
        lines += !is_t_key(&hints[i]);
    }
    const int title_h = JIM_GLYPH_H * 2, block = title_h + (lines ? 8 + lines * HELP_LINE : 0);
    const int top = a.y0 + (bottom - a.y0 - block) / 2, mid = (a.x0 + a.x1) / 2;
    const int tw = jim_text_width(2, title);
    jim_text(c, mid - tw / 2, top, 2, title, JIM_UI_TEXT);
    jim_ui_note("empty", title, mid - tw / 2, top, tw, title_h);
    int line = 0;
    for (int i = 0; i < hint_count; i++) { /* the other hints, a line each, centred: icon then words */
        const jim_ui_hint *h = &hints[i];
        if (is_t_key(h)) {
            continue;
        }
        const char *text = h->text && h->text[0] ? h->text : h->shifted ? h->shifted : "";
        const int shift = !(h->text && h->text[0]) || h->shift;
        const int control = is_control(h), w = (shift ? 12 : 0) + (control ? 16 : 0) + jim_text_width(1, text);
        const int cy = top + title_h + 8 + HELP_LINE / 2 + line++ * HELP_LINE;
        int x = mid - w / 2;
        if (shift && control) {
            jim_ui_icon_shift(c, x + 4, cy);
            x += 12;
        }
        if (control) {
            control_icon(c, x + 6, cy, h);
            x += 16;
        }
        jim_text(c, x, cy - JIM_GLYPH_H / 2, 1, text,
                 control && h->encoder >= 0 ? jim_ui_encoder_colour((jim_encoder)h->encoder) : JIM_UI_DIM);
        char note[JIM_UI_VALUE_MAX], name[JIM_UI_NAME_MAX], n[12];
        hint_note(h, note);
        jim_str_copy(name, JIM_UI_NAME_MAX, "empty.hint.");
        jim_decimal(n, i);
        jim_str_append(name, JIM_UI_NAME_MAX, n);
        jim_ui_note(name, note, mid - w / 2, cy - 6, w, 12);
    }
}

void jim_ui_confirm(const jim_canvas *c, const char *name)
{
    jim_ui_ask(c, "delete", name);
}

void jim_ui_ask(const jim_canvas *c, const char *verb, const char *name)
{
    char title[JIM_UI_VALUE_MAX], action[JIM_UI_VALUE_MAX];
    jim_str_copy(title, sizeof title, verb);
    jim_str_append(title, sizeof title, " ");
    jim_str_append(title, sizeof title, name ? name : "");
    jim_str_append(title, sizeof title, "?");
    jim_str_copy(action, sizeof action, verb);
    jim_str_append(action, sizeof action, " it");
    const jim_ui_hint hints[] = { jim_ui_enc_hint(JIM_ENCODER_1, 1, "keep it", 0),
                                  jim_ui_enc_hint(JIM_ENCODER_4, 1, action, 0),
                                  jim_ui_note_hint("any other key: keep it") };
    jim_ui_hints(c, title, hints, 3, 0);
    jim_ui_note("confirm", title, 0, 0, 0, 0);
}

void jim_ui_big(const jim_canvas *c, const jim_ui_popup *p, const char *record)
{
    const jim_rect a = area_of(c);
    enum { SCALE = 3, CELL = 5 * SCALE + 10, VALUE_SCALE = 5 }; /* a mark and the room around it */
    const char *label = p->label ? p->label : "", *name = p->name ? p->name : "";
    const int shown = p->value || !p->marks || p->count < 0 ? 0 : p->count > 10 ? 10 : p->count;
    const int lw = jim_text_width(1, label);
    const int body_w = p->value ? jim_text_width(VALUE_SCALE, p->value) : shown * CELL;
    const int nw = p->value ? 0 : jim_text_width(2, name);
    int w = body_w > lw ? body_w : lw;
    w = (w > nw ? w : nw) + 24;
    const int body_h = p->value ? VALUE_SCALE * JIM_GLYPH_H : 7 * SCALE + 10 + 2 * JIM_GLYPH_H;
    const int h = 6 + JIM_GLYPH_H + (p->value ? 6 : 8) + body_h + 8;
    const int mx = (a.x0 + a.x1) / 2, my = (a.y0 + a.y1 - JIM_UI_BAR_H) / 2;
    const int x0 = mx - w / 2, y0 = my - h / 2, top = y0 + 6 + JIM_GLYPH_H + (p->value ? 6 : 8);
    jim_fill(c, x0, y0, x0 + w, y0 + h, JIM_BLACK);
    jim_frame(c, x0, y0, x0 + w, y0 + h, JIM_UI_LINE);
    jim_text(c, mx - lw / 2, y0 + 6, 1, label, JIM_UI_DIM);
    if (p->value) {
        jim_text(c, mx - body_w / 2, top, VALUE_SCALE, p->value, JIM_UI_TEXT);
        jim_ui_note(record, p->value, x0, y0, w, h);
        return;
    }
    char item[JIM_UI_NAME_MAX], n[12];
    for (int i = 0; i < shown; i++) {
        const int x = mx - body_w / 2 + i * CELL + 5;
        const key_mark *m = (unsigned)p->marks[i] < JIM_UI_KEY_COUNT ? &marks[p->marks[i]] : &marks[JIM_UI_KEY_NONE];
        if (i == p->chosen) {
            jim_frame(c, x - 4, top - 4, x + 5 * SCALE + 4, top + 7 * SCALE + 4, JIM_UI_TEXT);
        }
        mark(c, x, top, m, SCALE, i == p->chosen ? JIM_UI_TEXT : JIM_UI_DIM);
        jim_str_copy(item, JIM_UI_NAME_MAX, record);
        jim_str_append(item, JIM_UI_NAME_MAX, ".");
        jim_decimal(n, i);
        jim_str_append(item, JIM_UI_NAME_MAX, n);
        jim_ui_note(item, m->name, x, top, 5 * SCALE, 7 * SCALE);
    }
    jim_text(c, mx - nw / 2, top + 7 * SCALE + 10, 2, name, JIM_UI_TEXT);
    jim_ui_note(record, name, x0, y0, w, h);
}

/* ---- E355: text entry (jim_ui_text) ---- */

static int set_index(const char *set, char ch)
{
    for (int i = 0; set[i]; i++) {
        if (set[i] == ch) {
            return i;
        }
    }
    return -1;
}

static void text_remove(jim_ui_text *t, int at)
{
    for (int i = at; i < t->length; i++) {
        t->text[i] = t->text[i + 1];
    }
    t->length--;
}

static int text_insert(jim_ui_text *t, int at, char ch)
{
    if (t->length >= t->max) {
        return 0;
    }
    for (int i = t->length + 1; i > at; i--) {
        t->text[i] = t->text[i - 1];
    }
    t->text[at] = ch;
    t->length++;
    return 1;
}

void jim_ui_text_begin(jim_ui_text *t, const char *text, int max)
{
    t->max = (uint8_t)(max < 1 ? 1 : max > JIM_UI_TEXT_MAX ? JIM_UI_TEXT_MAX : max);
    int n = 0;
    for (; text && text[n] && n < t->max; n++) {
        const char ch = text[n];
        t->text[n] = ch >= 'a' && ch <= 'z' ? (char)(ch - 'a' + 'A') : ch; /* E363: capitals only */
    }
    t->text[n] = 0;
    t->length = t->cursor = (uint8_t)n;
    t->choosing = -1;
    t->moved_ms = jim_ui_time();
}

/* Blue or green turned `delta` detents: the cursor's character moves through the encoder's set, round and round. */
static void text_turn(jim_ui_text *t, jim_encoder encoder, int delta)
{
    const char *set = encoder == JIM_ENCODER_1 ? JIM_UI_TEXT_LETTERS : JIM_UI_TEXT_DIGITS;
    int n = 0, at;
    while (set[n]) {
        n++;
    }
    if (t->cursor < t->length) {
        const char ch = t->text[t->cursor];
        at = set_index(set, ch);
        if (at < 0) { /* the other set's character: the set starts (at its first going up, its last going down) */
            at = delta > 0 ? -1 : n;
        }
    } else {
        if (!text_insert(t, t->cursor, ' ')) {
            return; /* full */
        }
        at = delta > 0 ? -1 : n;
    }
    at += delta;
    while (at < 0) { /* no division: the UI kit links no helper for it on Blackfin */
        at += n;
    }
    while (at >= n) {
        at -= n;
    }
    t->text[t->cursor] = set[at];
    t->choosing = (int8_t)encoder;
}

int jim_ui_text_input(jim_ui_text *t, const jim_input *event, int shift)
{
    if (event->kind == JIM_INPUT_TURN) {
        if (event->id == JIM_ENCODER_1 || event->id == JIM_ENCODER_2) {
            text_turn(t, (jim_encoder)event->id, event->delta);
            t->moved_ms = jim_ui_time();
        }
        return JIM_UI_TEXT_USED; /* white and orange turn nothing here */
    }
    const int key = event->id;
    if (key != JIM_KEY_LEFT && key != JIM_KEY_RIGHT && (key < JIM_KEY_ENC1 || key > JIM_KEY_ENC4)) {
        return JIM_UI_TEXT_IGNORED;
    }
    if (event->kind != JIM_INPUT_KEY_DOWN) {
        return JIM_UI_TEXT_USED;
    }
    t->moved_ms = jim_ui_time();
    const int chosen = t->choosing >= 0 && t->cursor < t->length;
    t->choosing = -1;
    if (key == JIM_KEY_LEFT && shift) { /* delete: what is being chosen, else the character before the cursor */
        if (chosen) {
            text_remove(t, t->cursor);
        } else if (t->cursor > 0) {
            text_remove(t, --t->cursor);
        }
    } else if (key == JIM_KEY_LEFT) {
        t->cursor = (uint8_t)(t->cursor > 0 ? t->cursor - 1 : 0);
    } else if (key == JIM_KEY_RIGHT && shift) { /* a space in at the cursor */
        (void)text_insert(t, t->cursor, ' ');
    } else if (key == JIM_KEY_RIGHT) { /* on; at the end, a space */
        if (t->cursor < t->length || text_insert(t, t->cursor, ' ')) {
            t->cursor++;
        }
    } else if (key == JIM_KEY_ENC1) {
        return JIM_UI_TEXT_CANCEL;
    } else if (key == JIM_KEY_ENC4 && !shift) { /* done: the spaces at either end go */
        while (t->length && t->text[t->length - 1] == ' ') {
            t->text[--t->length] = 0;
        }
        while (t->length && t->text[0] == ' ') {
            text_remove(t, 0);
        }
        if (t->cursor > t->length) {
            t->cursor = t->length;
        }
        return t->length ? JIM_UI_TEXT_DONE : JIM_UI_TEXT_USED;
    }
    return JIM_UI_TEXT_USED;
}

void jim_ui_text_draw(const jim_canvas *c, const jim_ui_text *t, const char *title)
{
    const jim_rect a = area_of(c);
    const int cells = t->max + 1, room = a.x1 - a.x0 - 16; /* a cell more than the text: the cursor at its end */
    const int scale = cells * JIM_GLYPH_ADVANCE * 3 <= room ? 3 : cells * JIM_GLYPH_ADVANCE * 2 <= room ? 2 : 1;
    const int advance = JIM_GLYPH_ADVANCE * scale, mid = (a.x0 + a.x1) / 2;
    const int left = mid - (cells * advance) / 2;
    const int bottom = a.y1 - JIM_UI_BAR_H, top = a.y0 + (bottom - a.y0) / 2 - (JIM_GLYPH_H * scale) / 2;
    const int line = top + JIM_GLYPH_H * scale + 3, thick = scale > 1 ? scale - 1 : 1;
    const char *heading = title ? title : "";
    const int tw = jim_text_width(1, heading);
    jim_text(c, mid - tw / 2, a.y0 + 10, 1, heading, JIM_UI_DIM);
    jim_ui_note("text.title", heading, mid - tw / 2, a.y0 + 10, tw, JIM_GLYPH_H);
    const int lit = ((jim_ui_time() - t->moved_ms) & 512u) == 0u;
    const jim_rgb565 choosing = t->choosing >= 0 ? jim_ui_encoder_colour((jim_encoder)t->choosing) : JIM_UI_TEXT;
    for (int i = 0; i < cells; i++) {
        const int x = left + i * advance;
        if (i < t->length) {
            const char ch = t->text[i];
            const char glyph[2] = { ch, 0 };
            const int gx = x + (JIM_GLYPH_W - jim_glyph_width(ch)) * scale / 2; /* proportional: centred in its cell */
            jim_text(c, gx, top, scale, glyph, i == t->cursor && t->choosing >= 0 ? choosing : JIM_UI_TEXT);
        } else if (i < t->max) { /* room left: a dim mark */
            jim_fill(c, x, line, x + JIM_GLYPH_W * scale, line + 1, JIM_UI_LINE);
        }
    }
    if (lit) {
        const int x = left + t->cursor * advance;
        jim_fill(c, x, line, x + JIM_GLYPH_W * scale, line + thick, choosing);
    }
    ui->icons_drawn |= ICON_DRAWN; /* the cursor flashes: frames keep coming */
    char n[12];
    jim_decimal(n, t->cursor);
    jim_ui_note("text", t->text, left, top, cells * advance, line + thick - top);
    jim_ui_note("text.cursor", n, left + t->cursor * advance, top, advance, line + thick - top);
    jim_ui_note("text.choosing", t->choosing >= 0 ? encoder_names[t->choosing] : "none", 0, 0, 0, 0);
    jim_ui_note("text.lit", lit ? "yes" : "no", 0, 0, 0, 0);
}

int jim_ui_text_hints(jim_ui_hint out[JIM_UI_TEXT_HINTS], const char *done)
{
    int n = 0;
    out[n++] = jim_ui_enc_hint(JIM_ENCODER_1, 0, "letters", 0);
    out[n++] = jim_ui_enc_hint(JIM_ENCODER_1, 1, "cancel", 0);
    out[n++] = jim_ui_enc_hint(JIM_ENCODER_2, 0, "digits, - and _", 0);
    out[n++] = jim_ui_enc_hint(JIM_ENCODER_4, 1, done && done[0] ? done : "done", 0);
    out[n++] = jim_ui_key_hint(JIM_UI_KEY_LEFT, "move left", "delete");
    out[n++] = jim_ui_key_hint(JIM_UI_KEY_RIGHT, "next or space", "insert space");
    out[n++] = jim_ui_note_hint("turn to choose the letter at the cursor");
    return n;
}

/* ---- E234: an isolated module's drawing (jim/ui_work.h) ---- */

uint32_t jim_ui_work_bytes(void)
{
    return (uint32_t)sizeof(ui_work);
}

void jim_ui_work_use(void *mem)
{
    if (!mem) {
        ui = &core_ui;
        return;
    }
    ui_work *w = mem;
    w->count = 0;
    w->icons_drawn = 0;
    w->help_scroll_max = 0;
    ui = w;
}

void jim_ui_work_merge(const void *mem)
{
    const ui_work *w = mem;
    int n = w->count;
    n = n < 0 ? 0 : n > JIM_UI_MAX_ITEMS ? JIM_UI_MAX_ITEMS : n;
    for (int i = 0; i < n && core_ui.count < JIM_UI_MAX_ITEMS; i++) {
        const jim_ui_item *from = &w->items[i];
        jim_ui_item *to = &core_ui.items[core_ui.count++];
        *to = *from;
        to->name[JIM_UI_NAME_MAX - 1] = 0; /* each ends inside its own field */
        to->value[JIM_UI_VALUE_MAX - 1] = 0;
    }
    core_ui.icons_drawn |= w->icons_drawn & (ICON_DRAWN | BOLT_DRAWN);
}
