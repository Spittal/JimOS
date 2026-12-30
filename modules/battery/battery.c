/*
 * Battery: a utility (the owner, 2026-12-29; E483) showing the battery. On the left the battery itself, isometric
 * (docs/drawing.md): five round cells stacked, a fifth of the charge each, as the unit's five LEDs show it while it
 * charges in standby. A cell is full, partly full (its charge a level inside the glass) or empty (glass alone). While
 * it charges a light climbs the cells and the bolt fills. On the right the percent, large, what it is doing, and what
 * the gauge counts: the charge in mAh, the current, about how long at that current, and what the cable is.
 *
 * It reads the power service as it draws and asks for nothing. No encoder does anything here, so no part of the
 * picture has an encoder's colour. Still unless it charges.
 */
#include "jim/engines/battery.h"

#include <stdint.h>

#include "jim/gfx.h"
#include "jim/iso.h"
#include "jim/path.h"
#include "jim/ui.h"

#define CELLS 5
#define S JIM_SUB
#define CX (62 * S)      /* the stack's middle */
#define FLOOR (107 * S)  /* the lowest cell's bottom, at its middle */
#define RX (36 * S)      /* a cell seen from above: an ellipse twice as wide as high */
#define CELL_H (12 * S)
#define PITCH (16 * S)   /* a cell and the gap over it */
#define ROUND 24         /* points round a cell */
#define LINE 22          /* 1.4 px */
#define CLIMB_MS 1800u   /* the light, from under the lowest cell to over the last */
#define TEXT_X 128
#define VALUE_X (TEXT_X + 50)
#define ROWS_Y 74
#define ROW_H 14
#define TEXT_MAX 40
#define CHARGE JIM_RGB(0xa6, 0xe3, 0x5a) /* lime: no encoder's colour */
#define LOW JIM_RGB(0xff, 0x5a, 0x4a)
#define GLASS JIM_RGB(0x9a, 0xa0, 0xa8)
#define LOW_PERCENT 10

typedef struct battery_state {
    const jim_power_service *power; /* the core's table, or null */
} battery_state;

JIM_COLD static void init(void *state, const jim_module_config *config)
{
    ((battery_state *)state)->power = config->power;
}

JIM_COLD static void handle_event(void *state, const jim_event *event)
{
    (void)state;
    (void)event;
}

/* ---- the cells ---- */

/* cos of i/24 of a turn, Q8; the sine is 6 points on. Clockwise on the screen from the right: 0..12 the near side. */
static const int16_t turn[ROUND] = { 256, 247, 222, 181, 128, 66,  0, -66, -128, -181, -222, -247,
                                     -256, -247, -222, -181, -128, -66, 0, 66,  128,  181,  222,  247 };
static int16_t words[256]; /* the pen's (drawing.md, speed 8) */

static jim_iso_pt rim(int rx, int y, int i)
{
    return (jim_iso_pt){ CX + rx * turn[i % ROUND] / 256, y + rx * turn[(i + ROUND - 6) % ROUND] / 512 };
}

/* The side between heights `top` and `bottom` (screen y at the middle), a tint a face, lit from the left. */
JIM_COLD static void side(jim_iso *pen, int rx, int top, int bottom, jim_rgb565 colour, int glow)
{
    for (int i = 0; i < 12; i += 2) { /* right to left: shade to light, and a little back into shade at the edge */
        static const uint8_t light[6] = { 72, 84, 104, 132, 176, 148 }; /* of 256 */
        jim_iso_quad(pen, rim(rx, top, i), rim(rx, top, i + 2), rim(rx, bottom, i + 2), rim(rx, bottom, i),
                     jim_iso_tint(colour, light[i / 2] * glow / 256));
    }
}

JIM_COLD static void ring(jim_iso *pen, int rx, int y)
{
    jim_iso_begin(pen);
    jim_iso_move(pen, rim(rx, y, 0));
    for (int i = 1; i < ROUND; i++) {
        jim_iso_line(pen, rim(rx, y, i));
    }
    jim_close(&pen->path);
}

/* The outline: the top's ring, the two sides and the near half of the bottom. */
JIM_COLD static void outline(jim_iso *pen, int rx, int top, int bottom, jim_rgb565 colour, int alpha)
{
    ring(pen, rx, top);
    jim_iso_move(pen, rim(rx, top, 0));
    for (int i = 0; i <= 12; i++) {
        jim_iso_line(pen, rim(rx, bottom, i));
    }
    jim_iso_line(pen, rim(rx, top, 12));
    jim_iso_stroke(pen, LINE, colour, alpha);
}

