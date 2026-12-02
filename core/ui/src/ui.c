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

void jim_ui_note(const char *name, const char *value, int x, int y, int w, int h)
{
    if (count == JIM_UI_MAX_ITEMS) {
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

void jim_ui_bar(const jim_canvas *c, const char *mode, const char *place, int percent, int charging)
{
    const jim_rect a = area_of(c);
    const int y = a.y1 - JIM_UI_BAR_H + 3;
    jim_fill(c, a.x0, a.y1 - JIM_UI_BAR_H, a.x1, a.y1 - JIM_UI_BAR_H + 1, JIM_UI_LINE);
    char crumbs[JIM_UI_VALUE_MAX];
    jim_str_copy(crumbs, JIM_UI_VALUE_MAX, mode);
    if (place && place[0]) {
        jim_str_append(crumbs, JIM_UI_VALUE_MAX, " / ");
        jim_str_append(crumbs, JIM_UI_VALUE_MAX, place);
    }
    jim_text(c, a.x0 + JIM_UI_MARGIN, y, 1, crumbs, JIM_UI_DIM);
    jim_ui_note("bar.mode", mode, a.x0 + JIM_UI_MARGIN, y, jim_text_width(1, mode), JIM_GLYPH_H);
    jim_ui_note("bar.crumbs", crumbs, a.x0 + JIM_UI_MARGIN, y, jim_text_width(1, crumbs), JIM_GLYPH_H);
    if (percent < 0) {
        return;
    }
    char text[8];
    const int n = jim_decimal(text, percent > 100 ? 100 : percent);
    text[n] = '%';
    text[n + 1] = charging == 1 ? '+' : 0;
    text[n + 2] = 0;
    const int w = jim_text_width(1, text), x = a.x1 - JIM_UI_MARGIN - w;
    jim_text(c, x, y, 1, text, JIM_UI_DIM);
    jim_ui_note("bar.battery", text, x, y, w, JIM_GLYPH_H);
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
    const int label_h = 2 * JIM_GLYPH_H + 6;
    jim_text(c, x + (w - jim_text_width(2, label)) / 2, y, 2, label, JIM_UI_DIM);
    char name[JIM_UI_NAME_MAX];
    jim_str_copy(name, JIM_UI_NAME_MAX, "label.");
    jim_str_append(name, JIM_UI_NAME_MAX, jim_encoder_name(encoder));
    jim_ui_note(name, label, x + (w - jim_text_width(2, label)) / 2, y, jim_text_width(2, label), 2 * JIM_GLYPH_H);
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
