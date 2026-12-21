/*
 * The FM radio (E212): the platform's input it asked for (JIM_ROUTE_RADIO: at init and whenever its page is shown),
 * passed through to the input channel (silence with none), and watched by a scope (jim/dsp/scope.h) for its page's top
 * row. The receiver is the core's, reached through the radio service (config->radio; ADR 0020, E243): tuning and
 * seeking are its requests, and what it is tuned to, its signal, whether it is busy and the band's limits are its
 * state, as the platform reports them. Without the service (a platform with no receiver) the page stays still.
 *
 * Tuning (blue, 10 units of 10 kHz a detent; shift + blue, 1) and gain (white, 1 dB a detent) count from what the
 * module asked for last; process() follows the state's (the receiver's frequency, the input's gain: whoever moved them,
 * a seek included) once a request has landed, or after a while at the most (0.5 s for a tune, the receiver being slower;
 * 0.1 s for the gain). So quick turns add up. The frequency stops at the band's ends.
 *
 * The de-emphasis (issue #66), a setting on the settings page: 50 us (Europe, Asia, Australia) or 75 us (the Americas,
 * Korea). The core's, kept across restarts whichever input is chosen: the setting shows the radio service's state and
 * a change is its request.
 */
#include "jim/engines/input_radio.h"

#include "jim/dsp/scope.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#define SCOPE_FRAMES 1024u /* a column: 23 ms, so the waveform shows the last 1.5 s */
#define GAIN_MIN (-48)
#define GAIN_MAX 80
#define GAIN_HOLD 4410u  /* frames a gain request is given to land: 0.1 s */
#define TUNE_HOLD 22050u /* and a tune: 0.5 s (the main loop hands it on, the receiver tunes, the core asks it) */
#define COARSE 10        /* 100 kHz a detent */

typedef struct input_radio {
    jim_scope scope;
    const jim_input_service *input; /* the input service: route, gain, monitoring */
    const jim_radio_service *radio; /* the core's table (not into this state), or null: no receiver here */
    int16_t gain_want;  /* the gain to count from: the state's, or the last asked while it lands */
    uint16_t freq_want; /* the frequency to count from, the same way */
    uint32_t gain_hold, freq_hold; /* frames left before following the state again (0: following it) */
    uint8_t seeking;               /* the last request was a seek (the top row says "seeking" while busy) */
    const jim_usb_out_status *usb_out; /* issue #124: what a computer hears, when "usb out" chooses this; or null */
} input_radio;

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    input_radio *s = state;
    jim_scope_init(&s->scope, SCOPE_FRAMES);
    s->input = config->input;
    s->usb_out = config->usb_out ? config->usb_out->state : 0;
    s->gain_want = s->input ? s->input->state->gain_half_db : 0;
    s->radio = config->radio;
    s->freq_want = s->radio && s->radio->state->freq ? s->radio->state->freq : (uint16_t)JIM_INPUT_RADIO_START;
    s->gain_hold = s->freq_hold = 0;
    s->seeking = 0;
    (void)jim_input_route(s->input, JIM_ROUTE_RADIO);
}

/* Its one setting (issue #66): the choices in the order of their microseconds. */
enum { DEEMPHASIS_50, DEEMPHASIS_75 };
static const char *const deemphasis_choices[] = { "50 us", "75 us", 0 };
static const jim_setting_info radio_settings[] = { { "de-emphasis", deemphasis_choices }, { 0, 0 } };

static JIM_COLD uint32_t setting(const void *state, uint32_t index)
{
    const input_radio *s = state;
    (void)index;
    return s->radio && s->radio->state->deemphasis == JIM_RADIO_DEEMPHASIS_50 ? DEEMPHASIS_50 : DEEMPHASIS_75;
}

static void tune(input_radio *s, int32_t by)
{
    if (!s->radio) {
        return;
    }
    const int32_t lo = s->radio->state->freq_min, hi = s->radio->state->freq_max;
    int32_t want = (int32_t)s->freq_want + by;
    want = want < lo ? lo : want > hi ? hi : want;
    s->freq_want = (uint16_t)want;
    s->freq_hold = TUNE_HOLD;
    s->seeking = 0;
    (void)jim_radio_tune(s->radio, (uint32_t)want);
}

