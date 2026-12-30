/*
 * The clock: a utility (ADR 0015) showing the unit's date and time large, and setting them by hand (E278).
 *
 * The encoders are the OP-1's own for its clock (the OP-1 guide v2.2, 11.2 "tools": blue month/year, green day, white
 * hour, orange minute): blue turns the month, on into the next year or back into the last (with shift: the year),
 * green the day, white the hour, orange the minute. Each part is drawn in its encoder's colour.
 *
 * It opens showing the clock as it runs. The first turn starts a new time from the clock's, which stands still while
 * it is changed: the seconds read 00, the parts changed are underlined, and the line below says it is not set yet,
 * with the running clock beside it. An orange click sets the clock to it, seconds zero (the time-set service: the core
 * checks the date and asks the platform; the unit's clock takes it on its next tick or the one after, so the page
 * goes on showing the new time, counting, until the clock reads it). Leaving (a blue click, the host's; or a mode key)
 * without the orange click changes nothing: the state is given fresh each time the page opens.
 *
 * The time is the unit's own, local as it was set: the unit keeps no zone. Without the time-set service (the
 * capability not declared, or a platform with no clock to set) the page only shows the time and says so.
 */
#include "jim/engines/clock.h"

#include <stdint.h>

#include "jim/gfx.h"
#include "jim/ui.h"

#define YEAR_MIN 2011 /* what the core takes: 2011-01-01 to 2099-09-18 (the real-time clock's day count); whole years */
#define YEAR_MAX 2098
#define LANDING_MS 4000u /* after a set, the new time is shown this long at most before the clock must read it */

enum { MONTH, DAY, HOUR, MINUTE, PARTS }; /* an encoder each, in order */

typedef struct clock_state {
    const jim_time_service *time;    /* the core's tables (not into this state), or null */
    const jim_time_set_service *set;
    const jim_power_service *power;  /* for its bar's battery (a utility with a draw() draws its own bar: E281) */
    uint16_t year;       /* the new time, while `editing` or `sent` */
    uint8_t month, day, hour, minute;
    uint8_t editing;     /* a new time is being made: not set yet */
    uint8_t changed;     /* its parts turned since: bit MONTH..MINUTE, and bit PARTS the year */
    uint8_t sent;        /* it was asked of the core: shown, counting from `sent_ms`, until the clock reads it */
    uint8_t refused;     /* the core refused it */
    uint32_t sent_ms;
} clock_state;

JIM_COLD static uint32_t month_days(uint32_t year, uint32_t month)
{
    if (month == 2u) {
        return year % 4u == 0u && (year % 100u != 0u || year % 400u == 0u) ? 29u : 28u;
    }
    return 30u + ((month + (month >> 3)) & 1u);
}

/* `v` + `delta`, kept within lo..hi by going round. */
JIM_COLD static int wrapped(int v, int delta, int lo, int hi)
{
    const int span = hi - lo + 1;
    int at = (v - lo + delta) % span;
    at = at < 0 ? at + span : at;
    return lo + at;
}

JIM_COLD static void init(void *state, const jim_module_config *config)
{
    clock_state *s = state;
    s->time = config ? config->time : 0;
    s->set = config ? config->time_set : 0;
    s->power = config ? config->power : 0;
}

/* The first turn: the new time starts as the clock reads, within the years the page sets. */
JIM_COLD static void begin(clock_state *s)
{
    const jim_time_status *t = s->time->state;
    s->year = (uint16_t)(t->year < YEAR_MIN ? YEAR_MIN : t->year > YEAR_MAX ? YEAR_MAX : t->year);
    s->month = (uint8_t)(t->month >= 1u && t->month <= 12u ? t->month : 1u);
    s->day = (uint8_t)(t->day >= 1u && t->day <= month_days(s->year, s->month) ? t->day : 1u);
    s->hour = (uint8_t)(t->hour % 24u);
    s->minute = (uint8_t)(t->minute % 60u);
    s->editing = 1;
    s->changed = 0;
    s->sent = 0;
    s->refused = 0;
}

