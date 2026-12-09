/*
 * Status: a utility page (ADR 0015) showing what the core's services say about the unit (ADR 0020, E244-E247): the
 * time and the date, the time since start, the battery. It reads each service's state as it draws and asks for
 * nothing; a service it wasn't given (the capability not declared, or a platform without the hardware) shows as "none".
 * It is the services' example: each line is one `service->state` read.
 */
#include "jim/engines/status.h"

#include <stdint.h>

#include "jim/gfx.h"
#include "jim/ui.h"

typedef struct status_state {
    const jim_power_service *power; /* the core's tables (not into this state), or null */
    const jim_time_service *time;
} status_state;

#define ROW_H 20
#define LABEL_W 62
#define TEXT_MAX 48

JIM_COLD static void init(void *state, const jim_module_config *config)
{
    status_state *s = state;
    s->power = config->power;
    s->time = config->time;
}

JIM_COLD static void handle_event(void *state, const jim_event *event)
{
    (void)state;
    (void)event; /* nothing to turn: the page only reads */
}

JIM_COLD static void two(char *text, uint32_t v)
{
    const char n[3] = { (char)('0' + v / 10u % 10u), (char)('0' + v % 10u), 0 };
    jim_str_append(text, TEXT_MAX, n);
}

JIM_COLD static void number(char *text, int32_t v)
{
    char n[12];
    jim_decimal(n, v);
    jim_str_append(text, TEXT_MAX, n);
}

/* A row: its label dim on the left, its value beside it, recorded as status.<label>. */
JIM_COLD static void row(const jim_canvas *c, int x, int y, const char *label, const char *value, jim_rgb565 colour)
{
    char name[24];
    jim_str_copy(name, sizeof name, "status.");
    jim_str_append(name, sizeof name, label);
    jim_text(c, x, y, 1, label, JIM_UI_DIM);
    jim_text(c, x + LABEL_W, y, 1, value, colour);
    jim_ui_note(name, value, x + LABEL_W, y, jim_text_width(1, value), JIM_GLYPH_H);
}

JIM_COLD static void time_rows(const status_state *s, const jim_canvas *c, int x, int y)
{
    static const char *const days[7] = { "mon", "tue", "wed", "thu", "fri", "sat", "sun" };
    char text[TEXT_MAX];
    if (!s->time) {
        row(c, x, y, "time", "none", JIM_UI_DIM);
        row(c, x, y + ROW_H, "up", "none", JIM_UI_DIM);
        return;
    }
    const jim_time_status *t = s->time->state;
    if (!t->year) {
        row(c, x, y, "time", "no clock", JIM_UI_DIM);
    } else {
        text[0] = 0;
        two(text, t->hour);
        jim_str_append(text, sizeof text, ":");
        two(text, t->minute);
        jim_str_append(text, sizeof text, ":");
        two(text, t->second);
        jim_str_append(text, sizeof text, "  ");
        jim_str_append(text, sizeof text, days[t->weekday % 7u]);
        jim_str_append(text, sizeof text, " ");
        number(text, t->year);
        jim_str_append(text, sizeof text, "-");
        two(text, t->month);
        jim_str_append(text, sizeof text, "-");
        two(text, t->day);
        if (!t->set) {
            jim_str_append(text, sizeof text, "  not set");
        }
        row(c, x, y, "time", text, t->set ? JIM_UI_TEXT : JIM_UI_DIM);
    }
    text[0] = 0;
    number(text, (int32_t)(t->uptime_s / 3600u));
    jim_str_append(text, sizeof text, ":");
    two(text, t->uptime_s / 60u % 60u);
    jim_str_append(text, sizeof text, ":");
    two(text, t->uptime_s % 60u);
    row(c, x, y + ROW_H, "up", text, JIM_UI_TEXT);
}

JIM_COLD static void power_row(const status_state *s, const jim_canvas *c, int x, int y)
{
    char text[TEXT_MAX];
    if (!s->power) {
        row(c, x, y, "battery", "none", JIM_UI_DIM);
        return;
    }
    const jim_power_status *p = s->power->state;
    text[0] = 0;
    if (p->percent < 0) {
        jim_str_append(text, sizeof text, "not known yet");
    } else {
        number(text, p->percent);
        jim_str_append(text, sizeof text, " %");
    }
    if (p->charging) {
        jim_str_append(text, sizeof text, "  charging");
    } else if (p->usb) {
        jim_str_append(text, sizeof text, "  on usb");
    }
    if (p->low) {
        jim_str_append(text, sizeof text, "  low");
    }
    row(c, x, y, "battery", text, p->low ? JIM_UI_ACCENT : JIM_UI_TEXT);
}

JIM_COLD static void draw(const void *state, const struct jim_canvas *canvas)
{
    const status_state *s = state;
    const jim_rect screen = jim_ui_screen(), safe = jim_ui_safe();
    const int x = safe.x0 + 8, y = safe.y0 + 8;
    jim_fill(canvas, 0, 0, screen.x1, screen.y1, JIM_BLACK);
    time_rows(s, canvas, x, y);
    power_row(s, canvas, x, y + 2 * ROW_H);
}

/* The seconds move by themselves (the time's signal follows the minute): drawn every frame while a clock runs. */
JIM_COLD static int animating(const void *state)
{
    const status_state *s = state;
    return s->time != 0;
}

const jim_module jim_engine_status = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_UTILITY,
    .id = "org.jimos.status",
    .name = "status",
    .state_size = sizeof(status_state),
    .state_align = _Alignof(status_state),
    .help = { "what the unit says of itself:", "the time, the battery" },
    .init = init,
    .handle_event = handle_event,
    .draw = draw,
    .animating = animating,
};
