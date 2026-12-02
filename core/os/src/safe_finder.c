#include "safe_finder.h"

#include "jim/hal.h"
#include "jim/ui.h"

static int edge[4]; /* left, top, right, bottom: the outermost pixel of each, inclusive */
static int screen_w, screen_h;

static const char *const names[4] = { "left", "top", "right", "bottom" };

static void log_edges(void)
{
    char line[96], n[12];
    line[0] = 0;
    for (int i = 0; i < 4; i++) {
        if (i) {
            jim_str_append(line, sizeof line, " ");
        }
        jim_str_append(line, sizeof line, names[i]);
        jim_str_append(line, sizeof line, " ");
        jim_decimal(n, edge[i]);
        jim_str_append(line, sizeof line, n);
    }
    const jim_rect r = jim_safe_finder_rect();
    const int v[4] = { r.x0, r.y0, r.x1, r.y1 };
    jim_str_append(line, sizeof line, " rect ");
    for (int i = 0; i < 4; i++) {
        jim_decimal(n, v[i]);
        jim_str_append(line, sizeof line, n);
        if (i < 3) {
            jim_str_append(line, sizeof line, ",");
        }
    }
    jim_hal_log(JIM_LOG_INFO, "safe", line);
}

void jim_safe_finder_open(jim_rect safe, int width, int height)
{
    screen_w = width;
    screen_h = height;
    edge[0] = safe.x0;
    edge[1] = safe.y0;
    edge[2] = safe.x1 - 1;
    edge[3] = safe.y1 - 1;
    log_edges();
}

jim_rect jim_safe_finder_rect(void)
{
    const jim_rect r = { edge[0], edge[1], edge[2] + 1, edge[3] + 1 };
    return r;
}

int jim_safe_finder_turn(const jim_input *event)
{
    if (event->kind != JIM_INPUT_TURN || event->id >= 4) {
        return 0;
    }
    const int i = event->id;
    const int max = (i == 0 || i == 2) ? screen_w - 1 : screen_h - 1;
    /* Clockwise moves right or down, for every line. A line never crosses its opposite. */
    int v = edge[i] + event->delta;
    const int lo = i == 2 ? edge[0] + 1 : i == 3 ? edge[1] + 1 : 0;
    const int hi = i == 0 ? edge[2] - 1 : i == 1 ? edge[3] - 1 : max;
    v = v < lo ? lo : v > hi ? hi : v;
    if (v == edge[i]) {
        return 0;
    }
    edge[i] = v;
    log_edges();
    return 1;
}

void jim_safe_finder_draw(const jim_canvas *c)
{
    char n[12], name[JIM_UI_NAME_MAX];
    jim_fill(c, 0, 0, screen_w, screen_h, JIM_BLACK);
    /* A faint grid every 10 pixels, to judge the lines against. */
    for (int x = 0; x < screen_w; x += 10) {
        jim_fill(c, x, 0, x + 1, screen_h, JIM_DARK);
    }
    for (int y = 0; y < screen_h; y += 10) {
        jim_fill(c, 0, y, screen_w, y + 1, JIM_DARK);
    }
    jim_fill(c, edge[0], 0, edge[0] + 1, screen_h, jim_ui_encoder_colour(JIM_ENCODER_1));
    jim_fill(c, 0, edge[1], screen_w, edge[1] + 1, jim_ui_encoder_colour(JIM_ENCODER_2));
    jim_fill(c, edge[2], 0, edge[2] + 1, screen_h, jim_ui_encoder_colour(JIM_ENCODER_3));
    jim_fill(c, 0, edge[3], screen_w, edge[3] + 1, jim_ui_encoder_colour(JIM_ENCODER_4));
    /* The readout, in the middle, each value in its encoder's colour. */
    const int cx = screen_w / 2, cy = screen_h / 2;
    jim_text(c, cx - jim_text_width(1, "safe area finder") / 2, cy - 30, 1, "safe area finder", JIM_UI_TEXT);
    for (int i = 0; i < 4; i++) {
        jim_decimal(n, edge[i]);
        const int x = cx - 100 + i * 50, y = cy - 12;
        jim_text(c, x, y, 1, names[i], JIM_UI_DIM);
        jim_text(c, x, y + 10, 2, n, jim_ui_encoder_colour((jim_encoder)i));
        jim_str_copy(name, sizeof name, "finder.");
        jim_str_append(name, sizeof name, names[i]);
        jim_ui_note(name, n, x, y + 10, jim_text_width(2, n), 14);
    }
    const char *hint = "lines on the last visible pixel";
    jim_text(c, cx - jim_text_width(1, hint) / 2, cy + 20, 1, hint, JIM_UI_DIM);
    /* Back: in the middle, as the bottom bar may be what is hidden (the owner, 2026-12-01). */
    const char *back = "back to settings";
    const int bw = jim_text_width(1, back) + 8, bx = cx - bw / 2;
    jim_ui_arrow(c, bx, cy + 32, 0, jim_ui_encoder_colour(JIM_ENCODER_1));
    jim_text(c, bx + 8, cy + 32, 1, back, JIM_UI_DIM);
    jim_ui_note("finder.back", "blue", bx, cy + 32, bw, JIM_GLYPH_H);
}
