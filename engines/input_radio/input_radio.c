/*
 * The FM radio (E212): the platform's input it asked for (JIM_ROUTE_RADIO: at init and whenever its page is shown),
 * passed through to the input channel (silence with none), and watched by a scope (jim/dsp/scope.h) for its page's top
 * row. The receiver is the core's: tuning and seeking are requests (JIM_ACTION_RADIO_TUNE, _SEEK), and what it is
 * tuned to, its signal and whether it is busy come back in the state (state.radio), as the platform reports them.
 *
 * Tuning (blue, 10 units of 10 kHz a detent; shift + blue, 1) and gain (white, 1 dB a detent) count from what the state
 * says, or from the module's own last request while the state hasn't caught up with it (turns quicker than the
 * receiver reports). The frequency stops at the band's ends.
 */
#include "jim/engines/input_radio.h"

#include "jim/dsp/scope.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#define SCOPE_FRAMES 1024u /* a column: 23 ms, so the waveform shows the last 1.5 s */
#define GAIN_MIN (-48)
#define GAIN_MAX 80
#define COARSE 10 /* 100 kHz a detent */

typedef struct input_radio {
    jim_scope scope;
    const jim_state *state;
    int (*post)(const void *self, const jim_action *action);
    int16_t gain_seen, gain_want; /* the state's gain when last read; what was asked since */
    uint16_t freq_seen, freq_want; /* the same for the frequency */
    uint8_t seeking;               /* the last request was a seek (the top row says "seeking" while busy) */
} input_radio;