static void handle_event(void *state, const jim_event *e)
{
    input_radio *s = state;
    if (e->type == JIM_EVENT_SHOWN && e->value) {
        (void)jim_input_route(s->input, JIM_ROUTE_RADIO); /* its page shown: the platform's input is this one */
        return;
    }
    if (e->type == JIM_EVENT_SETTING && e->param == 0) { /* the settings page: asked of the core, which keeps it */
        (void)jim_radio_deemphasis(s->radio, e->value == DEEMPHASIS_50 ? JIM_RADIO_DEEMPHASIS_50 : JIM_RADIO_DEEMPHASIS_75);
        return;
    }
    if (e->type != JIM_EVENT_TURN || !s->input || !e->value) {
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
        s->freq_hold = 0; /* where the seek lands is the receiver's to say */
        (void)jim_radio_seek(s->radio, e->value > 0 ? 1 : -1);
        break;
    case JIM_INPUT_RADIO_GAIN: {
        int32_t want = s->gain_want + 2 * (int32_t)e->value;
        want = want < GAIN_MIN ? GAIN_MIN : want > GAIN_MAX ? GAIN_MAX : want;
        s->gain_want = (int16_t)want;
        s->gain_hold = GAIN_HOLD;
        (void)jim_input_gain(s->input, want);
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
    (void)jim_usb_out_add(s->usb_out, 0, out_left, out_right, frames); /* issue #124: sent while chosen */
    if (s->input) { /* what to count from: the state's, once a request has landed (or had its time) */
        const int16_t gain = s->input->state->gain_half_db;
        s->gain_hold = gain == s->gain_want || s->gain_hold <= frames ? 0u : s->gain_hold - frames;
        s->gain_want = s->gain_hold ? s->gain_want : gain;
        const uint16_t freq = s->radio ? s->radio->state->freq : 0; /* 0: the receiver hasn't said */
        s->freq_hold = freq == s->freq_want || s->freq_hold <= frames ? 0u : s->freq_hold - frames;
        s->freq_want = s->freq_hold || !freq ? s->freq_want : freq;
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

/* A frequency in words, MHz: 9370 is "93.70" (big in its block: no unit, an FM dial's way). */
static JIM_COLD void freq_words(uint32_t freq, char *text, uint32_t max)
{
    char n[12];
    jim_decimal(n, (int32_t)(freq / 100u));
    jim_str_copy(text, (int)max, n);
    jim_str_append(text, (int)max, (freq % 100u) < 10u ? ".0" : ".");
    jim_decimal(n, (int32_t)(freq % 100u));
    jim_str_append(text, (int)max, n);
}

/* The frequency shown: the receiver's, or (before it has said) where tuning starts. */
static JIM_COLD uint32_t shown_freq(const input_radio *s)
{
    const uint16_t f = s->radio ? s->radio->state->freq : 0;
    return f ? f : s->freq_want;
}

static JIM_COLD int busy_seeking(const input_radio *s)
{
    return s->radio && s->radio->state->busy && s->seeking;
}

static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const input_radio *s = state;
    switch (param) {
    case JIM_INPUT_RADIO_TUNE:
    case JIM_INPUT_RADIO_FINE: {
        const uint32_t f = shown_freq(s);
        const uint32_t lo = s->radio ? s->radio->state->freq_min : f, hi = s->radio ? s->radio->state->freq_max : f;
        freq_words(f, text, max);
        return hi > lo && f >= lo ? (int)((f - lo) * 1000u / (hi - lo)) : -1;
    }
    case JIM_INPUT_RADIO_SEEK:
        jim_str_copy(text, (int)max, busy_seeking(s) ? "seeking" : "turn");
        return -1;
    case JIM_INPUT_RADIO_GAIN: {
        if (!s->input) {
            return -2;
        }
        const int32_t g = s->input->state->gain_half_db; /* one field: no tear to guard against */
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
    const int on = s->input && s->input->state->monitor;
    const char *heard = on ? "monitoring" : "off";
    char gain[16], signal[24], n[12];
    gain_words(s->input ? s->input->state->gain_half_db : 0, gain, sizeof gain);
    if (busy_seeking(s)) {
        jim_str_copy(signal, sizeof signal, "seeking");
    } else if (s->radio && s->radio->state->busy) {
        jim_str_copy(signal, sizeof signal, "tuning");
    } else {
        jim_decimal(n, s->radio ? s->radio->state->rssi : 0);
        jim_str_copy(signal, sizeof signal, "signal ");
        jim_str_append(signal, sizeof signal, n);
        jim_str_append(signal, sizeof signal, " snr ");
        jim_decimal(n, s->radio ? s->radio->state->snr : 0);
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
        [JIM_INPUT_RADIO_FINE] = { "fine tuning", 0 },
    },
    .help = { "the fm receiver, 64 to 108 mhz", "heard while monitoring" },
    .settings = radio_settings,
    .setting = setting,
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .animating = animating,
    .visual = visual,
    .show = show,
};
