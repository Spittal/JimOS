/*
 * The synth channel's play-style page (ADR 0020, section 3; E283; the OP-1 guide's envelope and play mode screens,
 * v2.2 p. 9): attack, decay, sustain, release on the four encoders, and with shift held play mode, glide, unison and
 * bend range.
 *
 * The settings are the core's (the play-style service, jim/module.h): this module keeps none. It draws what the
 * state says and asks for a change when an encoder turns; the instruments read the same state and play by it
 * (jim/dsp/voice.h). Everything here is off the audio path's work: no process().
 *
 * The envelope (E292). The core holds a curve (jim/dsp/curve.h), not four stages: attack, decay, sustain and release
 * are this page's own idea. Their four knobs are the play style's first four settings, which the core keeps for the
 * page and plays nothing by. The curve is always the one the four make (jim_curve_classic: a line up in the attack's
 * time, an exponential fall to the sustain level, the wait, an exponential fall to nothing): whenever the play style
 * changed (a knob turned, a sound loaded), background() makes it from the four and, if the core plays another, asks
 * for it (a shape is asked from the main loop). So a sound saved between a knob's turn and its curve, or one made
 * with another play-style module, plays by this page's four values as soon as it is loaded.
 */
#include "jim/engines/playstyle.h"

#include "jim/dsp/voice.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#define GRID 100 /* a continuous setting's steps, one a detent */
#define SETTINGS 8u /* the page's: its four knobs, then the play style's play mode, glide, unison, bend range */
enum { ATTACK, DECAY, SUSTAIN, RELEASE }; /* the page's own four values (JIM_PLAY_STYLE_OWN) */

typedef struct page {
    const jim_play_style_service *style;
    /* the last change asked for, until the state shows it (its serial moves on): a second turn before then counts
     * from this, not from the state's older value */
    uint32_t asked_at;
    uint8_t asked_setting;
    q15 asked_value;
    uint8_t shift; /* held: the play mode layer */
    uint8_t reshape; /* the play style changed: the curve of its four to make and compare (background) */
    uint32_t seen;   /* the play style's serial when the curve was last compared */
    jim_curve curve; /* the curve asked for: in the page's own memory, where the core reads it */
} page;

static const char *const mode_names[] = { "poly", "mono", "legato", "unison", 0 };
static const char *const names[SETTINGS] = { "attack", "decay", "sustain", "release",
                                                       "play mode", "glide", "unison", "bend range" };

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    page *p = state;
    p->style = config ? config->play_style : 0;
    p->asked_at = 0;
    p->shift = 0;
    p->reshape = 1;
    p->seen = 0;
}

/* A setting turned `delta` detents from `now`: play mode one choice a detent, the others one step of the grid. */
static JIM_COLD q15 turned(unsigned setting, q15 now, int delta)
{
    const int32_t v = now < 0 ? 0 : now;
    const int steps = setting == JIM_VOICE_MODE ? (int)JIM_VOICE_MODES - 1 : GRID;
    int i = (int)((v * steps + Q15_MAX / 2) / Q15_MAX) + delta;
    i = i < 0 ? 0 : i > steps ? steps : i;
    return (q15)(i * Q15_MAX / steps);
}

static JIM_COLD void handle_event(void *state, const jim_event *event)
{
    page *p = state;
    if (event->type == JIM_EVENT_KEY && event->param == JIM_MKEY_SHIFT) {
        p->shift = event->velocity != 0;
    } else if (event->type == JIM_EVENT_TURN && p->style && event->param < p->style->state->count &&
               event->param < SETTINGS) {
        const jim_play_style_status *s = p->style->state;
        const uint32_t serial = s->serial;
        const q15 from = p->asked_at == serial && p->asked_setting == event->param ? p->asked_value
                                                                                 : s->setting[event->param];
        const q15 to = turned(event->param, from, event->value);
        if (to != from && jim_play_style_set(p->style, event->param, to) == 0) {
            p->asked_at = serial;
            p->asked_setting = event->param;
            p->asked_value = to;
            p->reshape |= event->param < JIM_PLAY_STYLE_OWN;
        }
    }
}

/* Every main-loop pass, the page shown or not: after the play style changed, the curve its four values make is
 * compared with the one the core plays, and asked for if they differ. The four as the state has them, the one just
 * asked for as it was asked. Nothing changed: two loads and a compare. */
static JIM_COLD void background(void *state)
{
    page *p = state;
    if (!p->style) {
        return;
    }
    const jim_play_style_status *s = p->style->state;
    const uint32_t serial = s->serial;
    if (!p->reshape && serial == p->seen) {
        return;
    }
    q15 v[JIM_PLAY_STYLE_OWN];
    for (unsigned i = 0; i < JIM_PLAY_STYLE_OWN; i++) {
        v[i] = p->asked_at == serial && p->asked_setting == i ? p->asked_value : s->setting[i];
    }
    jim_curve_classic(&p->curve, v[ATTACK], v[DECAY], v[SUSTAIN], v[RELEASE]);
    const int same = s->curve && jim_curve_same(s->curve, &p->curve);
    if (s->serial != serial) {
        return; /* it changed under the reading: the next pass reads it whole */
    }
    if (same || jim_play_style_set_curve(p->style, &p->curve) == 0) {
        p->reshape = 0;
        p->seen = serial; /* asked: the curve's arrival moves the serial on, and it is compared once more */
    }
}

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