JIM_COLD static void turn(clock_state *s, unsigned which, int delta)
{
    if (!s->time || !s->time->state->year || !s->set || (which >= PARTS && which != PARTS + MONTH)) {
        return; /* no clock, or not this module's to set: the page only shows it; or shift with another encoder */
    }
    if (!s->editing) {
        begin(s);
    }
    if (which == MONTH) { /* on into the next year, back into the last; stops at the first and last months */
        int months = (s->year - YEAR_MIN) * 12 + (s->month - 1) + delta;
        const int last = (YEAR_MAX - YEAR_MIN) * 12 + 11;
        months = months < 0 ? 0 : months > last ? last : months;
        s->changed |= (uint8_t)(1u << MONTH | (months / 12 + YEAR_MIN != s->year ? 1u << PARTS : 0u));
        s->year = (uint16_t)(YEAR_MIN + months / 12);
        s->month = (uint8_t)(months % 12 + 1);
    } else if (which == PARTS + MONTH) { /* with shift: the year */
        const int year = s->year + delta;
        s->year = (uint16_t)(year < YEAR_MIN ? YEAR_MIN : year > YEAR_MAX ? YEAR_MAX : year);
        s->changed |= 1u << PARTS;
    } else if (which == DAY) {
        s->day = (uint8_t)wrapped(s->day, delta, 1, (int)month_days(s->year, s->month));
        s->changed |= 1u << DAY;
    } else if (which == HOUR) {
        s->hour = (uint8_t)wrapped(s->hour, delta, 0, 23);
        s->changed |= 1u << HOUR;
    } else {
        s->minute = (uint8_t)wrapped(s->minute, delta, 0, 59);
        s->changed |= 1u << MINUTE;
    }
    const uint32_t days = month_days(s->year, s->month);
    if (s->day > days) { /* the 31st, then a shorter month: its last day */
        s->day = (uint8_t)days;
        s->changed |= 1u << DAY;
    }
}

JIM_COLD static void handle_event(void *state, const jim_event *event)
{
    clock_state *s = state;
    if (event->type == JIM_EVENT_TURN && event->value) {
        turn(s, event->param, event->value);
    } else if (event->type == JIM_EVENT_TAP && event->param == 3u && s->editing) { /* an orange click: set it */
        s->editing = 0;
        s->refused = jim_time_set(s->set, s->year, s->month, s->day, s->hour, s->minute, 0) != 0;
        s->sent = !s->refused;
        s->sent_ms = jim_ui_time();
    }
}

/* What the page shows: the new time while it is made; after it was sent, the new time counting on until the clock
 * reads its minute (or didn't take it: LANDING_MS); else the clock. */
typedef struct shown {
    uint32_t year, month, day, hour, minute, second;
    uint8_t weekday; /* 0 Monday .. 6 Sunday */
    uint8_t landing; /* sent, the clock doesn't read it yet */
} shown;

JIM_COLD static uint8_t weekday_of(uint32_t y, uint32_t m, uint32_t d) /* Sakamoto's method */
{
    static const uint8_t t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    y -= m < 3u;
    return (uint8_t)((y + y / 4u - y / 100u + y / 400u + t[(m - 1u) % 12u] + d + 6u) % 7u);
}

JIM_COLD static shown what_shows(const clock_state *s)
{
    const jim_time_status *t = s->time->state;
    shown v = { t->year, t->month, t->day, t->hour, t->minute, t->second, t->weekday, 0 };
    const uint32_t since = jim_ui_time() - s->sent_ms;
    const int reads_it = t->year == s->year && t->month == s->month && t->day == s->day && t->hour == s->hour &&
                         t->minute == s->minute;
    if (s->editing || (s->sent && since < LANDING_MS && !reads_it)) {
        v = (shown){ s->year, s->month, s->day, s->hour, s->minute, s->editing ? 0u : since / 1000u,
                     weekday_of(s->year, s->month, s->day), !s->editing };
    }
    return v;
}

JIM_COLD static void two(char *text, int max, uint32_t v)
{
    const char n[3] = { (char)('0' + v / 10u % 10u), (char)('0' + v % 10u), 0 };
    jim_str_append(text, max, n);
}

/* A part of the date or the time at (x, y): two digits (or the year's four) at `scale` in `colour`, underlined in it
 * when the part was changed. Returns the x after it. */
