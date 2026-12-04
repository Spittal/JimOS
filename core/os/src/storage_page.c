#include "storage_page.h"

#include "jim/module.h"

static const char *const part_names[JIM_STORAGE_PARTS] = { "stock firmware", "samples", "sounds", "album",
                                                           "setup",          "other",   "free",   "bad blocks" };
static const char *const part_keys[JIM_STORAGE_PARTS] = { "stock", "samples", "sounds", "album",
                                                          "setup", "other",   "free",   "bad" };

JIM_COLD static uint32_t add(uint32_t a, uint32_t b) /* saturating */
{
    return a + b < a ? 0xFFFFFFFFu : a + b;
}

JIM_COLD void jim_storage_view_of(const jim_storage_info *info, const jim_storage_use *use, const jim_storage_item *items,
                                  int item_count, jim_storage_view *out)
{
    /* every byte set (padding included), so two views compare as memory */
    uint8_t *raw = (uint8_t *)out;
    for (unsigned i = 0; i < sizeof *out; i++) {
        raw[i] = 0;
    }
    out->items = -1;
    out->simulated = info ? info->simulated : 0;
    out->state = !info ? JIM_STORAGE_NONE : !info->ready ? JIM_STORAGE_READING : JIM_STORAGE_READY;
    if (out->state != JIM_STORAGE_READY) {
        return;
    }
    out->area = info->area_bytes != 0;
    out->store_capacity = info->store_capacity;
    out->store_used = info->store_used;
    const uint32_t album = add(use->album, info->streamed_bytes);
    const uint32_t kinds = add(add(use->samples, use->sounds), add(album, use->setup));
    uint32_t jimos, others;
    if (out->area) { /* the stock area: the bar spans it */
        jimos = info->jimos_bytes > kinds ? info->jimos_bytes : kinds;
        others = add(info->stock_bytes, info->bad_bytes);
        out->whole = add(others, jimos) > info->area_bytes ? add(others, jimos) : info->area_bytes;
        out->parts[JIM_STORAGE_STOCK] = info->stock_bytes;
        out->parts[JIM_STORAGE_BAD] = info->bad_bytes;
    } else { /* the small-file store alone */
        const uint32_t held = add(info->store_used, info->streamed_bytes);
        jimos = held > kinds ? held : kinds;
        others = 0;
        out->whole = jimos > info->store_capacity ? jimos : info->store_capacity;
    }
    /* free: the rest (as the platform counts it; less what the store holds but hasn't saved yet) */
    out->parts[JIM_STORAGE_FREE] = out->whole - others - jimos;
    const uint32_t free = out->parts[JIM_STORAGE_FREE];
    out->reserve = !out->area ? 0u : info->reserve_bytes < free ? info->reserve_bytes : free;
    out->parts[JIM_STORAGE_SAMPLES] = use->samples;
    out->parts[JIM_STORAGE_SOUNDS] = use->sounds;
    out->parts[JIM_STORAGE_ALBUM] = album;
    out->parts[JIM_STORAGE_SETUP] = use->setup;
    out->parts[JIM_STORAGE_OTHER] = jimos - kinds;
    /* the stock firmware's items, largest first (then by name, for a steady order) */
    if (!out->area || item_count < 0) {
        return;
    }
    out->items = item_count < (int)JIM_STORAGE_ITEMS_MAX ? item_count : (int)JIM_STORAGE_ITEMS_MAX;
    uint32_t listed = 0;
    for (int i = 0; i < out->items; i++) {
        jim_storage_item it = items[i];
        it.name[JIM_STORAGE_ITEM_NAME - 1u] = 0;
        int k = i;
        for (; k > 0; k--) {
            const jim_storage_item *p = &out->item[k - 1];
            int before = it.bytes > p->bytes;
            if (it.bytes == p->bytes) {
                unsigned n = 0;
                while (it.name[n] && it.name[n] == p->name[n]) {
                    n++;
                }
                before = (uint8_t)it.name[n] < (uint8_t)p->name[n];
            }
            if (!before) {
                break;
            }
            out->item[k] = *p;
        }
        out->item[k] = it;
        listed = add(listed, it.bytes);
    }
    out->stock_rest = info->stock_bytes > listed ? info->stock_bytes - listed : 0u;
}

