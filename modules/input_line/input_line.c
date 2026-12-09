/*
 * The line in (E212): the platform's input it asked for (JIM_ROUTE_LINE: at init and whenever its page is
 * shown), passed through to the input channel (silence with none), and watched by a scope (jim/dsp/scope.h) for its
 * page's top row.
 *
 * Gain (white, endless): 1 dB a detent, asked of the core (JIM_ACTION_SET_INPUT_GAIN). A turn counts from the gain
 * the module asked for last; process() follows the state's (whoever asked) once its request has landed, or 0.1 s after
 * it at the most (a request another changed first). So quick turns, faster than a chunk, add up.
 */
#include "jim/engines/input_line.h"

#include "jim/dsp/scope.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#define SCOPE_FRAMES 1024u /* a column: 23 ms, so the waveform shows the last 1.5 s */
#define GAIN_MIN (-48)
#define GAIN_MAX 80
#define GAIN_HOLD 4410u /* frames a request is given to land: 0.1 s */

typedef struct input_line {
    jim_scope scope;
    const jim_state *state;
    int (*post)(const void *self, const jim_action *action);
    int16_t gain_want;  /* the gain to count from: the state's, or the last asked while it lands */
    uint32_t gain_hold; /* frames left before following the state again (0: following it) */
} input_line;

static void ask(input_line *s, uint8_t type, int32_t value)
{
    if (s->post) {
        const jim_action a = { type, 0, 0, value };
        s->post(s, &a);
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    input_line *s = state;
    jim_scope_init(&s->scope, SCOPE_FRAMES);
    s->state = config->state;
    s->post = config->post;
    s->gain_want = s->state ? s->state->input.gain_half_db : 0;
    s->gain_hold = 0;
    ask(s, JIM_ACTION_SET_ROUTE, JIM_ROUTE_LINE);
}

static void handle_event(void *state, const jim_event *e)
{
    input_line *s = state;
    if (e->type == JIM_EVENT_SHOWN && e->value) {
        ask(s, JIM_ACTION_SET_ROUTE, JIM_ROUTE_LINE); /* its page shown: the platform's input is this one */
    } else if (e->type == JIM_EVENT_TURN && e->param == JIM_INPUT_LINE_GAIN && s->state) {
        int32_t want = s->gain_want + 2 * (int32_t)e->value;
        want = want < GAIN_MIN ? GAIN_MIN : want > GAIN_MAX ? GAIN_MAX : want;
        s->gain_want = (int16_t)want;
        s->gain_hold = GAIN_HOLD;
        ask(s, JIM_ACTION_SET_INPUT_GAIN, want);
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    input_line *s = state;
    for (uint32_t i = 0; i < frames; i++) { /* in place allowed: each frame read before it is written */
        const q31 l = in_left ? in_left[i] : 0, r = in_right ? in_right[i] : 0;
        out_left[i] = l;
        out_right[i] = r;
    }
    jim_scope_feed(&s->scope, out_left, out_right, frames);
    if (s->state) { /* the gain to count from: the state's, once a request has landed (or had its time) */
        const int16_t now = s->state->input.gain_half_db;
        s->gain_hold = now == s->gain_want || s->gain_hold <= frames ? 0u : s->gain_hold - frames;
        s->gain_want = s->gain_hold ? s->gain_want : now;
    }
}

/* The gain in words: "+6 dB", "-3.5 dB", "0 dB". */
static JIM_COLD void gain_words(int32_t half_db, char *text, uint32_t max)
{
    char n[12];
    const int32_t a = half_db < 0 ? -half_db : half_db;
    jim_str_copy(text, (int)max, half_db > 0 ? "+" : half_db < 0 ? "-" : "");
    jim_decimal(n, a / 2);
    jim_str_append(text, (int)max, n);
    jim_str_append(text, (int)max, a & 1 ? ".5 dB" : " dB");
}

static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const input_line *s = state;
    if (param != JIM_INPUT_LINE_GAIN || !s->state) {
        return -2;
    }
    const int32_t g = s->state->input.gain_half_db; /* one field: no tear to guard against */
    gain_words(g, text, max);
    return (int)((g - GAIN_MIN) * 1000 / (GAIN_MAX - GAIN_MIN));
}

/* The top row: "monitoring" (or "off") and the gain over the scope, in white, the gain's encoder. */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const input_line *s = state;
    const jim_rgb565 colour = jim_ui_encoder_colour(JIM_ENCODER_3);
    const int on = s->state && s->state->input.monitor;
    const char *heard = on ? "monitoring" : "off";
    char gain[16];
    gain_words(s->state ? s->state->input.gain_half_db : 0, gain, sizeof gain);
    jim_text(canvas, x0 + 2, y0 + 2, 1, heard, on ? JIM_UI_TEXT : JIM_UI_DIM);
    const int w = jim_text_width(1, gain);
    jim_text(canvas, x1 - 2 - w, y0 + 2, 1, gain, colour);
    jim_ui_note("input.monitor", on ? "on" : "off", x0 + 2, y0 + 2, jim_text_width(1, heard), JIM_GLYPH_H);
    jim_ui_note("input.gain", gain, x1 - 2 - w, y0 + 2, w, JIM_GLYPH_H);
    jim_ui_scope(canvas, x0, y0 + 4 + JIM_GLYPH_H, x1, y1 - 2, s->scope.lo, s->scope.hi, JIM_SCOPE_COLUMNS,
                 s->scope.head, colour);
}

/* The waveform moves while it holds sound; silence (every column within a step of 0) is still. */
static JIM_COLD int animating(const void *state)
{
    const input_line *s = state;
    return jim_scope_peak(&s->scope) > 1;
}

const jim_module jim_engine_input_line = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_INPUT,
    .id = "org.jimos.input.line",
    .name = "line in",
    .state_size = sizeof(input_line),
    .state_align = _Alignof(input_line),
    .endless = 1u << JIM_INPUT_LINE_GAIN,
    .flags = JIM_FLAG_INPUT_JACK, /* a cable into the jack makes it the input */
    .params = { { "-", 0 }, { "-", 0 }, { "gain", 0 }, { "-", 0 } },
    .help = { "the line input jack", "heard while monitoring" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .animating = animating,
    .visual = visual,
    .show = show,
};