/* A setting's value as the page shows it: "4.8 ms", "2.3 s", "70%", "mono", "off", "15 cents", "2 st". */
static JIM_COLD void format(unsigned setting, q15 value, char *out, int max)
{
    const uint32_t shown = setting == ATTACK ? jim_curve_line_knob_us(value)
                           : setting == DECAY || setting == RELEASE ? jim_curve_fall_knob_us(value)
                           : setting == SUSTAIN ? ((uint32_t)(value < 0 ? 0 : value) * 1000u + Q15_MAX / 2) / Q15_MAX
                           : jim_voice_shown(setting, value);
    char n[12];
    switch (setting) {
    case ATTACK:
    case DECAY:
    case RELEASE: format_time(shown, out, max); break;
    case JIM_VOICE_GLIDE:
        if (shown) {
            format_time(shown, out, max);
        } else {
            jim_str_copy(out, max, "off");
        }
        break;
    case SUSTAIN:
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
static JIM_COLD void draw_curve(const jim_canvas *c, const q15 v[SETTINGS], int x0, int x1, int y0, int y1)
{
    const int w = x1 - x0, quarter = w / 4;
    int widths[3];
    const int knobs[3] = { v[ATTACK], v[DECAY], v[RELEASE] };
    for (int i = 0; i < 3; i++) {
        const int k = knobs[i] < 0 ? 0 : knobs[i];
        widths[i] = 4 + (int)(((int32_t)k * (quarter - 4)) >> 15);
    }
    const int sustain = v[SUSTAIN] < 0 ? 0 : v[SUSTAIN];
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

/* The page: the envelope's curve and the four values, or with shift held the play mode layer. Records
 * "voice.<name>" for each of the four values shown ("voice.attack": "4.8 ms") and "voice.layer" ("envelope" or
 * "play mode"). The core draws the bar below it. */
static JIM_COLD void draw(const void *state, const jim_canvas *c)
{
    const page *p = state;
    q15 values[SETTINGS];
    for (unsigned s = 0; s < SETTINGS; s++) { /* each one 16-bit load: always a whole value */
        values[s] = p->style && s < p->style->state->count ? p->style->state->setting[s] : 0;
    }
    const int shift = p->shift;
    const jim_rect a = jim_ui_safe();
    const int cell = (a.x1 - a.x0) / JIM_ENCODER_COUNT, top = a.y0 + 6;
    const int bottom = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR;
    const int value_y = bottom - JIM_GLYPH_H, label_y = value_y - JIM_GLYPH_H - 5;
    const int layer = shift ? (int)JIM_PARAM_SHIFT : 0;
    jim_ui_note("voice.layer", shift ? "play mode" : "envelope", a.x0, top, a.x1 - a.x0, label_y - top);
    if (shift) { /* the play mode, large, where the curve is */
        char mode[16];
        format(JIM_VOICE_MODE, values[JIM_VOICE_MODE], mode, (int)sizeof mode);
        const int y = top + (label_y - 8 - top - JIM_GLYPH_H * 3) / 2;
        jim_text(c, a.x0 + (a.x1 - a.x0 - jim_text_width(3, mode)) / 2, y, 3, mode, JIM_UI_TEXT);
    } else {
        draw_curve(c, values, a.x0 + 12, a.x1 - 12, top + 4, label_y - 12);
    }
    for (int e = 0; e < JIM_ENCODER_COUNT; e++) {
        const unsigned s = (unsigned)(layer + e);
        const char *label = names[s];
        char value[16], name[JIM_UI_NAME_MAX];
        format(s, values[s], value, (int)sizeof value);
        const int x = a.x0 + e * cell;
        const int lx = x + (cell - jim_text_width(1, label)) / 2, vx = x + (cell - jim_text_width(1, value)) / 2;
        jim_text(c, lx, label_y, 1, label, JIM_UI_DIM);
        jim_text(c, vx, value_y, 1, value, jim_ui_encoder_colour((jim_encoder)e));
        jim_str_copy(name, JIM_UI_NAME_MAX, "voice.");
        jim_str_append(name, JIM_UI_NAME_MAX, label);
        jim_ui_note(name, value, vx, value_y, jim_text_width(1, value), JIM_GLYPH_H);
    }
}

const jim_module jim_engine_playstyle = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH_PLAY_STYLE,
    .id = "org.jimos.playstyle",
    .name = "voice",
    .state_size = sizeof(page),
    .state_align = _Alignof(page),
    .keys = JIM_MKEY_BIT(JIM_MKEY_SHIFT), /* to show the play mode layer while shift is held */
    .endless = 0xFFu, /* every setting is the core's: a turn asks for a change, no value is kept here */
    .params = {
        { "attack", 0 }, { "decay", 0 }, { "sustain", 0 }, { "release", 0 },
        { "play mode", 0 }, { "glide", 0 }, { "unison", 0 }, { "bend range", 0 },
    },
    .help = { "shift + left, right: bend" },
    .init = init,
    .handle_event = handle_event,
    .background = background,
    .draw = draw,
};
