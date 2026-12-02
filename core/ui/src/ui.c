#include "jim/ui.h"

static jim_ui_item items[JIM_UI_MAX_ITEMS];
static int count;
static jim_rect safe = { 0, 0, 1 << 14, 1 << 14 }; /* everything, until set */
static int safe_set;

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
    count = 0;
}

static int recording = 1;

void jim_ui_set_recording(int on)
{
    recording = on;
}

void jim_ui_note(const char *name, const char *value, int x, int y, int w, int h)
{
    if (!recording || count == JIM_UI_MAX_ITEMS) {
        return;
    }
    jim_ui_item *item = &items[count++];
    jim_str_copy(item->name, JIM_UI_NAME_MAX, name);
    jim_str_copy(item->value, JIM_UI_VALUE_MAX, value);
    item->x = (int16_t)x;
    item->y = (int16_t)y;
    item->w = (int16_t)w;
    item->h = (int16_t)h;
}

int jim_ui_count(void)
{
    return count;
}

const jim_ui_item *jim_ui_item_at(int index)
{
    return index >= 0 && index < count ? &items[index] : 0;
}

const jim_ui_item *jim_ui_find(const char *name)
{
    for (int i = 0; i < count; i++) {
        if (jim_str_equal(items[i].name, name)) {
            return &items[i];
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

#define ROW_H 15

void jim_ui_list(const jim_canvas *c, const jim_ui_row *rows, int row_count, int selected)
{
    const jim_rect a = area_of(c);
    const int y0 = a.y0 + 6, y1 = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR;
    const int fits = (y1 - y0) / ROW_H;
    selected = selected < 0 ? 0 : selected >= row_count ? row_count - 1 : selected;
    int first = selected - fits + 1;
    first = first < 0 ? 0 : first;
    char n[12];
    jim_decimal(n, row_count);
    jim_ui_note("list.rows", n, a.x0, y0, a.x1 - a.x0, y1 - y0);
    for (int i = first; i < row_count && i < first + fits; i++) {
        const int y = y0 + (i - first) * ROW_H;
        const int x0 = a.x0 + JIM_UI_MARGIN, x1 = a.x1 - JIM_UI_MARGIN;
        if (i == selected) {
            jim_fill(c, x0, y, x1, y + ROW_H - 2, JIM_UI_LINE);
            jim_fill(c, x0, y, x0 + 3, y + ROW_H - 2, jim_ui_encoder_colour(JIM_ENCODER_1));
        }
        const int ty = y + (ROW_H - 2 - JIM_GLYPH_H) / 2;
        jim_text(c, x0 + 8, ty, 1, rows[i].name, i == selected ? JIM_UI_TEXT : JIM_UI_DIM);
        const jim_rgb565 orange = i == selected ? jim_ui_encoder_colour(JIM_ENCODER_4) : JIM_UI_DIM;
        int right = x1 - 10; /* where the value or the arrow starts */
        if (rows[i].value && rows[i].value[0]) {
            const int w = jim_text_width(1, rows[i].value);
            right = x1 - 6 - w;
            jim_text(c, right, ty, 1, rows[i].value, orange);
        } else {
            jim_ui_arrow(c, right, ty, 1, jim_ui_encoder_colour(JIM_ENCODER_4)); /* opens something: an orange click, always orange */
        }
        /* E100: the row's bars, right to left: orange next to the arrow, then white, then green */
        static const char *const bar_names[3] = { "list.green", "list.white", "list.orange" };
        for (int b = 2; b >= 0; b--) {
            if (!rows[i].bars[b]) {
                continue;
            }
            const int v = rows[i].bars[b] - 1, bw = 24, bx = right - 6 - bw, by = ty + 1, bh = JIM_GLYPH_H - 2;
            const jim_rgb565 colour = jim_ui_encoder_colour((jim_encoder)(JIM_ENCODER_2 + b));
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
        }
    }
}

void jim_ui_bar(const jim_canvas *c, const char *mode, const char *place, int percent, int charging, int back,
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
        char text[8];
        const int n = jim_decimal(text, percent > 100 ? 100 : percent);
        text[n] = '%';
        text[n + 1] = charging == 1 ? '+' : 0;
        text[n + 2] = 0;
        const int w = jim_text_width(1, text);
        right -= w;
        jim_text(c, right, y, 1, text, JIM_UI_DIM);
        jim_ui_note("bar.battery", text, right, y, w, JIM_GLYPH_H);
        right -= 10;
    }
    if (status && status[0]) {
        const int w = jim_text_width(1, status);
        jim_text(c, right - w, y, 1, status, JIM_UI_TEXT);
        jim_ui_note("bar.status", status, right - w, y, w, JIM_GLYPH_H);
    }
}

void jim_ui_encoder_bar(const jim_canvas *c, jim_encoder encoder, int x, int y, int w, int h, int value, int max)
{
    const jim_rgb565 colour = jim_ui_encoder_colour(encoder);
    const int label_h = 2 * JIM_GLYPH_H + 6;
    const int bar_w = w / 3, x0 = x + (w - bar_w) / 2, x1 = x0 + bar_w;
    const int top = y, bottom = y + h - label_h;
    if (value < 0) value = 0;
    if (value > max) value = max;
    jim_frame(c, x0 - 2, top - 2, x1 + 2, bottom + 2, JIM_UI_LINE);
    jim_fill(c, x0, bottom - (bottom - top) * value / (max ? max : 1), x1, bottom, colour);
    char text[12];
    jim_decimal(text, value);
    jim_text(c, x + (w - jim_text_width(2, text)) / 2, bottom + 6, 2, text, colour);
    char name[JIM_UI_NAME_MAX];
    jim_str_copy(name, JIM_UI_NAME_MAX, "encoder.");
    jim_str_append(name, JIM_UI_NAME_MAX, jim_encoder_name(encoder));
    jim_ui_note(name, text, x0, top, bar_w, h);
}

void jim_ui_param_bar(const jim_canvas *c, jim_encoder encoder, int x, int y, int w, int h, int value, int max,
                      const char *label)
{
    const int label_h = JIM_GLYPH_H + 6;
    jim_text(c, x + (w - jim_text_width(1, label)) / 2, y, 1, label, JIM_UI_DIM);
    char name[JIM_UI_NAME_MAX];
    jim_str_copy(name, JIM_UI_NAME_MAX, "label.");
    jim_str_append(name, JIM_UI_NAME_MAX, jim_encoder_name(encoder));
    jim_ui_note(name, label, x + (w - jim_text_width(1, label)) / 2, y, jim_text_width(1, label), JIM_GLYPH_H);
    jim_ui_encoder_bar(c, encoder, x, y + label_h, w, h - label_h, value, max);
}

void jim_ui_help(const jim_canvas *c, const char *title, const char *const *lines, int lines_count)
{
    const jim_rect a = area_of(c);
    const int x0 = a.x0 + 16, y0 = a.y0 + 6, x1 = a.x1 - 16, y1 = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR;
    jim_fill(c, x0, y0, x1, y1, JIM_BLACK);
    jim_frame(c, x0, y0, x1, y1, JIM_UI_TEXT);
    jim_text(c, x0 + 8, y0 + 8, 2, title, JIM_UI_TEXT);
    for (int i = 0; i < lines_count && i < 8; i++) {
        jim_text(c, x0 + 8, y0 + 32 + i * 12, 1, lines[i], JIM_UI_DIM);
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
}

void jim_ui_icon(const jim_canvas *c, int cx, int cy, jim_encoder encoder, int press)
{
    const jim_rgb565 colour = jim_ui_encoder_colour(encoder);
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

void jim_ui_hints(const jim_canvas *c, const char *title, const jim_ui_hint *hints, int hint_count)
{
    const jim_rect a = area_of(c);
    const int x0 = a.x0 + 16, y0 = a.y0 + 6, x1 = a.x1 - 16, y1 = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR;
    jim_fill(c, x0, y0, x1, y1, JIM_BLACK);
    jim_frame(c, x0, y0, x1, y1, JIM_UI_TEXT);
    jim_text(c, x0 + 8, y0 + 8, 2, title, JIM_UI_TEXT);
    static const char *const names[JIM_ENCODER_COUNT] = { "blue", "green", "white", "orange" };
    const int half = x0 + (x1 - x0) / 2; /* the shift variant's column */
    for (int i = 0; i < hint_count && i < 7; i++) {
        const int cy = y0 + 34 + i * 13;
        const jim_ui_hint *h = &hints[i];
        char note[JIM_UI_VALUE_MAX];
        note[0] = 0;
        const int control = h->encoder >= 0 && h->encoder < (int)JIM_ENCODER_COUNT;
        if (!control) { /* a line of text */
            jim_text(c, x0 + 8, cy - JIM_GLYPH_H / 2, 1, h->text ? h->text : "", JIM_UI_DIM);
            jim_str_copy(note, JIM_UI_VALUE_MAX, h->text ? h->text : "");
        } else {
            /* columns: shift's arrow, the encoder's icon, the text: the same on every line */
            if (h->text && h->text[0]) {
                if (h->shift) {
                    jim_ui_icon_shift(c, x0 + 14, cy);
                    jim_str_copy(note, JIM_UI_VALUE_MAX, "shift+");
                }
                jim_ui_icon(c, x0 + 26, cy, (jim_encoder)h->encoder, h->press);
                jim_text(c, x0 + 42, cy - JIM_GLYPH_H / 2, 1, h->text, JIM_UI_DIM);
                jim_str_append(note, JIM_UI_VALUE_MAX, names[h->encoder]);
                jim_str_append(note, JIM_UI_VALUE_MAX, h->press ? " click: " : " turn: ");
                jim_str_append(note, JIM_UI_VALUE_MAX, h->text);
            }
            if (h->shifted && h->shifted[0]) { /* the same control with shift: after it, on the same line */
                jim_ui_icon_shift(c, half, cy);
                jim_ui_icon(c, half + 12, cy, (jim_encoder)h->encoder, h->press);
                jim_text(c, half + 28, cy - JIM_GLYPH_H / 2, 1, h->shifted, JIM_UI_DIM);
                if (note[0]) {
                    jim_str_append(note, JIM_UI_VALUE_MAX, " | shift: ");
                } else {
                    jim_str_copy(note, JIM_UI_VALUE_MAX, "shift+");
                    jim_str_append(note, JIM_UI_VALUE_MAX, names[h->encoder]);
                    jim_str_append(note, JIM_UI_VALUE_MAX, h->press ? " click: " : " turn: ");
                }
                jim_str_append(note, JIM_UI_VALUE_MAX, h->shifted);
            }
        }
        char name[JIM_UI_NAME_MAX], n[12];
        jim_str_copy(name, JIM_UI_NAME_MAX, "hint.");
        jim_decimal(n, i);
        jim_str_append(name, JIM_UI_NAME_MAX, n);
        jim_ui_note(name, note, x0, cy - 6, x1 - x0, 12);
    }
    jim_ui_note("help", title, x0, y0, x1 - x0, y1 - y0);
}
