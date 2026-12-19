/*
 * pulse: the sync pulse out (issue #74; the OP-1 guide 10.7-10.8, p. 33). The owner: a module, not the core; a click
 * on the left, the mix on the right.
 *
 * Put last in the master's effects rack, the output becomes two mono signals: on the left a pulse at every eighth note
 * (two a beat), or every sixteenth (blue's "1/16": a double-tempo click), while the transport plays; on the right the
 * sound as it came, summed to mono. A small instrument that follows sync pulses takes the left of a stereo cable and
 * starts with the transport; its own sound can come back into the right through its output.
 *
 * Each pulse is a positive square, `length` long (orange, 1-20 ms, 5 at first), as loud as green says; it starts on
 * its tick's exact frame (jim/dsp/tick.h), whatever the host's block size. Starting the transport on a pulse's tick
 * sends that pulse at once. Stopped, the left is silent: nothing for the instrument to step on. The recorder records
 * after the master's effects, so it records this as heard.
 *
 * Fixed point (jim/dsp/fixed.h); the audio path multiplies and shifts only.
 */
#include "jim/engines/pulse.h"

#include <stddef.h>

#include "jim/dsp/tick.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#define LENGTH_MIN_MS 1
#define LENGTH_MAX_MS 20

static const char *const rate_choices[] = { "1/8", "1/16", NULL };

typedef struct pulse_state {
    const jim_clock *clock;     /* null: no transport service, no pulses */
    jim_tick_reader reader;
    q31 level;                  /* the pulse's height */
    q31 mix;                    /* the right's gain on the mono sum */
    uint32_t length;            /* frames a pulse */
    uint32_t left;              /* frames of the pulse sounding still to send */
    uint8_t sixteenths;         /* blue: 0 eighths, 1 sixteenths */
    uint8_t was_running;
    uint8_t lit;                /* the pulse last sent, its place in a 4/4 bar + 1, while running; 0: none */
    q15 values[JIM_ENCODERS];
} pulse_state;

static uint32_t choice(q15 v, uint32_t n)
{
    return ((uint32_t)v * (n - 1u) + 16384u) >> 15;
}

static int32_t length_ms(q15 v)
{
    return LENGTH_MIN_MS + ((int32_t)v * (LENGTH_MAX_MS - LENGTH_MIN_MS) + Q15_MAX / 2) / Q15_MAX;
}