JIM_COLD void jim_storage_format_mb(uint32_t bytes, char *out, int max)
{
    const uint32_t tenths = ((bytes >> 10) * 10u + 512u) >> 10;
    char n[12];
    if (!bytes) {
        jim_str_copy(out, max, "0 MB");
        return;
    }
    if (!tenths) {
        jim_str_copy(out, max, "<0.1 MB");
        return;
    }
    jim_decimal(n, (int32_t)(tenths / 10u));
    jim_str_copy(out, max, n);
    jim_str_append(out, max, ".");
    jim_decimal(n, (int32_t)(tenths % 10u));
    jim_str_append(out, max, n);
    jim_str_append(out, max, " MB");
}

/* The rows, in order: the stock firmware and its items (or that they aren't known), JimOS and its kinds, free, bad
 * blocks, the total, the small-file store. Without a stock area, JimOS's, free, the total and the store. */
JIM_COLD int jim_storage_page_rows(const jim_storage_view *view)
{
    if (view->state != JIM_STORAGE_READY) {
        return 0;
    }
    const int stock = view->area ? 1 + (view->items < 0 ? 1 : view->items + 1) : 0;
    return stock + 1 + 5 + 1 + (view->area ? 1 : 0) + 2;
}

JIM_COLD static void set(jim_storage_row *r, int kind, int part, int indent, const char *name, const char *key,
                         uint32_t bytes)
{
    r->kind = kind;
    r->part = part;
    r->indent = indent;
    r->item = -1;
    jim_str_copy(r->name, sizeof r->name, name);
    jim_str_copy(r->key, sizeof r->key, key);
    jim_storage_format_mb(bytes, r->value, sizeof r->value);
}

JIM_COLD int jim_storage_page_row(const jim_storage_view *view, int index, jim_storage_row *out)
{
    if (index < 0 || index >= jim_storage_page_rows(view)) {
        return -1;
    }
    int at = index;
    if (view->area) {
        if (at == 0) {
            set(out, JIM_STORAGE_ROW_STOCK, JIM_STORAGE_STOCK, 0, "stock firmware", "stock",
                view->parts[JIM_STORAGE_STOCK]);
            return 0;
        }
        at--;
        if (view->items < 0) {
            if (at == 0) { /* known once a start has read the whole area (the platform arranges it) */
                set(out, JIM_STORAGE_ROW_UNKNOWN, -1, 1, "items: next start", "stock.items", 0);
                jim_str_copy(out->value, sizeof out->value, "");
                return 0;
            }
            at--;
        } else {
            if (at < view->items) {
                char name[JIM_STORAGE_ITEM_NAME + 2], key[JIM_UI_NAME_MAX];
                jim_str_copy(name, sizeof name, "/");
                jim_str_append(name, sizeof name, view->item[at].name);
                jim_str_copy(key, sizeof key, "item.");
                jim_str_append(key, sizeof key, view->item[at].name);
                set(out, JIM_STORAGE_ROW_ITEM, -1, 1, name, key, view->item[at].bytes);
                out->item = at;
                return 0;
            }
            at -= view->items;
            if (at == 0) {
                set(out, JIM_STORAGE_ROW_REST, -1, 1, "old copies, other", "stock.rest", view->stock_rest);
                return 0;
            }
            at--;
        }
    }
    if (at == 0) {
        uint32_t jimos = 0;
        for (int p = JIM_STORAGE_SAMPLES; p <= JIM_STORAGE_OTHER; p++) {
            jimos = add(jimos, view->parts[p]);
        }
        set(out, JIM_STORAGE_ROW_JIMOS, -1, 0, "jimos", "jimos", jimos);
        return 0;
    }
    at--;
    if (at < 5) {
        const int p = JIM_STORAGE_SAMPLES + at;
        set(out, JIM_STORAGE_ROW_PART, p, 1, part_names[p], part_keys[p], view->parts[p]);
        return 0;
    }
    at -= 5;
    if (at == 0) {
        set(out, JIM_STORAGE_ROW_PART, JIM_STORAGE_FREE, 0, "free", "free", view->parts[JIM_STORAGE_FREE]);
        return 0;
    }
    at--;
    if (view->area) {
        if (at == 0) {
            set(out, JIM_STORAGE_ROW_PART, JIM_STORAGE_BAD, 0, "bad blocks", "bad", view->parts[JIM_STORAGE_BAD]);
            return 0;
        }
        at--;
    }
    if (at == 0) {
        set(out, JIM_STORAGE_ROW_TOTAL, -1, 0, "total", "total", view->whole);
        return 0;
    }
    set(out, JIM_STORAGE_ROW_STORE, -1, 0, "small files", "store", view->store_used); /* "1.2/6.0 MB" */
    for (int k = 0; out->value[k]; k++) {
        if (out->value[k] == ' ') {
            out->value[k] = 0;
        }
    }
    char more[16];
    jim_storage_format_mb(view->store_capacity, more, sizeof more);
    jim_str_append(out->value, sizeof out->value, "/");
    jim_str_append(out->value, sizeof out->value, more);
    return 0;
}

