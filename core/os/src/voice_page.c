#include "voice_page.h"

#include "jim/input.h"

static const char *const mode_names[] = { "poly", "mono", "legato", "unison", 0 };

const jim_voice_bank_info jim_voice_bank = {
    .params = {
        [JIM_VOICE_ATTACK] = { "attack", JIM_VOICE_INITIAL_ATTACK },
        [JIM_VOICE_DECAY] = { "decay", JIM_VOICE_INITIAL_DECAY },
        [JIM_VOICE_SUSTAIN] = { "sustain", JIM_VOICE_INITIAL_SUSTAIN },
        [JIM_VOICE_RELEASE] = { "release", JIM_VOICE_INITIAL_RELEASE },
        [JIM_VOICE_MODE] = { "play mode", JIM_VOICE_INITIAL_MODE },
        [JIM_VOICE_GLIDE] = { "glide", JIM_VOICE_INITIAL_GLIDE },
        [JIM_VOICE_DETUNE] = { "unison", JIM_VOICE_INITIAL_DETUNE },
        [JIM_VOICE_BEND_RANGE] = { "bend range", JIM_VOICE_INITIAL_BEND_RANGE },
    },
    .choices = { [JIM_VOICE_MODE] = mode_names },
};

/* "4.8 ms", "120 ms", "2.3 s", "10 s" from microseconds. */
static JIM_COLD void format_time(uint32_t us, char *out, int max)
{
    char n[12];
    if (us < 10000u) { /* under 10 ms: a tenth */
        const uint32_t tenths = (us + 50u) / 100u;
        jim_decimal(n, (int32_t)(tenths / 10u));
        jim_str_copy(out, max, n);
        jim_str_append(out, max, ".");
        jim_decimal(n, (int32_t)(tenths % 10u));
        jim_str_append(out, max, n);
        jim_str_append(out, max, " ms");
    } else if (us < 1000000u) {
        jim_decimal(n, (int32_t)((us + 500u) / 1000u));
        jim_str_copy(out, max, n);
        jim_str_append(out, max, " ms");
    } else {
        const uint32_t tenths = (us + 50000u) / 100000u;
        jim_decimal(n, (int32_t)(tenths / 10u));
        jim_str_copy(out, max, n);
        if (tenths < 100u) {
            jim_str_append(out, max, ".");
            jim_decimal(n, (int32_t)(tenths % 10u));
            jim_str_append(out, max, n);
        }
        jim_str_append(out, max, " s");
    }
}

JIM_COLD void jim_voice_page_format(unsigned setting, q15 value, char *out, int max)
{
    const uint32_t shown = jim_voice_shown(setting, value);
    char n[12];
    switch (setting) {
    case JIM_VOICE_ATTACK:
    case JIM_VOICE_DECAY:
    case JIM_VOICE_RELEASE: format_time(shown, out, max); break;
    case JIM_VOICE_GLIDE:
        if (shown) {
            format_time(shown, out, max);
        } else {
            jim_str_copy(out, max, "off");
        }
        break;
    case JIM_VOICE_SUSTAIN:
        jim_decimal(n, (int32_t)((shown + 5u) / 10u));
        jim_str_copy(out, max, n);
        jim_str_append(out, max, "%");
        break;
    case JIM_VOICE_MODE: jim_str_copy(out, max, mode_names[shown < JIM_VOICE_MODES ? shown : 0]); break;
    case JIM_VOICE_DETUNE:
        jim_decimal(n, (int32_t)((shown + 5u) / 10u));
        jim_str_copy(out, max, n);
        jim_str_append(out, max, " cents");
        break;
    case JIM_VOICE_BEND_RANGE:
        jim_decimal(n, (int32_t)shown);
        jim_str_copy(out, max, n);
        jim_str_append(out, max, " st");
        break;
    default: jim_str_copy(out, max, ""); break;
    }
}

/* (1 - t)^3 for t = i / w, Q15: the drawn shape of an exponential fall (decay, release). */
static JIM_COLD int32_t fall(int i, int w)
{
    const int32_t u = ((w - i) * 32768) / (w > 0 ? w : 1);
    return (((u * u) >> 15) * u) >> 15;
}

/* One step of the curve: a 2-pixel dot at level `level` (Q15) in column x, joined to the last one's row. */
static JIM_COLD void plot(const jim_canvas *c, int x, int level, int y_top, int y_bottom, int *last_y,
                          jim_rgb565 colour)
{
    const int y = y_bottom - (int)(((int32_t)level * (y_bottom - y_top)) >> 15);
    const int from = *last_y < 0 ? y : *last_y;
    const int lo = from < y ? from : y, hi = from < y ? y : from;
    jim_fill(c, x, lo, x + 2, hi + 2, colour);
    *last_y = y;
}

/* The envelope as the guide draws it (p. 9): a rise, a fall to the sustain level, the level held, a fall to nothing,
 * each part in its encoder's colour, its width following its knob. */