static void set(pulse_state *s, uint32_t p, q15 v)
{
    v = v < 0 ? 0 : v;
    s->values[p] = v;
    switch (p) {
    case PULSE_PARAM_RATE: s->sixteenths = (uint8_t)choice(v, 2u); break;
    case PULSE_PARAM_LEVEL: s->level = q15_to_q31(v); break;
    case PULSE_PARAM_MIX: s->mix = v == Q15_MAX ? Q31_MAX : q15_to_q31(v); break; /* the top: as it came */
    case PULSE_PARAM_LENGTH: s->length = (uint32_t)length_ms(v) * 441u / 10u; break; /* 44.1 frames a ms */
    default: break;
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    pulse_state *s = state;
    s->clock = config->transport ? &config->transport->state->clock : NULL;
    for (uint32_t p = 0; p < JIM_ENCODERS; p++) {
        set(s, p, jim_engine_pulse.params[p].initial);
    }
}

static void handle_event(void *state, const jim_event *event)
{
    if (event->type == JIM_EVENT_PARAM && event->param < JIM_ENCODERS) {
        set(state, event->param, event->value);
    }
}

/* Whether `tick` is a pulse's: a multiple of 24 ticks (a sixteenth at 96 a beat) or 48; tick / 3 by a multiply. If so,
 * its place in a 4/4 bar (16 or 8 a bar) + 1; else 0. */
static uint32_t on_grid(uint32_t tick, uint32_t sixteenths)
{
    const uint32_t shift = sixteenths ? 3u : 4u, div = sixteenths ? 24u : 48u;
    const uint32_t q = (jim_tick_mul_hi(tick, 0xAAAAAAABu) >> 1) >> shift;
    return tick - q * div == 0u ? (q & (sixteenths ? 15u : 7u)) + 1u : 0u;
}

/* The left from frame `from` to `to`: the pulse while it lasts, then silence. */
static void pulse_out(pulse_state *s, q31 *out, uint32_t from, uint32_t to)
{
    for (uint32_t n = from; n < to; n++) {
        out[n] = s->left ? s->level : 0;
        s->left -= s->left != 0u;
    }
}

static void start(pulse_state *s, uint32_t place)
{
    s->left = s->length;
    s->lit = (uint8_t)place;
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    pulse_state *s = state;
    /* the right first: the left is written over in place */
    for (uint32_t n = 0; n < frames; n++) {
        const q31 l = in_left ? in_left[n] : 0, r = in_right ? in_right[n] : 0;
        const q31 mono = (l >> 1) + (r >> 1);
        out_right[n] = s->mix == Q31_MAX ? mono : q31_mul_q31(mono, s->mix);
    }
    const jim_clock *c = s->clock;
    uint32_t ticks[16], at[16], k = 0;
    if (c != NULL && c->frames_per_tick_q16 != 0u) {
        k = jim_tick_read(&s->reader, c->tick, c->tick_fraction, c->frames_per_tick_q16, frames, ticks, at, 16);
    }
    const int running = c != NULL && c->running;
    uint32_t done = 0;
    const uint32_t first = running && !s->was_running && c->tick_fraction == 0u ? on_grid(c->tick, s->sixteenths) : 0u;
    if (first && (k == 0u || at[0] != 0u)) {
        start(s, first); /* started on a pulse's tick: it goes out now */
    }
    for (uint32_t i = 0; i < k; i++) {
        const uint32_t place = running ? on_grid(ticks[i], s->sixteenths) : 0u;
        if (!place) {
            continue;
        }
        pulse_out(s, out_left, done, at[i]);
        done = at[i];
        start(s, place);
    }
    pulse_out(s, out_left, done, frames);
    s->was_running = (uint8_t)running;
    s->lit = running ? s->lit : 0u;
}

/* The page's picture: a 4/4 bar's pulses (8, or 16), each as long as orange and as tall as green says, along a
 * baseline; while the transport plays, the one last sent lit. */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const pulse_state *s = state;
    const int n = s->sixteenths ? 16 : 8, cell = (x1 - x0) / n, base = y1 - 6;
    const int tall = (int)((y1 - y0 - 12) * (int32_t)s->values[PULSE_PARAM_LEVEL] / Q15_MAX);
    const int wide = 2 + (cell - 6) * (length_ms(s->values[PULSE_PARAM_LENGTH]) - LENGTH_MIN_MS) /
                             (LENGTH_MAX_MS - LENGTH_MIN_MS);
    const int lit = (int)s->lit - 1;
    for (int i = 0; i < n; i++) {
        const int left = x0 + i * cell + 2;
        jim_fill(canvas, left, base - (tall > 1 ? tall : 1), left + wide, base,
                 i == lit ? jim_ui_encoder_colour(JIM_ENCODER_2) : JIM_UI_DIM);
    }
    jim_fill(canvas, x0, base, x0 + n * cell, base + 1, JIM_UI_DIM);
}

/* Redrawn every frame while a pulse is lit (the transport plays). */
static JIM_COLD int animating(const void *state)
{
    return ((const pulse_state *)state)->lit != 0u;
}

/* The length in milliseconds; the rest the host's way. */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const pulse_state *s = state;
    if (param != PULSE_PARAM_LENGTH || max < 8u) {
        return -2;
    }
    jim_decimal(text, length_ms(s->values[param]));
    jim_str_append(text, (int)max, " ms");
    return (int)((int32_t)s->values[param] * 1000 / Q15_MAX);
}

const jim_module jim_engine_pulse = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_EFFECT,
    .listed = { 0, 0, PULSE_PARAM_MIX + 1u }, /* the effects list shows the mix, on white */
    .id = "org.jimos.pulse",
    .name = "pulse",
    .state_size = sizeof(pulse_state),
    .state_align = _Alignof(pulse_state),
    .params = {
        [PULSE_PARAM_RATE] = { "rate", 0 },
        [PULSE_PARAM_LEVEL] = { "pulse", 29204 }, /* -1 dB */
        [PULSE_PARAM_MIX] = { "mix", Q15_MAX },
        [PULSE_PARAM_LENGTH] = { "length", 6899 }, /* 5 ms */
    },
    .choices = { [PULSE_PARAM_RATE] = rate_choices },
    .help = { "left: a sync pulse while it plays", "right: the sound in mono", "put it last on the master" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .visual = visual,
    .animating = animating,
    .show = show,
};
