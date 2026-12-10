/*
 * Status: a utility (ADR 0015) showing what the core's services say about the unit (ADR 0020, E244-E247, E257-E259),
 * on two pages the orange encoder turns between. The first: the time and the date, the time since start, the battery
 * (with what the USB cable carries, E277: "usb: power" for a charger, "usb: computer" for a computer talking on it),
 * the input channel and the output with their levels, the load. The second: the transport (the tempo, the meter,
 * playing or not, where the song is, who changed it last), the screen (its size, its safe area, the panel's refresh)
 * and the system (JimOS's version and ABI, this module's own id and version, the memory still free). It reads each
 * service's state as it draws and asks for nothing; a service it wasn't given (the capability not declared, or a
 * platform without the hardware) shows as "none". It is the services' example: each line is one `service->state` read.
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
    const jim_transport_service *transport;
    const jim_screen_service *screen;
    const jim_system_service *system;
    uint8_t page; /* 0: the unit; 1: the song, the screen, the system */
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
    s->transport = config->transport;
    s->screen = config->screen;
    s->system = config->system;
}

JIM_COLD static void handle_event(void *state, const jim_event *event)
{
    status_state *s = state;
    if (event->type == JIM_EVENT_TURN && event->param == 3u && event->value) { /* orange: the other page */
        s->page = event->value > 0;
    }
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
    }
    if (p->usb) { /* E277: the cable carries power; and whether a computer talks on it (a charger doesn't) */
        jim_str_append(text, sizeof text, p->computer ? "  usb: computer" : "  usb: power");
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

/* `v` hundredths as "12.34". */
JIM_COLD static void hundredths(char *text, uint32_t v)
{
    number(text, (int32_t)(v / 100u));
    jim_str_append(text, TEXT_MAX, ".");
    two(text, v % 100u);
}

/* The transport service (E257): the tempo asked, the meter and whether it plays; then where the song is (the clock's
 * ticks as bar and beat), the rate, and who asked last (the state's changed_by: 0 the core, this module's `who`, or
 * another module's). Read from the main loop: a consistent copy. */
JIM_COLD static void transport_rows(const status_state *s, const jim_canvas *c, int x, int y)
{
    if (!s->transport) {
        row(c, x, y, "transport", "none", JIM_UI_DIM);
        row(c, x, y + ROW_H, "song", "none", JIM_UI_DIM);
        return;
    }
    jim_transport_status t;
    jim_transport_read(s->transport, &t);
    char text[TEXT_MAX];
    text[0] = 0;
    hundredths(text, t.tempo_x100);
    jim_str_append(text, sizeof text, " bpm  ");
    number(text, t.clock.beats_per_bar);
    jim_str_append(text, sizeof text, "/4  ");
    jim_str_append(text, sizeof text, t.recording ? "recording" : t.clock.running ? "playing" : "stopped");
    jim_str_append(text, sizeof text, t.armed ? "  armed" : "");
    row(c, x, y, "transport", text, JIM_UI_TEXT);
    const uint32_t beats = t.clock.beats_per_bar ? t.clock.beats_per_bar : 4u, beat = t.clock.tick / JIM_PPQN;
    text[0] = 0;
    jim_str_append(text, sizeof text, "bar ");
    number(text, (int32_t)(beat / beats + 1u));
    jim_str_append(text, sizeof text, " beat ");
    number(text, (int32_t)(beat % beats + 1u));
    jim_str_append(text, sizeof text, "  rate ");
    hundredths(text, (t.rate_q16 * 100u + 32768u) >> 16);
    jim_str_append(text, sizeof text, "  by ");
    if (t.changed_by == 0) {
        jim_str_append(text, sizeof text, "the core");
    } else if (t.changed_by == s->transport->who) {
        jim_str_append(text, sizeof text, "this");
    } else {
        jim_str_append(text, sizeof text, "module ");
        number(text, t.changed_by);
    }
    row(c, x, y + ROW_H, "song", text, JIM_UI_TEXT);
}

/* The screen service (E258): its size, the safe area, the panel's refresh rate. */
JIM_COLD static void screen_row(const status_state *s, const jim_canvas *c, int x, int y)
{
    if (!s->screen) {
        row(c, x, y, "screen", "none", JIM_UI_DIM);
        return;
    }
    const jim_screen_status *v = s->screen->state;
    char text[TEXT_MAX];
    text[0] = 0;
    number(text, v->width);
    jim_str_append(text, sizeof text, "x");
    number(text, v->height);
    jim_str_append(text, sizeof text, "  safe ");
    const uint16_t edges[4] = { v->safe_x0, v->safe_y0, v->safe_x1, v->safe_y1 };
    for (int i = 0; i < 4; i++) {
        number(text, edges[i]);
        jim_str_append(text, sizeof text, i < 3 ? "," : "");
    }
    if (v->refresh_us) {
        const uint32_t hz_x10 = (10000000u + v->refresh_us / 2u) / v->refresh_us;
        jim_str_append(text, sizeof text, "  ");
        number(text, (int32_t)(hz_x10 / 10u));
        jim_str_append(text, sizeof text, ".");
        number(text, (int32_t)(hz_x10 % 10u));
        jim_str_append(text, sizeof text, " hz");
    }
    row(c, x, y, "screen", text, JIM_UI_TEXT);
}

JIM_COLD static void version(char *text, uint32_t v)
{
    number(text, (int32_t)(v >> 16));
    jim_str_append(text, TEXT_MAX, ".");
    number(text, (int32_t)((v >> 8) & 255u));
    jim_str_append(text, TEXT_MAX, ".");
    number(text, (int32_t)(v & 255u));
}

/* `bytes` as "12.3 kb" or "12.3 mb". */
JIM_COLD static void size(char *text, uint32_t bytes)
{
    const int mb = bytes >= 1u << 20;
    const uint32_t tenths = mb ? (bytes >> 10) * 10u >> 10 : bytes * 10u >> 10;
    number(text, (int32_t)(tenths / 10u));
    jim_str_append(text, TEXT_MAX, ".");
    number(text, (int32_t)(tenths % 10u));
    jim_str_append(text, TEXT_MAX, mb ? " mb" : " kb");
}

/* The system service (E259): JimOS's version and ABI, this module's own id and version, the memory still free. */
JIM_COLD static void system_rows(const status_state *s, const jim_canvas *c, int x, int y)
{
    if (!s->system) {
        row(c, x, y, "jimos", "none", JIM_UI_DIM);
        row(c, x, y + ROW_H, "module", "none", JIM_UI_DIM);
        row(c, x, y + 2 * ROW_H, "memory", "none", JIM_UI_DIM);
        return;
    }
    const jim_system_status *v = s->system->state;
    char text[TEXT_MAX];
    text[0] = 0;
    jim_str_append(text, sizeof text, v->os_version);
    jim_str_append(text, sizeof text, "  abi ");
    number(text, (int32_t)v->abi);
    if (v->unit) {
        jim_str_append(text, sizeof text, "  ");
        jim_str_append(text, sizeof text, v->unit);
    }
    row(c, x, y, "jimos", text, JIM_UI_TEXT);
    text[0] = 0;
    jim_str_append(text, sizeof text, s->system->id);
    jim_str_append(text, sizeof text, "  ");
    version(text, s->system->version);
    row(c, x, y + ROW_H, "module", text, JIM_UI_TEXT);
    text[0] = 0;
    jim_str_append(text, sizeof text, "fast ");
    size(text, v->fast_free);
    jim_str_append(text, sizeof text, " of ");
    size(text, v->fast_bytes);
    jim_str_append(text, sizeof text, "  big ");
    size(text, v->big_free);
    row(c, x, y + 2 * ROW_H, "memory", text, JIM_UI_TEXT);
}

JIM_COLD static void draw(const void *state, const struct jim_canvas *canvas)
{
    const status_state *s = state;
    const jim_rect screen = jim_ui_screen(), safe = jim_ui_safe();
    const int x = safe.x0 + 8, y = safe.y0 + 8;
    jim_fill(canvas, 0, 0, screen.x1, screen.y1, JIM_BLACK);
    if (s->page) {
        transport_rows(s, canvas, x, y);
        screen_row(s, canvas, x, y + 2 * ROW_H);
        system_rows(s, canvas, x, y + 3 * ROW_H);
    } else {
        time_rows(s, canvas, x, y);
        power_row(s, canvas, x, y + 2 * ROW_H);
        input_rows(s, canvas, x, y + 3 * ROW_H);
        output_rows(s, canvas, x, y + 5 * ROW_H);
    }
    /* the bottom bar: a utility with its own draw() has the whole screen (E281), so the bar is its own to draw */
    const jim_power_status *p = s->power ? s->power->state : 0;
    jim_ui_bar(canvas, "utilities", "status", p ? p->percent : -1, p ? p->charging : 0, 1, 0);
}

/* The seconds and the levels move by themselves (the time's signal follows the minute, a level has none): drawn every
 * frame while there is either. */
JIM_COLD static int animating(const void *state)
{
    const status_state *s = state;
    return s->page ? s->transport != 0 || s->system != 0 : s->time != 0 || s->input != 0 || s->output != 0;
}

const jim_module jim_engine_status = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_UTILITY,
    .id = "org.jimos.status",
    .name = "status",
    .state_size = sizeof(status_state),
    .state_align = _Alignof(status_state),
    .params = { [3] = { "page", 0 } },
    .help = { "what the unit says of itself:", "the time, the battery, the input,", "the output, the load; then the song,",
              "the screen and jimos" },
    .init = init,
    .handle_event = handle_event,
    .draw = draw,
    .animating = animating,
};
