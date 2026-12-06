#include "storage_page.h"

#include "jim/module.h"

static const char *const part_names[JIM_STORAGE_PARTS] = { "samples", "sounds", "album", "setup",
                                                           "other",   "free",   "bad blocks" };
static const char *const part_keys[JIM_STORAGE_PARTS] = { "samples", "sounds", "album", "setup",
                                                          "other",   "free",   "bad" };

JIM_COLD static uint32_t add(uint32_t a, uint32_t b) /* saturating */
{
    return a + b < a ? 0xFFFFFFFFu : a + b;
}

JIM_COLD void jim_storage_view_of(const jim_storage_info *info, const jim_storage_use *use, jim_storage_view *out)
{
    /* every byte set (padding included), so two views compare as memory */
    uint8_t *raw = (uint8_t *)out;
    for (unsigned i = 0; i < sizeof *out; i++) {
        raw[i] = 0;
    }
    out->simulated = info ? info->simulated : 0;
    out->state = !info ? JIM_STORAGE_NONE : !info->ready ? JIM_STORAGE_READING : JIM_STORAGE_READY;
    if (out->state != JIM_STORAGE_READY) {
        return;
    }
    const uint32_t kinds = add(add(use->samples, use->sounds), add(use->album, use->setup));
    const uint32_t free = info->free_bytes < info->total_bytes ? info->free_bytes : info->total_bytes;
    uint32_t used = info->total_bytes - free;
    used = used > kinds ? used : kinds; /* (files still queued may not have left the free part yet) */
    out->parts[JIM_STORAGE_FREE] = info->total_bytes - (used < info->total_bytes ? used : info->total_bytes);
    out->parts[JIM_STORAGE_BAD] = info->bad_bytes;
    out->whole = add(add(used, out->parts[JIM_STORAGE_FREE]), info->bad_bytes);
    out->reserve = info->reserve_bytes < out->parts[JIM_STORAGE_FREE] ? info->reserve_bytes : out->parts[JIM_STORAGE_FREE];
    out->parts[JIM_STORAGE_SAMPLES] = use->samples;
    out->parts[JIM_STORAGE_SOUNDS] = use->sounds;
    out->parts[JIM_STORAGE_ALBUM] = use->album;
    out->parts[JIM_STORAGE_SETUP] = use->setup;
    out->parts[JIM_STORAGE_OTHER] = used - kinds;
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

/* The rows, in order: used and its kinds, free, bad blocks, the total. */
JIM_COLD int jim_storage_page_rows(const jim_storage_view *view)
{
    return view->state == JIM_STORAGE_READY ? 1 + 5 + 3 : 0;
}

JIM_COLD static void set(jim_storage_row *r, int kind, int part, int indent, const char *name, const char *key,
                         uint32_t bytes)
{
    r->kind = kind;
    r->part = part;
    r->indent = indent;
    jim_str_copy(r->name, sizeof r->name, name);
    jim_str_copy(r->key, sizeof r->key, key);
    jim_storage_format_mb(bytes, r->value, sizeof r->value);
}

JIM_COLD int jim_storage_page_row(const jim_storage_view *view, int index, jim_storage_row *out)
{
    if (index < 0 || index >= jim_storage_page_rows(view)) {
        return -1;
    }
    if (index == 0) {
        uint32_t used = 0;
        for (int p = JIM_STORAGE_SAMPLES; p <= JIM_STORAGE_OTHER; p++) {
            used = add(used, view->parts[p]);
        }
        set(out, JIM_STORAGE_ROW_USED, -1, 0, "used", "used", used);
    } else if (index <= 5) {
        const int p = JIM_STORAGE_SAMPLES + index - 1;
        set(out, JIM_STORAGE_ROW_PART, p, 1, part_names[p], part_keys[p], view->parts[p]);
    } else if (index == 6) {
        set(out, JIM_STORAGE_ROW_PART, JIM_STORAGE_FREE, 0, "free", "free", view->parts[JIM_STORAGE_FREE]);
    } else if (index == 7) {
        set(out, JIM_STORAGE_ROW_PART, JIM_STORAGE_BAD, 0, "bad blocks", "bad", view->parts[JIM_STORAGE_BAD]);
    } else {
        set(out, JIM_STORAGE_ROW_TOTAL, -1, 0, "total", "total", view->whole);
    }
    return 0;
}

JIM_COLD static jim_rgb565 part_colour(int part)
{
    switch (part) {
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
        const int group = r.kind == JIM_STORAGE_ROW_USED || r.kind == JIM_STORAGE_ROW_TOTAL;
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
    if (n < max && view->state == JIM_STORAGE_READY) {
        hints[n++] = jim_ui_key_hint(JIM_UI_KEY_T3, "disk mode", 0);
    }
    if (view->state != JIM_STORAGE_READY) {
        return n;
    }
    if (n < max && view->reserve) {
        jim_storage_format_mb(view->reserve, line, line_max);
        jim_str_append(line, line_max, " of free is kept for te-boot");
        hints[n++] = jim_ui_note_hint(line);
    }
    return n;
}

/* ---- disk mode's page ---- */

#if defined(__bfin__)
#define MAIN_LOOP_DATA __attribute__((section(".sdram"))) /* main loop only: SDRAM, not L1 (set at use) */
#else
#define MAIN_LOOP_DATA
#endif

JIM_COLD static void kb_line(char *out, int max, const char *a, uint32_t kb, const char *b, uint32_t kb2)
{
    char n[16];
    jim_str_copy(out, max, a);
    jim_storage_format_mb(kb < (4u << 20) ? kb << 10 : 0xFFFFFFFFu, n, (int)sizeof n);
    jim_str_append(out, max, n);
    if (b) {
        jim_str_append(out, max, b);
        jim_storage_format_mb(kb2 < (4u << 20) ? kb2 << 10 : 0xFFFFFFFFu, n, (int)sizeof n);
        jim_str_append(out, max, n);
    }
}

JIM_COLD void jim_disk_page_draw(const jim_canvas *c, const jim_disk_info *info, int asked)
{
    static char lines[3][JIM_UI_VALUE_MAX] MAIN_LOOP_DATA;
    jim_ui_hint h[5];
    int n = 0;
    const char *title = "disk mode";
    switch (info->state) {
    case JIM_DISK_MODE_STARTING:
        title = "starting";
        h[n++] = jim_ui_note_hint("disk mode");
        break;
    case JIM_DISK_MODE_ON:
        if (asked) {
            title = "not ejected";
            h[n++] = jim_ui_note_hint("eject the disk on the computer first");
            h[n++] = jim_ui_note_hint("or press again to leave anyway");
            break;
        }
        if (!info->connected) {
            h[n++] = jim_ui_note_hint("connect usb to a computer");
            h[n++] = jim_ui_note_hint("the files show up as the disk jimos");
            kb_line(lines[0], JIM_UI_VALUE_MAX, "room for ", info->room_kb, 0, 0);
            h[n++] = jim_ui_note_hint(lines[0]);
            break;
        }
        title = "on the computer";
        kb_line(lines[0], JIM_UI_VALUE_MAX, "read ", info->read_kb, ", written ", info->written_kb);
        h[n++] = jim_ui_note_hint(lines[0]);
        kb_line(lines[1], JIM_UI_VALUE_MAX, "room for ", info->room_kb, 0, 0);
        h[n++] = jim_ui_note_hint(lines[1]);
        h[n++] = jim_ui_note_hint("eject it there, then press a mode key");
        break;
    case JIM_DISK_MODE_SAVING: {
        title = "saving";
        h[n++] = jim_ui_note_hint("the computer's changes");
        char a[12], b[12];
        jim_decimal(a, (int32_t)(info->done < info->todo ? info->done + 1u : info->done));
        jim_decimal(b, (int32_t)info->todo);
        jim_str_copy(lines[0], JIM_UI_VALUE_MAX, "file ");
        jim_str_append(lines[0], JIM_UI_VALUE_MAX, a);
        jim_str_append(lines[0], JIM_UI_VALUE_MAX, " of ");
        jim_str_append(lines[0], JIM_UI_VALUE_MAX, b);
        if (info->todo) {
            h[n++] = jim_ui_note_hint(lines[0]);
        }
        break;
    }
    case JIM_DISK_MODE_FAILED:
        title = "can't start";
        h[n++] = jim_ui_note_hint("too many files for disk mode");
        h[n++] = jim_ui_note_hint("a mode key goes back");
        break;
    default:
        break;
    }
    jim_ui_empty(c, title, h, n);
}

JIM_COLD int jim_disk_page_hints(const jim_disk_info *info, jim_ui_hint *hints, int max)
{
    int n = 0;
    if (n < max) {
        hints[n++] = jim_ui_note_hint("the files are on the computer as a disk");
    }
    if (n < max) {
        hints[n++] = jim_ui_note_hint("changes are saved when it is ejected");
    }
    if (n < max && info->state == JIM_DISK_MODE_ON) {
        hints[n++] = jim_ui_note_hint("a mode key leaves (eject first)");
    }
    if (n < max) {
        hints[n++] = jim_ui_note_hint("the keys play nothing meanwhile");
    }
    return n;
}
