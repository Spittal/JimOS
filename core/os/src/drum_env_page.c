#include "drum_env_page.h"

const jim_param_info jim_drum_env_bank[JIM_DRUM_ENV_SETTINGS] = {
    [JIM_DRUM_ENV_ATTACK] = { "attack", JIM_DRUM_ENV_INITIAL_LEVEL },
    [JIM_DRUM_ENV_MIDDLE] = { "middle", JIM_DRUM_ENV_INITIAL_LEVEL },
    [JIM_DRUM_ENV_RELEASE] = { "release", JIM_DRUM_ENV_INITIAL_LEVEL },
    [JIM_DRUM_ENV_REGION] = { "region", JIM_DRUM_ENV_INITIAL_REGION },
};

/* A Q16 position over the hit as a whole percentage, rounded. */
static JIM_COLD int32_t percent_q16(uint32_t x)
{
    return (int32_t)((x * 100u + 32768u) >> 16);
}

JIM_COLD void jim_drum_env_page_format(unsigned setting, q15 value, char *out, int max)
{
    char n[12];
    const int32_t v = value < 0 ? 0 : value;
    if (setting < JIM_DRUM_ENV_REGION) {
        jim_decimal(n, (v * 100 + Q15_MAX / 2) / Q15_MAX);
        jim_str_copy(out, max, n);
        jim_str_append(out, max, "%");
    } else if (setting == JIM_DRUM_ENV_REGION) { /* the plateau's span, as drum_env.h places it */
        jim_drum_env_shape s;
        jim_drum_env_init(&s);
        jim_drum_env_set(&s, JIM_DRUM_ENV_REGION, (q15)v);
        jim_decimal(n, percent_q16(s.p0));
        jim_str_copy(out, max, n);
        jim_str_append(out, max, "-");
        jim_decimal(n, percent_q16(s.p1));
        jim_str_append(out, max, n);
        jim_str_append(out, max, "%");
    } else {
        jim_str_copy(out, max, "");
    }
}

/* A row from a level (Q15) between y_top and y_bottom. */
static JIM_COLD int row(int32_t level, int y_top, int y_bottom)
{
    return y_bottom - (int)((level * (y_bottom - y_top)) >> 15);
}

/* The envelope over a hit, as the guide draws it (p. 14) in our own lines: a dot at the attack level, the rise in
 * blue, the plateau in green between the region's two orange edges, the fall in white to a dot at the release level.
 * Each column is the level drum_env.h gives there, so the drawing is the sound's own curve. */
static JIM_COLD void draw_curve(const jim_canvas *c, const jim_drum_env_shape *s, int x0, int x1, int y0, int y1)
{
    const int w = x1 - x0;
    const jim_rgb565 blue = jim_ui_encoder_colour(JIM_ENCODER_1), green = jim_ui_encoder_colour(JIM_ENCODER_2);
    const jim_rgb565 white = jim_ui_encoder_colour(JIM_ENCODER_3), orange = jim_ui_encoder_colour(JIM_ENCODER_4);
    jim_fill(c, x0, y1 + 2, x1, y1 + 3, JIM_UI_LINE);
    /* the region's edges: from the plateau to the line below */
    const int plateau = row(s->settings[JIM_DRUM_ENV_MIDDLE], y0, y1);
    const int e0 = x0 + (int)(((uint32_t)s->p0 * (uint32_t)w) >> 16), e1 = x0 + (int)(((uint32_t)s->p1 * (uint32_t)w) >> 16);
    jim_fill(c, e0, plateau, e0 + 1, y1 + 3, orange);
    jim_fill(c, e1, plateau, e1 + 1, y1 + 3, orange);
    int last = -1;
    for (int i = 0; i <= w; i++) {
        const uint32_t x16 = (uint32_t)i * 65535u / (uint32_t)w;
        const uint32_t phase = i == w ? JIM_DRUM_ENV_DONE : x16 << 16;
        const int y = row(jim_drum_env_level(s, phase), y0, y1);
        const int from = last < 0 ? y : last;
        const int lo = from < y ? from : y, hi = from < y ? y : from;
        const jim_rgb565 colour = x16 < s->p0 ? blue : x16 < s->p1 ? green : white;
        jim_fill(c, x0 + i, lo, x0 + i + 2, hi + 2, colour);
        last = y;
    }
    const int ya = row(jim_drum_env_level(s, 0), y0, y1), yr = row(s->settings[JIM_DRUM_ENV_RELEASE], y0, y1);
    jim_fill(c, x0 - 2, ya - 2, x0 + 4, ya + 4, s->p0 ? blue : green);
    jim_fill(c, x1 - 2, yr - 2, x1 + 4, yr + 4, white);
}

JIM_COLD void jim_drum_env_page_draw(const jim_canvas *c, const q15 values[JIM_DRUM_ENV_SETTINGS])
{
    const jim_rect a = jim_ui_safe();
    const int cell = (a.x1 - a.x0) / JIM_ENCODER_COUNT, top = a.y0 + 6;
    const int bottom = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR;
    const int value_y = bottom - JIM_GLYPH_H, label_y = value_y - JIM_GLYPH_H - 5;
    jim_drum_env_shape s;
    jim_drum_env_init(&s);
    for (unsigned i = 0; i < JIM_DRUM_ENV_SETTINGS; i++) {
        jim_drum_env_set(&s, i, values[i]);
    }
    jim_ui_note("drumenv.page", "dynamic envelope", a.x0, top, a.x1 - a.x0, label_y - top);
    draw_curve(c, &s, a.x0 + 12, a.x1 - 14, top + 4, label_y - 12);
    for (int e = 0; e < JIM_ENCODER_COUNT; e++) {
        const char *label = jim_drum_env_bank[e].name;
        char value[16], name[JIM_UI_NAME_MAX];
        jim_drum_env_page_format((unsigned)e, values[e], value, (int)sizeof value);
        const int x = a.x0 + e * cell;
        const int lx = x + (cell - jim_text_width(1, label)) / 2, vx = x + (cell - jim_text_width(1, value)) / 2;
        jim_text(c, lx, label_y, 1, label, JIM_UI_DIM);
        jim_text(c, vx, value_y, 1, value, jim_ui_encoder_colour((jim_encoder)e));
        jim_str_copy(name, JIM_UI_NAME_MAX, "drumenv.");
        jim_str_append(name, JIM_UI_NAME_MAX, label);
        jim_ui_note(name, value, vx, value_y, jim_text_width(1, value), JIM_GLYPH_H);
    }
}

JIM_COLD int jim_drum_env_page_hints(jim_ui_hint *hints, int max)
{
    static const char *const what[JIM_DRUM_ENV_SETTINGS] = { "attack level", "middle level", "release level",
                                                             "move the middle" };
    int n = 0;
    for (int e = 0; e < JIM_ENCODER_COUNT && n < max; e++) {
        hints[n++] = jim_ui_enc_hint((jim_encoder)e, 0, what[e], 0);
    }
    if (n < max) {
        hints[n++] = jim_ui_note_hint("levels over each hit");
    }
    return n;
}