static JIM_COLD void draw_curve(const jim_canvas *c, const q15 v[JIM_VOICE_SETTINGS], int x0, int x1, int y0, int y1)
{
    const int w = x1 - x0, quarter = w / 4;
    int widths[3];
    const int knobs[3] = { v[JIM_VOICE_ATTACK], v[JIM_VOICE_DECAY], v[JIM_VOICE_RELEASE] };
    for (int i = 0; i < 3; i++) {
        const int k = knobs[i] < 0 ? 0 : knobs[i];
        widths[i] = 4 + (int)(((int32_t)k * (quarter - 4)) >> 15);
    }
    const int sustain = v[JIM_VOICE_SUSTAIN] < 0 ? 0 : v[JIM_VOICE_SUSTAIN];
    const int hold = w - widths[0] - widths[1] - widths[2] - 2;
    jim_fill(c, x0, y1 + 2, x1, y1 + 3, JIM_UI_LINE);
    int x = x0, last = -1;
    for (int i = 0; i < widths[0]; i++) {
        plot(c, x++, (i * 32767) / widths[0], y0, y1, &last, jim_ui_encoder_colour(JIM_ENCODER_1));
    }
    for (int i = 0; i <= widths[1]; i++) {
        plot(c, x++, sustain + (int)(((32767 - sustain) * fall(i, widths[1])) >> 15), y0, y1, &last,
             jim_ui_encoder_colour(JIM_ENCODER_2));
    }
    for (int i = 0; i < hold; i++) {
        plot(c, x++, sustain, y0, y1, &last, jim_ui_encoder_colour(JIM_ENCODER_3));
    }
    for (int i = 0; i <= widths[2] && x < x1 - 1; i++) {
        plot(c, x++, (int)((sustain * fall(i, widths[2])) >> 15), y0, y1, &last,
             jim_ui_encoder_colour(JIM_ENCODER_4));
    }
}

JIM_COLD void jim_voice_page_draw(const jim_canvas *c, const q15 values[JIM_VOICE_SETTINGS], int shift)
{
    const jim_rect a = jim_ui_safe();
    const int cell = (a.x1 - a.x0) / JIM_ENCODER_COUNT, top = a.y0 + 6;
    const int bottom = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR;
    const int value_y = bottom - JIM_GLYPH_H, label_y = value_y - JIM_GLYPH_H - 5;
    const int layer = shift ? JIM_PARAM_SHIFT : 0;
    jim_ui_note("voice.layer", shift ? "play mode" : "envelope", a.x0, top, a.x1 - a.x0, label_y - top);
    if (shift) { /* the play mode, large, where the curve is */
        char mode[16];
        jim_voice_page_format(JIM_VOICE_MODE, values[JIM_VOICE_MODE], mode, (int)sizeof mode);
        const int y = top + (label_y - 8 - top - JIM_GLYPH_H * 3) / 2;
        jim_text(c, a.x0 + (a.x1 - a.x0 - jim_text_width(3, mode)) / 2, y, 3, mode, JIM_UI_TEXT);
    } else {
        draw_curve(c, values, a.x0 + 12, a.x1 - 12, top + 4, label_y - 12);
    }
    for (int e = 0; e < JIM_ENCODER_COUNT; e++) {
        const unsigned s = (unsigned)(layer + e);
        const char *label = jim_voice_bank.params[s].name;
        char value[16], name[JIM_UI_NAME_MAX];
        jim_voice_page_format(s, values[s], value, (int)sizeof value);
        const int x = a.x0 + e * cell;
        const int lx = x + (cell - jim_text_width(1, label)) / 2, vx = x + (cell - jim_text_width(1, value)) / 2;
        jim_text(c, lx, label_y, 1, label, JIM_UI_DIM);
        jim_text(c, vx, value_y, 1, value, jim_ui_encoder_colour((jim_encoder)e));
        jim_str_copy(name, JIM_UI_NAME_MAX, "voice.");
        jim_str_append(name, JIM_UI_NAME_MAX, label);
        jim_ui_note(name, value, vx, value_y, jim_text_width(1, value), JIM_GLYPH_H);
    }
}

JIM_COLD int jim_voice_page_hints(jim_ui_hint *hints, int max)
{
    int n = 0;
    for (int e = 0; e < JIM_ENCODER_COUNT && n < max; e++) {
        hints[n++] = (jim_ui_hint){ 0, (int8_t)e, 0, JIM_UI_KEY_NONE, jim_voice_bank.params[e].name,
                                    jim_voice_bank.params[JIM_PARAM_SHIFT + e].name };
    }
    if (n < max) {
        hints[n++] = (jim_ui_hint){ 0, -1, 0, JIM_UI_KEY_LEFT, 0, "bend down" };
    }
    if (n < max) {
        hints[n++] = (jim_ui_hint){ 0, -1, 0, JIM_UI_KEY_RIGHT, 0, "bend up" };
    }
    return n;
}