/* A cell holding `fill` of 256, `glow` 256 or more as the light passes it. */
JIM_COLD static void cell(jim_iso *pen, int at, int fill, jim_rgb565 colour, int glow)
{
    const int bottom = FLOOR - at * PITCH, top = bottom - CELL_H, level = bottom - CELL_H * fill / 256;
    if (fill > 0) { /* an empty cell is clear glass: the charge's surface below shows through it */
        side(pen, RX, level, bottom, colour, glow);
        ring(pen, RX, level);
        jim_iso_solid(pen, jim_iso_tint(colour, (fill >= 256 ? 132 : 190) * glow / 256));
    }
    outline(pen, RX, top, bottom, fill >= 256 ? colour : GLASS, fill >= 256 ? 256 : fill > 0 ? 170 : 84);
}

JIM_COLD static void battery(const jim_canvas *c, int percent, int charging, jim_rgb565 colour)
{
    jim_iso pen = { .c = c, .words = words, .max = (int)(sizeof words / sizeof words[0]) };
    const int charge = percent < 0 ? 0 : percent * CELLS * 256 / 100;
    /* the light's height in cells, Q8, from one under the lowest to one over the last */
    const int light = (int)(jim_ui_time() % CLIMB_MS * (CELLS + 2) * 256u / CLIMB_MS) - 256;
    for (int i = 0; i < CELLS; i++) {
        const int fill = charge - i * 256;
        int off = light - i * 256;
        off = off < 0 ? -off : off;
        const int glow = charging && off < 256 ? 256 + (256 - off) * 3 / 8 : 256;
        cell(&pen, i, fill < 0 ? 0 : fill > 256 ? 256 : fill, colour, glow);
    }
    /* the terminal, on the last cell */
    const int foot = FLOOR - (CELLS - 1) * PITCH - CELL_H, cap = foot - 5 * S, rx = 11 * S;
    side(&pen, rx, cap, foot, GLASS, 200);
    ring(&pen, rx, cap);
    jim_iso_solid(&pen, jim_iso_tint(GLASS, 120));
    outline(&pen, rx, cap, foot, GLASS, 230);
}

/* A bolt 16 x 28 px at (x, y): outlined, filled to `lit` of 256 from its foot. */
JIM_COLD static void bolt(const jim_canvas *c, int x, int y, int lit)
{
    static const int8_t points[6][2] = { { 11, 0 }, { 0, 16 }, { 7, 16 }, { 4, 28 }, { 16, 11 }, { 9, 11 } };
    jim_path p;
    jim_path_begin(&p, words, (int)(sizeof words / sizeof words[0]));
    jim_move(&p, (x + points[0][0]) * S, (y + points[0][1]) * S);
    for (int i = 1; i < 6; i++) {
        jim_line_to(&p, (x + points[i][0]) * S, (y + points[i][1]) * S);
    }
    jim_close(&p);
    jim_fill_path_solid(c, &p, jim_iso_tint(JIM_UI_ACCENT, 40 + lit * 216 / 256));
    jim_style s = JIM_STYLE(JIM_UI_ACCENT);
    s.join = JIM_JOIN_ROUND;
    s.width = LINE;
    jim_stroke(c, &p, &s);
}

/* ---- the words ---- */

JIM_COLD static void number(char *text, int32_t v)
{
    char n[12];
    jim_decimal(n, v);
    jim_str_append(text, TEXT_MAX, n);
}

JIM_COLD static void row(const jim_canvas *c, int y, const char *label, const char *value)
{
    char name[24] = "battery.";
    jim_str_append(name, sizeof name, label);
    for (char *at = name; *at; at++) {
        *at = *at == ' ' ? '_' : *at; /* a session's names have no spaces */
    }
    jim_text(c, TEXT_X, y, 1, label, JIM_UI_DIM);
    jim_text(c, VALUE_X, y, 1, value, JIM_UI_TEXT);
    jim_ui_note(name, value, VALUE_X, y, jim_text_width(1, value), JIM_GLYPH_H);
}

/* About how long `mah` takes at `ma`, to five minutes: "about 3 h 40 m". */
JIM_COLD static void how_long(char *text, int32_t mah, int32_t ma)
{
    const int32_t minutes = (mah * 60 / ma + 2) / 5 * 5;
    jim_str_append(text, TEXT_MAX, "about ");
    if (minutes >= 60) {
        number(text, minutes / 60);
        jim_str_append(text, TEXT_MAX, " h ");
    }
    number(text, minutes % 60);
    jim_str_append(text, TEXT_MAX, " m");
}