JIM_COLD static jim_rgb565 part_colour(int part)
{
    switch (part) {
    case JIM_STORAGE_STOCK:
        return JIM_GREY;
    case JIM_STORAGE_SAMPLES:
        return jim_ui_encoder_colour(JIM_ENCODER_1);
    case JIM_STORAGE_SOUNDS:
        return jim_ui_encoder_colour(JIM_ENCODER_2);
    case JIM_STORAGE_ALBUM:
        return jim_ui_encoder_colour(JIM_ENCODER_4);
    case JIM_STORAGE_SETUP:
        return JIM_UI_ACCENT;
    case JIM_STORAGE_OTHER:
        return jim_ui_encoder_colour(JIM_ENCODER_3);
    case JIM_STORAGE_BAD:
        return JIM_RGB(200, 40, 40);
    default:
        return JIM_UI_LINE; /* free */
    }
}

JIM_COLD static jim_rect page_area(const jim_canvas *c)
{
    const jim_rect s = jim_ui_safe();
    if (s.x1 > s.x0 && s.y1 > s.y0) {
        return s;
    }
    const jim_rect whole = { c->x0, c->y0, c->x0 + c->width, c->y0 + c->height };
    return whole;
}

#define BAR_H 12
#define ROW_H 13
#define SWATCH 7
#define INDENT 12