JIM_COLD static int part(const jim_canvas *c, int x, int y, int scale, uint32_t v, int digits, jim_rgb565 colour,
                         int changed)
{
    char text[8];
    text[0] = 0;
    if (digits == 4) {
        two(text, sizeof text, v / 100u);
    }
    two(text, sizeof text, v);
    const int x1 = jim_text(c, x, y, scale, text, colour);
    if (changed) {
        jim_fill(c, x, y + JIM_GLYPH_H * scale + 3, x1 - scale, y + JIM_GLYPH_H * scale + 5, colour);
    }
    return x1;
}

#define DATE_SCALE 3
#define TIME_SCALE 4
#define TEXT_MAX 48

JIM_COLD static void draw_page(const void *state, const struct jim_canvas *canvas)
{
    static const char *const days[7] = { "monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday" };
    const clock_state *s = state;
    const jim_canvas *c = canvas;
    const jim_rect screen = jim_ui_screen(), area = jim_ui_safe(); /* the bottom bar: draw(), below */
    const int cx = (area.x0 + area.x1) / 2, top = area.y0 + JIM_UI_MARGIN + 4;
    char text[TEXT_MAX];
    jim_fill(c, 0, 0, screen.x1, screen.y1, JIM_BLACK);
    if (!s->time || !s->time->state->year) {
        const char *none = "no clock here";
        jim_text(c, cx - jim_text_width(2, none) / 2, top + 40, 2, none, JIM_UI_DIM);
        jim_ui_note("clock.state", none, cx - jim_text_width(2, none) / 2, top + 40, jim_text_width(2, none), 14);
        return;
    }
    const jim_time_status *t = s->time->state;
    const shown v = what_shows(s);
    const unsigned changed = s->editing ? s->changed : 0u;
    const jim_rgb565 blue = jim_ui_encoder_colour(JIM_ENCODER_1), green = jim_ui_encoder_colour(JIM_ENCODER_2),
                     white = jim_ui_encoder_colour(JIM_ENCODER_3), orange = jim_ui_encoder_colour(JIM_ENCODER_4);

    /* the weekday, small; the date; the time, largest */
    const char *weekday = days[v.weekday % 7u];
    jim_text(c, cx - jim_text_width(1, weekday) / 2, top, 1, weekday, JIM_UI_DIM);
    jim_ui_note("clock.weekday", weekday, cx - jim_text_width(1, weekday) / 2, top, jim_text_width(1, weekday),
                JIM_GLYPH_H);

    text[0] = 0;
    two(text, sizeof text, v.year / 100u);
    two(text, sizeof text, v.year);
    jim_str_append(text, sizeof text, "-");
    two(text, sizeof text, v.month);
    jim_str_append(text, sizeof text, "-");
    two(text, sizeof text, v.day);
    const int date_w = jim_text_width(DATE_SCALE, text), date_y = top + 14; /* the digits one width: it doesn't move */
    int x = cx - date_w / 2;
    x = part(c, x, date_y, DATE_SCALE, v.year, 4, blue, changed & (1u << PARTS));
    x = jim_text(c, x, date_y, DATE_SCALE, "-", JIM_UI_DIM);
    x = part(c, x, date_y, DATE_SCALE, v.month, 2, blue, changed & (1u << MONTH));
    x = jim_text(c, x, date_y, DATE_SCALE, "-", JIM_UI_DIM);
    (void)part(c, x, date_y, DATE_SCALE, v.day, 2, green, changed & (1u << DAY));
    jim_ui_note("clock.date", text, cx - date_w / 2, date_y, date_w, JIM_GLYPH_H * DATE_SCALE);

    text[0] = 0;
    two(text, sizeof text, v.hour);
    jim_str_append(text, sizeof text, ":");
    two(text, sizeof text, v.minute);
    jim_str_append(text, sizeof text, ":");
    two(text, sizeof text, v.second % 60u);
    const int time_w = jim_text_width(TIME_SCALE, text), time_y = date_y + JIM_GLYPH_H * DATE_SCALE + 14;
    x = cx - time_w / 2;
    x = part(c, x, time_y, TIME_SCALE, v.hour, 2, white, changed & (1u << HOUR));
    x = jim_text(c, x, time_y, TIME_SCALE, ":", JIM_UI_DIM);
    x = part(c, x, time_y, TIME_SCALE, v.minute, 2, orange, changed & (1u << MINUTE));
    x = jim_text(c, x, time_y, TIME_SCALE, ":", JIM_UI_DIM);
    (void)part(c, x, time_y, TIME_SCALE, v.second % 60u, 2, JIM_UI_DIM, 0); /* nothing turns the seconds */
    jim_ui_note("clock.time", text, cx - time_w / 2, time_y, time_w, JIM_GLYPH_H * TIME_SCALE);

    /* the line below: what state the page is in, in words */
    const int line_y = time_y + JIM_GLYPH_H * TIME_SCALE + 16;
    jim_rgb565 colour = JIM_UI_DIM;
    text[0] = 0;
    if (s->editing) { /* the icon of the click that sets it, then the words, then the clock as it still runs */
        jim_str_copy(text, sizeof text, "not set yet: the clock reads ");
        two(text, sizeof text, t->hour);
        jim_str_append(text, sizeof text, ":");
        two(text, sizeof text, t->minute);
        jim_str_append(text, sizeof text, ":");
        two(text, sizeof text, t->second);
        colour = JIM_UI_ACCENT;
    } else if (v.landing) {
        jim_str_copy(text, sizeof text, "setting the clock");
        colour = JIM_UI_ACCENT;
    } else if (s->refused) {
        jim_str_copy(text, sizeof text, "the clock can't be set to that");
        colour = JIM_UI_ACCENT;
    } else if (s->sent && (t->year != s->year || t->month != s->month || t->day != s->day || t->hour != s->hour ||
                           t->minute != s->minute) && jim_ui_time() - s->sent_ms < LANDING_MS + 4000u) {
        jim_str_copy(text, sizeof text, "the clock didn't take it");
        colour = JIM_UI_ACCENT;
    } else if (!s->set) {
        jim_str_copy(text, sizeof text, "this page may not set the clock");
    } else if (!t->set) {
        jim_str_copy(text, sizeof text, "the clock was never set");
        colour = JIM_UI_ACCENT;
    } else if (s->sent) {
        jim_str_copy(text, sizeof text, "set");
    } else {
        jim_str_copy(text, sizeof text, "turn to change the date and the time");
    }
    const int line_w = jim_text_width(1, text), icon_w = s->editing ? 18 : 0;
    const int line_x = cx - (line_w + icon_w) / 2 + icon_w;
    jim_text(c, line_x, line_y, 1, text, colour);
    jim_ui_note("clock.state", text, line_x, line_y, line_w, JIM_GLYPH_H);
    if (s->editing) { /* and how: an orange click */
        const char *how = "sets it";
        const int how_w = jim_text_width(1, how) + 18, how_x = cx - how_w / 2;
        jim_ui_icon(c, how_x + 6, line_y + 16, JIM_ENCODER_4, 1);
        jim_text(c, how_x + 18, line_y + 13, 1, how, orange);
        jim_ui_note("clock.confirm", "orange click", how_x, line_y + 10, how_w, 13);
    }
}

