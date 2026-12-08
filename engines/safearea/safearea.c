/*
 * The safe-area finder (M3.17, E42), a utility module (ABI 7 amendment, the owner, 2026-12-07). It was part of the
 * core (core/os/src/safe_finder.c) until utilities became a kind of module.
 *
 * Four one-pixel lines, one per encoder in its colour: blue the left edge, green the top, white the right, orange the
 * bottom, a pixel a detent (clockwise: right or down). Move each line out until it disappears under the bezel, then
 * back one: the lines then sit on the outermost visible pixels. It opens with the lines on the safe area's edges, and
 * asks the core for the safe area they enclose at every change (JIM_ACTION_SET_SAFE_AREA): the core applies it and
 * logs it ("safe: left 0 top 0 right 316 bottom 146 rect 0,0,317,147"), until the next start. It draws the whole
 * screen, the bottom bar's rows too (JIM_FLAG_WHOLE_SCREEN): the bar may be what the bezel hides. A blue click goes
 * back (the host's).
 */
#include "jim/engines/safearea.h"

#include <stdint.h>

#include "jim/gfx.h"
#include "jim/ui.h"

typedef struct safearea_state {
    int16_t edge[4]; /* left, top, right, bottom: the outermost pixel of each, inclusive */
    int16_t width, height;
    int (*post)(const void *self, const jim_action *action);
} safearea_state;

static const char *const names[4] = { "left", "top", "right", "bottom" };

JIM_COLD static void from_ui(safearea_state *s)
{
    const jim_rect screen = jim_ui_screen(), safe = jim_ui_safe();
    s->width = (int16_t)screen.x1;
    s->height = (int16_t)screen.y1;
    const int x1 = safe.x1 < screen.x1 ? safe.x1 : screen.x1, y1 = safe.y1 < screen.y1 ? safe.y1 : screen.y1;
    s->edge[0] = (int16_t)(safe.x0 > 0 ? safe.x0 : 0);
    s->edge[1] = (int16_t)(safe.y0 > 0 ? safe.y0 : 0);
    s->edge[2] = (int16_t)(x1 - 1);
    s->edge[3] = (int16_t)(y1 - 1);
}

/* The core's say: the pixels hidden on each side. */
JIM_COLD static void ask(const safearea_state *s)
{
    if (!s->post) {
        return;
    }
    const jim_action a = { JIM_ACTION_SET_SAFE_AREA, 0, 0,
                           JIM_SAFE_AREA_ACTION(s->edge[0], s->edge[1], s->width - 1 - s->edge[2],
                                                s->height - 1 - s->edge[3]) };
    (void)s->post(s, &a);
}

JIM_COLD static void init(void *state, const jim_module_config *config)
{
    safearea_state *s = state;
    s->post = config ? config->post : 0;
    from_ui(s);
}

JIM_COLD static void handle_event(void *state, const jim_event *event)
{
    safearea_state *s = state;
    if (event->type == JIM_EVENT_SHOWN && event->value) {
        from_ui(s);
        ask(s); /* logged: where the lines start */
        return;
    }
    if (event->type != JIM_EVENT_TURN || event->param >= 4u) {
        return;
    }
    const int i = event->param;
    const int max = (i == 0 || i == 2) ? s->width - 1 : s->height - 1;
    /* Clockwise moves right or down, for every line. A line never crosses its opposite. */
    int v = s->edge[i] + event->value;
    const int lo = i == 2 ? s->edge[0] + 1 : i == 3 ? s->edge[1] + 1 : 0;
    const int hi = i == 0 ? s->edge[2] - 1 : i == 1 ? s->edge[3] - 1 : max;
    v = v < lo ? lo : v > hi ? hi : v;
    if (v != s->edge[i]) {
        s->edge[i] = (int16_t)v;
        ask(s);
    }
}

JIM_COLD static void draw(const void *state, const struct jim_canvas *canvas)
{
    const safearea_state *s = state;
    const jim_canvas *c = canvas;
    char n[12], name[JIM_UI_NAME_MAX];
    const int w = s->width, h = s->height;
    jim_fill(c, 0, 0, w, h, JIM_BLACK);
    /* A faint grid every 10 pixels, to judge the lines against. */
    for (int x = 0; x < w; x += 10) {
        jim_fill(c, x, 0, x + 1, h, JIM_DARK);
    }
    for (int y = 0; y < h; y += 10) {
        jim_fill(c, 0, y, w, y + 1, JIM_DARK);
    }
    jim_fill(c, s->edge[0], 0, s->edge[0] + 1, h, jim_ui_encoder_colour(JIM_ENCODER_1));
    jim_fill(c, 0, s->edge[1], w, s->edge[1] + 1, jim_ui_encoder_colour(JIM_ENCODER_2));
    jim_fill(c, s->edge[2], 0, s->edge[2] + 1, h, jim_ui_encoder_colour(JIM_ENCODER_3));
    jim_fill(c, 0, s->edge[3], w, s->edge[3] + 1, jim_ui_encoder_colour(JIM_ENCODER_4));
    /* The readout, in the middle, each value in its encoder's colour. */
    const int cx = w / 2, cy = h / 2;
    jim_text(c, cx - jim_text_width(1, "safe area finder") / 2, cy - 30, 1, "safe area finder", JIM_UI_TEXT);
    for (int i = 0; i < 4; i++) {
        jim_decimal(n, s->edge[i]);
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
    const char *back = "back to utilities";
    const int bw = jim_text_width(1, back) + 8, bx = cx - bw / 2;
    jim_ui_arrow(c, bx, cy + 32, 0, jim_ui_encoder_colour(JIM_ENCODER_1));
    jim_text(c, bx + 8, cy + 32, 1, back, JIM_UI_DIM);
    jim_ui_note("finder.back", "blue", bx, cy + 32, bw, JIM_GLYPH_H);
}

const jim_module jim_engine_safearea = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_UTILITY,
    .id = "org.jimos.safearea",
    .name = "safe area",
    .state_size = sizeof(safearea_state),
    .state_align = 4,
    .params = { { "left", 0 }, { "top", 0 }, { "right", 0 }, { "bottom", 0 } },
    .help = { "lines on the last pixels you can see", "applied as they move, until restart" },
    .flags = JIM_FLAG_WHOLE_SCREEN,
    .init = init,
    .handle_event = handle_event,
    .draw = draw,
};