JIM_COLD void jim_storage_page_draw(const jim_canvas *c, const jim_storage_view *view, int selected)
{
    const jim_rect a = page_area(c);
    if (view->state != JIM_STORAGE_READY) {
        const char *title = view->state == JIM_STORAGE_READING ? "reading storage" : "no storage";
        jim_ui_note("storage", view->state == JIM_STORAGE_READING ? "reading" : "none", a.x0, a.y0, a.x1 - a.x0,
                    a.y1 - a.y0);
        jim_ui_empty(c, title, 0, 0);
        return;
    }
    jim_ui_note("storage", "ready", a.x0, a.y0, a.x1 - a.x0, a.y1 - a.y0);
    const int x0 = a.x0 + JIM_UI_MARGIN, x1 = a.x1 - JIM_UI_MARGIN, w = x1 - x0;
    int y = a.y0 + 6;
    /* the bar: each part's share of the whole, at least a pixel if it has any (in KB: no overflow) */
    const uint32_t whole_kb = view->whole >> 10;
    uint32_t cum = 0;
    int at = x0;
    for (int i = 0; i < JIM_STORAGE_PARTS; i++) {
        cum += view->parts[i] >> 10;
        int end = whole_kb ? x0 + (int)((cum > whole_kb ? whole_kb : cum) * (uint32_t)w / whole_kb) : x0;
        end = view->parts[i] && end <= at ? at + 1 : end;
        end = end > x1 || (i + 1 == JIM_STORAGE_PARTS && whole_kb) ? x1 : end;
        if (end > at) {
            jim_fill(c, at, y, end, y + BAR_H, part_colour(i));
        }
        char key[JIM_UI_NAME_MAX], n[12];
        jim_str_copy(key, sizeof key, "storage.bar.");
        jim_str_append(key, sizeof key, part_keys[i]);
        jim_decimal(n, end - at);
        jim_ui_note(key, n, at, y, end - at, BAR_H);
        at = end;
    }
    y += BAR_H + 6;
    /* the list, scrolled so the selected row shows (as jim_ui_list) */
    const int count = jim_storage_page_rows(view), y1 = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR;
    const int fits = (y1 - y) / ROW_H;
    selected = selected < 0 ? 0 : selected >= count ? count - 1 : selected;
    int first = selected - fits + 1;
    first = first < 0 ? 0 : first;
    char n[12];
    jim_decimal(n, count);
    jim_ui_note("storage.rows", n, x0, y, w, y1 - y);
    for (int i = first; i < count && i < first + fits; i++, y += ROW_H) {
        jim_storage_row r;
        (void)jim_storage_page_row(view, i, &r);
        if (i == selected) {
            jim_fill(c, x0, y, x1, y + ROW_H - 2, JIM_UI_LINE);
            jim_fill(c, x0, y, x0 + 3, y + ROW_H - 2, jim_ui_encoder_colour(JIM_ENCODER_4)); /* orange scrolls */
            jim_ui_note("storage.selected", r.name, x0, y, w, ROW_H - 2);
        }
        const int ty = y + (ROW_H - 2 - JIM_GLYPH_H) / 2, sx = x0 + 8 + r.indent * INDENT;
        if (r.part >= 0) {
            jim_fill(c, sx, ty, sx + SWATCH, ty + SWATCH, part_colour(r.part));
            if (r.part == JIM_STORAGE_FREE) {
                jim_frame(c, sx, ty, sx + SWATCH, ty + SWATCH, JIM_UI_DIM);
            }
        }
        const int group = r.kind == JIM_STORAGE_ROW_STOCK || r.kind == JIM_STORAGE_ROW_JIMOS ||
                          r.kind == JIM_STORAGE_ROW_TOTAL;
        jim_text(c, sx + SWATCH + 5, ty, 1, r.name, i == selected || group ? JIM_UI_TEXT : JIM_UI_DIM);
        const int vw = jim_text_width(1, r.value);
        jim_text(c, x1 - 6 - vw, ty, 1, r.value, i == selected || group ? JIM_UI_TEXT : JIM_UI_DIM);
        char key[JIM_UI_NAME_MAX];
        jim_str_copy(key, sizeof key, "storage.");
        jim_str_append(key, sizeof key, r.key);
        jim_ui_note(key, r.value[0] ? r.value : "unknown", x0, y, w, ROW_H - 2);
    }
}

JIM_COLD int jim_storage_page_hints(const jim_storage_view *view, jim_ui_hint *hints, int max, char *line,
                                    int line_max)
{
    int n = 0;
    if (n < max && view->state == JIM_STORAGE_READY) {
        hints[n++] = jim_ui_enc_hint(JIM_ENCODER_4, 0, "scroll list", 0);
    }
    if (n < max) {
        hints[n++] = jim_ui_enc_hint(JIM_ENCODER_1, 1, "back to settings", 0);
    }
    if (n < max) {
        hints[n++] = jim_ui_note_hint("a mode key leaves settings");
    }
    if (view->state != JIM_STORAGE_READY) {
        return n;
    }
    if (n < max && view->area) {
        hints[n++] = jim_ui_note_hint("stock firmware: the stock os's files");
    }
    if (n < max && view->reserve) {
        jim_storage_format_mb(view->reserve, line, line_max);
        jim_str_append(line, line_max, " of free is kept for the stock os");
        hints[n++] = jim_ui_note_hint(line);
    }
    if (n < max) {
        hints[n++] = jim_ui_note_hint("small files: presets, samples, setup");
    }
    return n;
}