/* The page, then the bottom bar: a utility with its own draw() has the whole screen (E281), so the bar is its own. */
JIM_COLD static void draw(const void *state, const struct jim_canvas *canvas)
{
    const clock_state *s = state;
    const jim_power_status *p = s->power ? s->power->state : 0;
    draw_page(state, canvas);
    jim_ui_bar(canvas, "utilities", "clock", p ? p->percent : -1, jim_power_bar(s->power), 1, 0);
}

/* The seconds move by themselves (the time's signal follows the minute): drawn every frame while there is a clock. */
JIM_COLD static int animating(const void *state)
{
    const clock_state *s = state;
    return s->time != 0 && s->time->state->year != 0;
}

const jim_module jim_engine_clock = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_UTILITY,
    .id = "org.jimos.clock",
    .name = "clock",
    .state_size = sizeof(clock_state),
    .state_align = _Alignof(clock_state),
    .params = { { "month", 0 }, { "day", 0 }, { "hour", 0 }, { "minute", 0 }, { "year", 0 } },
    .endless = 0x1Fu, /* all five: a turn steps the date and the time, no value is kept by the host */
    .taps = { [3] = "set clock" },
    .help = { "the unit's own date and time", "the seconds start at 00 when it is set",
              "leaving without setting keeps the time" },
    .init = init,
    .handle_event = handle_event,
    .draw = draw,
    .animating = animating,
};
