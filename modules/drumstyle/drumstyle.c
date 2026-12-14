/*
 * The drum channel's expression page (ADR 0020, section 3; E283; the OP-1 guide's dynamic envelope, v2.2 p. 14;
 * docs/further-reading/plans/drum-envelope.md): the level over each hit: at its start, over its middle, at its end, and where the
 * middle sits.
 *
 * The settings are the core's (the expression service, jim/module.h): this module keeps none. It draws what the
 * state says, with the curve the drums themselves play (jim/dsp/drum_env.h), and asks for a change when an encoder
 * turns. No process().
 */
#include "jim/engines/drumstyle.h"

#include "jim/dsp/drum_env.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#define GRID 100 /* a setting's steps, one a detent */

typedef struct page {
    const jim_expression_service *style;
    /* the last change asked for, until the state shows it (its serial moves on): a second turn before then counts
     * from this, not from the state's older value */
    uint32_t asked_at;
    uint8_t asked_setting;
    q15 asked_value;
    uint8_t shift; /* held: there is no shift layer, so a turn then changes nothing */
} page;

static const char *const names[JIM_DRUM_ENV_SETTINGS] = { "attack", "middle", "release", "region" };

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    page *p = state;
    p->style = config ? config->expression : 0;
    p->asked_at = 0;
    p->shift = 0;
}

static JIM_COLD void handle_event(void *state, const jim_event *event)
{
    page *p = state;
    if (event->type == JIM_EVENT_KEY && event->param == JIM_MKEY_SHIFT) {
        p->shift = event->velocity != 0;
    } else if (event->type == JIM_EVENT_TURN && !p->shift && p->style && event->param < p->style->state->count &&
               event->param < JIM_DRUM_ENV_SETTINGS) {
        const jim_expression_status *s = p->style->state;
        const uint32_t serial = s->serial;
        const q15 from = p->asked_at == serial && p->asked_setting == event->param ? p->asked_value
                                                                                 : s->setting[event->param];
        int i = (int)(((from < 0 ? 0 : from) * GRID + Q15_MAX / 2) / Q15_MAX) + event->value;
        i = i < 0 ? 0 : i > GRID ? GRID : i;
        const q15 to = (q15)(i * Q15_MAX / GRID);
        if (to != from && jim_expression_set(p->style, event->param, to) == 0) {
            p->asked_at = serial;
            p->asked_setting = event->param;
            p->asked_value = to;
        }
    }
}

/* A Q16 position over the hit as a whole percentage, rounded. */
static JIM_COLD int32_t percent_q16(uint32_t x)
{
    return (int32_t)((x * 100u + 32768u) >> 16);
}

/* A setting's value as the page shows it: a level "75%", the region as the plateau's span "33-67%". */
static JIM_COLD void format(const jim_drum_env_shape *s, unsigned setting, char *out, int max)
{
    char n[12];
    if (setting < JIM_DRUM_ENV_REGION) {
        jim_decimal(n, (s->settings[setting] * 100 + Q15_MAX / 2) / Q15_MAX);
        jim_str_copy(out, max, n);
        jim_str_append(out, max, "%");
    } else { /* the plateau's span, as drum_env.h places it */
        jim_decimal(n, percent_q16(s->p0));
        jim_str_copy(out, max, n);
        jim_str_append(out, max, "-");
        jim_decimal(n, percent_q16(s->p1));
        jim_str_append(out, max, n);
        jim_str_append(out, max, "%");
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

/* The shape the state's settings make. */
static JIM_COLD void shape_of(const page *p, jim_drum_env_shape *s)
{
    jim_drum_env_init(s);
    for (unsigned i = 0; i < JIM_DRUM_ENV_SETTINGS && p->style && i < p->style->state->count; i++) {
        jim_drum_env_set(s, i, p->style->state->setting[i]); /* one 16-bit load: always a whole value */
    }
}

/* A block's words and gauge (the core's standard page: docs/further-reading/plans/ui-kit.md, "Blocks"): "75%", "33-67%". */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const page *p = state;
    if (param >= JIM_DRUM_ENV_SETTINGS || !p->style || param >= p->style->state->count) {
        return -2;
    }
    jim_drum_env_shape s;
    shape_of(p, &s);
    format(&s, param, text, (int)max);
    const int32_t v = s.settings[param] < 0 ? 0 : s.settings[param];
    return (int)(v * 1000 / Q15_MAX);
}

/* The page's picture, over the blocks: the curve. Records "drumenv.page" and "drumenv.<name>" for each value
 * ("drumenv.attack": "100%"). */
static JIM_COLD void visual(const void *state, const jim_canvas *c, int x0, int y0, int x1, int y1)
{
    const page *p = state;
    jim_drum_env_shape s;
    shape_of(p, &s);
    const int cell = (x1 - x0) / JIM_ENCODER_COUNT;
    jim_ui_note("drumenv.page", "dynamic envelope", x0, y0, x1 - x0, y1 - y0);
    draw_curve(c, &s, x0 + 12, x1 - 14, y0 + 8, y1 - 10);
    for (int e = 0; e < JIM_ENCODER_COUNT; e++) {
        char value[16], name[JIM_UI_NAME_MAX];
        format(&s, (unsigned)e, value, (int)sizeof value);
        jim_str_copy(name, JIM_UI_NAME_MAX, "drumenv.");
        jim_str_append(name, JIM_UI_NAME_MAX, names[e]);
        jim_ui_note(name, value, x0 + e * cell, y1, cell, JIM_GLYPH_H);
    }
}

const jim_module jim_engine_drumstyle = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_DRUM_EXPRESSION,
    .id = "org.jimos.drumstyle",
    .name = "envelope",
    .state_size = sizeof(page),
    .state_align = _Alignof(page),
    .keys = JIM_MKEY_BIT(JIM_MKEY_SHIFT),
    .endless = 0xFu, /* every setting is the core's: a turn asks for a change, no value is kept here */
    .params = { { "attack", 0 }, { "middle", 0 }, { "release", 0 }, { "region", 0 } },
    .help = { "levels over each hit" },
    .init = init,
    .handle_event = handle_event,
    .visual = visual,
    .show = show,
};