static void ask(input_radio *s, uint8_t type, int32_t value)
{
    if (s->post) {
        const jim_action a = { type, 0, 0, value };
        s->post(s, &a);
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    input_radio *s = state;
    jim_scope_init(&s->scope, SCOPE_FRAMES);
    s->state = config->state;
    s->post = config->post;
    s->gain_seen = s->gain_want = s->state ? s->state->input.gain_half_db : 0;
    s->freq_seen = s->state ? s->state->radio.freq : 0;
    s->freq_want = s->freq_seen ? s->freq_seen : (uint16_t)JIM_INPUT_RADIO_START;
    s->seeking = 0;
    ask(s, JIM_ACTION_SET_ROUTE, JIM_ROUTE_RADIO);
}

static void tune(input_radio *s, int32_t by)
{
    const uint16_t now = s->state->radio.freq;
    if (now && now != s->freq_seen) { /* the receiver moved (a seek, a tune landed): from there */
        s->freq_seen = s->freq_want = now;
    }
    int32_t want = (int32_t)s->freq_want + by;
    want = want < (int32_t)JIM_RADIO_FREQ_MIN ? (int32_t)JIM_RADIO_FREQ_MIN
           : want > (int32_t)JIM_RADIO_FREQ_MAX ? (int32_t)JIM_RADIO_FREQ_MAX
                                                 : want;
    s->freq_want = (uint16_t)want;
    s->seeking = 0;
    ask(s, JIM_ACTION_RADIO_TUNE, want);
}

static void handle_event(void *state, const jim_event *e)
{
    input_radio *s = state;
    if (e->type == JIM_EVENT_SHOWN && e->value) {
        ask(s, JIM_ACTION_SET_ROUTE, JIM_ROUTE_RADIO); /* its page shown: the platform's input is this one */
        return;
    }
    if (e->type != JIM_EVENT_TURN || !s->state || !e->value) {
        return;
    }
    switch (e->param) {
    case JIM_INPUT_RADIO_TUNE:
        tune(s, COARSE * (int32_t)e->value);
        break;
    case JIM_INPUT_RADIO_FINE:
        tune(s, (int32_t)e->value);
        break;
    case JIM_INPUT_RADIO_SEEK:
        s->seeking = 1;
        ask(s, JIM_ACTION_RADIO_SEEK, e->value > 0 ? 1 : -1);
        break;
    case JIM_INPUT_RADIO_GAIN: {
        if (s->state->input.gain_half_db != s->gain_seen) { /* the state moved (asked by anyone): from there */
            s->gain_seen = s->gain_want = s->state->input.gain_half_db;
        }
        int32_t want = s->gain_want + 2 * (int32_t)e->value;
        want = want < GAIN_MIN ? GAIN_MIN : want > GAIN_MAX ? GAIN_MAX : want;
        s->gain_want = (int16_t)want;
        ask(s, JIM_ACTION_SET_INPUT_GAIN, want);
        break;
    }
    default:
        break;
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    input_radio *s = state;
    for (uint32_t i = 0; i < frames; i++) { /* in place allowed: each frame read before it is written */
        const q31 l = in_left ? in_left[i] : 0, r = in_right ? in_right[i] : 0;
        out_left[i] = l;
        out_right[i] = r;
    }
    jim_scope_feed(&s->scope, out_left, out_right, frames);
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

/* A frequency in words: 9370 is "93.70 mhz". */
static JIM_COLD void freq_words(uint32_t freq, char *text, uint32_t max)
{
    char n[12];
    jim_decimal(n, (int32_t)(freq / 100u));
    jim_str_copy(text, (int)max, n);
    jim_str_append(text, (int)max, (freq % 100u) < 10u ? ".0" : ".");
    jim_decimal(n, (int32_t)(freq % 100u));
    jim_str_append(text, (int)max, n);
    jim_str_append(text, (int)max, " mhz");
}

/* The frequency shown: the receiver's, or (before it has said) where tuning starts. */
static JIM_COLD uint32_t shown_freq(const input_radio *s)
{
    const uint16_t f = s->state ? s->state->radio.freq : 0;
    return f ? f : s->freq_want;
}

static JIM_COLD int busy_seeking(const input_radio *s)
{
    return s->state && s->state->radio.busy && s->seeking;
}

static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const input_radio *s = state;
    if (!s->state) {
        return -2;
    }
    switch (param) {
    case JIM_INPUT_RADIO_TUNE:
    case JIM_INPUT_RADIO_FINE: {
        const uint32_t f = shown_freq(s);
        freq_words(f, text, max);
        return (int)((f - JIM_RADIO_FREQ_MIN) * 1000u / (JIM_RADIO_FREQ_MAX - JIM_RADIO_FREQ_MIN));
    }
    case JIM_INPUT_RADIO_SEEK:
        jim_str_copy(text, (int)max, busy_seeking(s) ? "seeking" : "turn");
        return -1;
    case JIM_INPUT_RADIO_GAIN: {
        const int32_t g = s->state->input.gain_half_db; /* one field: no tear to guard against */
        gain_words(g, text, max);
        return (int)((g - GAIN_MIN) * 1000 / (GAIN_MAX - GAIN_MIN));
    }
    default:
        return -2;
    }
}

/* The top row: "monitoring" (or "off"), the signal (or "seeking") and the gain over the scope, in white, the gain's
 * encoder; the signal in green, seek's. */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const input_radio *s = state;
    const jim_rgb565 colour = jim_ui_encoder_colour(JIM_ENCODER_3);
    const int on = s->state && s->state->input.monitor;
    const char *heard = on ? "monitoring" : "off";
    char gain[16], signal[24], n[12];
    gain_words(s->state ? s->state->input.gain_half_db : 0, gain, sizeof gain);
    if (busy_seeking(s)) {
        jim_str_copy(signal, sizeof signal, "seeking");
    } else if (s->state && s->state->radio.busy) {
        jim_str_copy(signal, sizeof signal, "tuning");
    } else {
        jim_decimal(n, s->state ? s->state->radio.rssi : 0);
        jim_str_copy(signal, sizeof signal, "signal ");
        jim_str_append(signal, sizeof signal, n);
        jim_str_append(signal, sizeof signal, " snr ");
        jim_decimal(n, s->state ? s->state->radio.snr : 0);
        jim_str_append(signal, sizeof signal, n);
    }
    jim_text(canvas, x0 + 2, y0 + 2, 1, heard, on ? JIM_UI_TEXT : JIM_UI_DIM);
    const int sw = jim_text_width(1, signal), gw = jim_text_width(1, gain);
    jim_text(canvas, (x0 + x1 - sw) / 2, y0 + 2, 1, signal, jim_ui_encoder_colour(JIM_ENCODER_2));
    jim_text(canvas, x1 - 2 - gw, y0 + 2, 1, gain, colour);
    jim_ui_note("input.monitor", on ? "on" : "off", x0 + 2, y0 + 2, jim_text_width(1, heard), JIM_GLYPH_H);
    jim_ui_note("radio.signal", signal, (x0 + x1 - sw) / 2, y0 + 2, sw, JIM_GLYPH_H);
    jim_ui_note("input.gain", gain, x1 - 2 - gw, y0 + 2, gw, JIM_GLYPH_H);
    jim_ui_scope(canvas, x0, y0 + 4 + JIM_GLYPH_H, x1, y1 - 2, s->scope.lo, s->scope.hi, JIM_SCOPE_COLUMNS,
                 s->scope.head, colour);
}

/* The waveform moves while it holds sound; silence (every column within a step of 0) is still. */
static JIM_COLD int animating(const void *state)
{
    const input_radio *s = state;
    return jim_scope_peak(&s->scope) > 1;
}

const jim_module jim_engine_input_radio = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_INPUT,
    .id = "org.jimos.input.radio",
    .name = "fm radio",
    .state_size = sizeof(input_radio),
    .state_align = _Alignof(input_radio),
    .endless = (1u << JIM_INPUT_RADIO_TUNE) | (1u << JIM_INPUT_RADIO_SEEK) | (1u << JIM_INPUT_RADIO_GAIN) |
               (1u << JIM_INPUT_RADIO_FINE),
    .params = {
        [JIM_INPUT_RADIO_TUNE] = { "tuning", 0 },
        [JIM_INPUT_RADIO_SEEK] = { "seek", 0 },
        [JIM_INPUT_RADIO_GAIN] = { "gain", 0 },
        [3] = { "-", 0 },
        [JIM_INPUT_RADIO_FINE] = { "fine tuning", 0 },
    },
    .help = { "the fm receiver, 64 to 108 mhz", "heard while monitoring" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .animating = animating,
    .visual = visual,
    .show = show,
};
