/*
 * Status: a utility page (ADR 0015) showing what the core's services say about the unit (ADR 0020, E244-E247): the
 * time and the date, the time since start, the battery, the input channel and the output with their levels, the load. It reads each service's state as it draws and asks for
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
    const jim_input_service *input;
    const jim_output_service *output;
} status_state;

#define ROW_H 16
#define BAR_W 120 /* a level's bar at full scale */
#define LABEL_W 62
#define TEXT_MAX 48

JIM_COLD static void init(void *state, const jim_module_config *config)
{
    status_state *s = state;
    s->power = config->power;
    s->time = config->time;
    s->input = config->input;
    s->output = config->output;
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

/* A level (a service's peak, 0-32767) in a row: a bar, and in words to the 6 dB below full scale ("-12 dB"), "silent"
 * under -60 dB; recorded as `name`. */
JIM_COLD static void level_row(const jim_canvas *c, int x, int y, const char *name, uint32_t peak)
{
    char text[TEXT_MAX];
    int steps = 0;
    while (steps <= 10 && peak + 1u < (32768u >> steps)) { /* full scale is 32767 */
        steps++;
    }
    text[0] = 0;
    if (steps > 10) {
        jim_str_append(text, sizeof text, "silent");
    } else {
        number(text, -6 * steps);
        jim_str_append(text, sizeof text, " dB");
    }
    const int w = (int)(peak * BAR_W >> 15), bx = x + LABEL_W, tx = bx + BAR_W + 6;
    jim_text(c, x, y, 1, "level", JIM_UI_DIM);
    jim_fill(c, bx, y + 2, bx + BAR_W, y + JIM_GLYPH_H - 2, JIM_UI_LINE);
    jim_fill(c, bx, y + 2, bx + w, y + JIM_GLYPH_H - 2, steps ? JIM_UI_TEXT : JIM_UI_ACCENT);
    jim_text(c, tx, y, 1, text, steps > 10 ? JIM_UI_DIM : JIM_UI_TEXT);
    jim_ui_note(name, text, tx, y, jim_text_width(1, text), JIM_GLYPH_H);
}

JIM_COLD static void input_rows(const status_state *s, const jim_canvas *c, int x, int y)
{
    static const char *const routes[JIM_ROUTES] = { "a module's", "mic", "line in", "fm radio", "usb" };
    char text[TEXT_MAX];
    if (!s->input) {
        row(c, x, y, "input", "none", JIM_UI_DIM);
        return;
    }
    const jim_input_status *in = s->input->state;
    text[0] = 0;
    jim_str_append(text, sizeof text, in->route < JIM_ROUTES ? routes[in->route] : "?");
    jim_str_append(text, sizeof text, "  ");
    number(text, in->gain_applied / 2); /* what the hardware gave, to the dB */
    jim_str_append(text, sizeof text, " dB");
    jim_str_append(text, sizeof text, in->monitor ? "  heard" : "  not heard");
    if (in->cable) {
        jim_str_append(text, sizeof text, "  cable");
    }
    row(c, x, y, "input", text, JIM_UI_TEXT);
    level_row(c, x, y + ROW_H, "status.input_level", in->peak);
}

JIM_COLD static void output_rows(const status_state *s, const jim_canvas *c, int x, int y)
{
    char text[TEXT_MAX];
    if (!s->output) {
        row(c, x, y, "output", "none", JIM_UI_DIM);
        return;
    }
    const jim_output_status *o = s->output->state;
    text[0] = 0;
    jim_str_append(text, sizeof text, o->speaker ? "speaker" : "speaker off");
    if (o->cable) {
        jim_str_append(text, sizeof text, "  cable");
    }
    if (o->volume >= 0) {
        jim_str_append(text, sizeof text, "  volume ");
        number(text, (o->volume + 5) / 10);
        jim_str_append(text, sizeof text, " %");
    }
    jim_str_append(text, sizeof text, o->usb_input ? "  usb: input" : "");
    row(c, x, y, "output", text, JIM_UI_TEXT);
    level_row(c, x, y + ROW_H, "status.output_level", o->peak);
    text[0] = 0;
    if (o->load < 0) {
        jim_str_append(text, sizeof text, "not measured");
    } else {
        number(text, o->load / 10);
        jim_str_append(text, sizeof text, ".");
        number(text, o->load % 10);
        jim_str_append(text, sizeof text, " %");
    }
    row(c, x, y + 2 * ROW_H, "load", text, o->load < 0 ? JIM_UI_DIM : JIM_UI_TEXT);
}

JIM_COLD static void draw(const void *state, const struct jim_canvas *canvas)
{
    const status_state *s = state;
    const jim_rect screen = jim_ui_screen(), safe = jim_ui_safe();
    const int x = safe.x0 + 8, y = safe.y0 + 8;
    jim_fill(canvas, 0, 0, screen.x1, screen.y1, JIM_BLACK);
    time_rows(s, canvas, x, y);
    power_row(s, canvas, x, y + 2 * ROW_H);
    input_rows(s, canvas, x, y + 3 * ROW_H);
    output_rows(s, canvas, x, y + 5 * ROW_H);
}

/* The seconds and the levels move by themselves (the time's signal follows the minute, a level has none): drawn every
 * frame while there is either. */
JIM_COLD static int animating(const void *state)
{
    const status_state *s = state;
    return s->time != 0 || s->input != 0 || s->output != 0;
}

const jim_module jim_engine_status = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_UTILITY,
    .id = "org.jimos.status",
    .name = "status",
    .state_size = sizeof(status_state),
    .state_align = _Alignof(status_state),
    .help = { "what the unit says of itself:", "the time, the battery,", "the input, the output, the load" },
    .init = init,
    .handle_event = handle_event,
    .draw = draw,
    .animating = animating,
};