/* The gauge's rows, down from the first; returns where the next goes. */
JIM_COLD static int gauge_rows(const jim_canvas *c, const jim_power_status *p)
{
    char text[TEXT_MAX] = "";
    if (!p->capacity_mah) {
        row(c, ROWS_Y, "charge", "not known");
        return ROWS_Y + ROW_H;
    }
    number(text, p->charge_mah);
    jim_str_append(text, TEXT_MAX, " / ");
    number(text, p->capacity_mah);
    jim_str_append(text, TEXT_MAX, " mah");
    row(c, ROWS_Y, "charge", text);
    text[0] = 0;
    jim_str_append(text, TEXT_MAX, p->current_ma > 0 ? "+" : "");
    number(text, p->current_ma);
    jim_str_append(text, TEXT_MAX, " ma");
    row(c, ROWS_Y + ROW_H, "current", text);
    text[0] = 0;
    const int32_t room = p->capacity_mah > p->charge_mah ? p->capacity_mah - p->charge_mah : 0;
    if (p->charging && p->current_ma > 0 && room) {
        how_long(text, room, p->current_ma);
        row(c, ROWS_Y + 2 * ROW_H, "full in", text);
    } else if (!p->usb && p->current_ma < 0) {
        how_long(text, p->charge_mah, -p->current_ma);
        row(c, ROWS_Y + 2 * ROW_H, "lasts", text);
    } else {
        return ROWS_Y + 2 * ROW_H; /* full, or no current known yet: no time to give */
    }
    return ROWS_Y + 3 * ROW_H;
}

JIM_COLD static void draw(const void *state, const struct jim_canvas *canvas)
{
    const battery_state *s = state;
    const jim_canvas *c = canvas;
    const jim_rect screen = jim_ui_screen();
    jim_fill(c, 0, 0, screen.x1, screen.y1, JIM_BLACK);
    if (!s->power) {
        jim_ui_empty(c, "no battery", 0, 0);
        jim_ui_bar(c, "utilities", "battery", -1, 0, 1, 0);
        return;
    }
    const jim_power_status *p = s->power->state;
    const int low = p->low || (p->percent >= 0 && p->percent <= LOW_PERCENT && !p->usb);
    const jim_rgb565 colour = low ? LOW : CHARGE;
    battery(c, p->percent, p->charging, colour);

    char text[TEXT_MAX] = "";
    if (p->percent < 0) {
        jim_str_append(text, TEXT_MAX, "--");
    } else {
        number(text, p->percent);
        jim_str_append(text, TEXT_MAX, "%");
    }
    const int end = jim_text(c, TEXT_X, 14, 4, text, JIM_UI_TEXT);
    jim_ui_note("battery.percent", text, TEXT_X, 14, end - TEXT_X, 4 * JIM_GLYPH_H);
    if (p->usb) { /* plugged in: lit; charging: it fills and fades with the light in the cells */
        const uint32_t t = jim_ui_time() % CLIMB_MS;
        bolt(c, end + 8, 14, p->charging ? (int)((t < CLIMB_MS / 2u ? t : CLIMB_MS - t) * 512u / CLIMB_MS) : 256);
    }
    const char *doing = p->percent < 0 ? "not read yet"
                        : p->charging  ? "charging"
                        : p->usb       ? (p->percent >= 95 ? "full" : "plugged in, not charging")
                        : low          ? "low: charge me"
                                       : "on battery";
    jim_text(c, TEXT_X, 52, 1, doing, p->charging ? JIM_UI_ACCENT : colour);
    jim_ui_note("battery.state", doing, TEXT_X, 52, jim_text_width(1, doing), JIM_GLYPH_H);
    jim_fill(c, TEXT_X, 65, 300, 66, JIM_UI_LINE);
    const int y = gauge_rows(c, p);
    row(c, y, "cable", !p->usb ? "none" : p->computer ? "a computer" : "a charger");
    jim_ui_bar(c, "utilities", "battery", p->percent, jim_power_bar(s->power), 1, 0);
}

JIM_COLD static int animating(const void *state)
{
    const battery_state *s = state;
    return s->power && s->power->state->charging;
}

const jim_module jim_engine_battery = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_UTILITY,
    .id = "org.jimos.battery",
    .name = "battery",
    .state_size = sizeof(battery_state),
    .state_align = _Alignof(battery_state),
    .help = { "a cell is a fifth of the charge, as the", "leds show it while it charges in standby.",
              "the numbers are the gauge's estimate" },
    .init = init,
    .handle_event = handle_event,
    .draw = draw,
    .animating = animating,
};
