/*
 * swell: an expression whose envelope is not attack, decay, sustain, release (E296).
 *
 * The example of a second synth expression (ADR 0020, section 3; docs/modules.md, "The envelope's curve"): what a
 * third party writes to give the synth channel another envelope. Shift + T2 chooses it; every instrument on the
 * channel then plays by it, and none of them knows.
 *
 * The shape: after a key goes down nothing for `delay`, then a soft rise to full in `rise`; while the key stays
 * down the level falls to a quarter and comes back, each way in `pulse`, round and round; released, it falls to
 * nothing in `release`. As a curve (jim/dsp/curve.h), five segments:
 *
 *   held      1  HOLD  the delay
 *             2  EASE  to full            (the rise)
 *             3  EASE  to a quarter       (the pulse, down)
 *             4  EASE  to full            (the pulse, up)       loop: from segment 3
 *   released  1  FALL  to nothing
 *
 * The four values are the expression's first four settings, the expression module's own (JIM_EXPRESSION_OWN): the
 * core keeps them and saves them with the sound, and this module says what they mean. It keeps none itself. Whenever
 * the expression changed, background() makes the curve from the four and, if the core plays another, asks for it.
 *
 * Small on purpose: no draw(), the page is the core's blocks from the four parameters, their values in words by
 * show().
 */
#include "jim/engines/swell.h"

#include "jim/dsp/curve.h"
#include "jim/gfx.h"

#define GRID 100             /* a setting's steps, one a detent */
#define DELAY_MAX_US 1000000u /* the delay at the top of its knob */
#define PULSE_LOW (Q31_MAX / 4)
enum { DELAY, RISE, PULSE, RELEASE, OWN };

typedef struct swell_state {
    const jim_expression_service *style;
    /* the last change asked for, until the state shows it (its serial moves on): a second turn before then counts
     * from this, not from the state's older value */
    uint32_t asked_at;
    uint8_t asked_setting;
    q15 asked_value;
    uint8_t reshape; /* the curve to make and compare (background) */
    uint32_t seen;   /* the expression's serial when the curve was last compared */
    jim_curve curve; /* the curve asked for: in the module's own memory, where the core reads it */
} swell_state;

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    swell_state *s = state;
    s->style = config ? config->expression : 0;
    s->asked_at = 0;
    s->reshape = 1;
    s->seen = 0;
}

/* A setting as it is, or as it was last asked for here if the state doesn't show that yet. */
static JIM_COLD q15 value_of(const swell_state *s, uint32_t serial, unsigned setting)
{
    const q15 v = s->asked_at == serial && s->asked_setting == setting ? s->asked_value
                                                                       : s->style->state->setting[setting];
    return v < 0 ? 0 : v;
}

/* A knob's time in microseconds: the delay linear to a second, the others the fall's knob (5 ms to 10 s). */
static JIM_COLD uint32_t time_of(unsigned setting, q15 value)
{
    return setting == DELAY ? ((uint32_t)value * (DELAY_MAX_US / 1000u) + (uint32_t)Q15_MAX / 2u) / (uint32_t)Q15_MAX * 1000u
                            : jim_curve_fall_knob_us(value);
}

static JIM_COLD void handle_event(void *state, const jim_event *event)
{
    swell_state *s = state;
    if (event->type == JIM_EVENT_TURN && s->style && event->param < OWN) {
        const uint32_t serial = s->style->state->serial;
        const q15 from = value_of(s, serial, event->param);
        int i = (from * GRID + Q15_MAX / 2) / Q15_MAX + event->value;
        i = i < 0 ? 0 : i > GRID ? GRID : i;
        const q15 to = (q15)(i * Q15_MAX / GRID);
        if (to != from && jim_expression_set(s->style, event->param, to) == 0) {
            s->asked_at = serial;
            s->asked_setting = (uint8_t)event->param;
            s->asked_value = to;
            s->reshape = 1;
        }
    }
}

/* The curve of the four values. */
static JIM_COLD void shape(jim_curve *c, const q15 v[OWN])
{
    const q31 pulse = jim_curve_fall_factor(time_of(PULSE, v[PULSE]));
    *c = (jim_curve){ .held = 4, .released = 1, .loop = 3 };
    c->segment[0] = (jim_curve_segment){ 0, jim_curve_hold_ticks(time_of(DELAY, v[DELAY])), JIM_CURVE_HOLD, { 0 } };
    c->segment[1] = (jim_curve_segment){ Q31_MAX, jim_curve_fall_factor(time_of(RISE, v[RISE])), JIM_CURVE_EASE, { 0 } };
    c->segment[2] = (jim_curve_segment){ PULSE_LOW, pulse, JIM_CURVE_EASE, { 0 } };
    c->segment[3] = (jim_curve_segment){ Q31_MAX, pulse, JIM_CURVE_EASE, { 0 } };
    c->segment[4] = (jim_curve_segment){ 0, jim_curve_fall_factor(time_of(RELEASE, v[RELEASE])), JIM_CURVE_FALL, { 0 } };
}

/* Every main-loop pass: after the expression changed (a turn here, a sound loaded), the curve the four values make
 * is compared with the one the core plays and asked for if they differ. Nothing changed: two loads and a compare. */
static JIM_COLD void background(void *state)
{
    swell_state *s = state;
    if (!s->style) {
        return;
    }
    const jim_expression_status *st = s->style->state;
    const uint32_t serial = st->serial;
    if (!s->reshape && serial == s->seen) {
        return;
    }
    q15 v[OWN];
    for (unsigned i = 0; i < OWN; i++) {
        v[i] = value_of(s, serial, i);
    }
    shape(&s->curve, v);
    const int same = st->curve && jim_curve_same(st->curve, &s->curve);
    if (st->serial != serial) {
        return; /* it changed under the reading: the next pass reads it whole */
    }
    if (same || jim_expression_set_curve(s->style, &s->curve) == 0) {
        s->reshape = 0;
        s->seen = serial; /* asked: the curve's arrival moves the serial on, and it is compared once more */
    }
}

/* A block's words: the knob's time, "250 ms", "1.2 s"; its gauge where the knob stands. */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const swell_state *s = state;
    if (!s->style || param >= OWN) {
        return -2;
    }
    const q15 v = value_of(s, s->style->state->serial, param);
    const uint32_t us = time_of(param, v);
    char n[12];
    if (us < 1000000u) {
        jim_decimal(n, (int32_t)((us + 500u) / 1000u));
        jim_str_copy(text, (int)max, n);
        jim_str_append(text, (int)max, " ms");
    } else {
        const uint32_t tenths = (us + 50000u) / 100000u;
        jim_decimal(n, (int32_t)(tenths / 10u));
        jim_str_copy(text, (int)max, n);
        jim_str_append(text, (int)max, ".");
        jim_decimal(n, (int32_t)(tenths % 10u));
        jim_str_append(text, (int)max, n);
        jim_str_append(text, (int)max, " s");
    }
    return v * 1000 / Q15_MAX;
}

const jim_module jim_engine_swell = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH_EXPRESSION,
    .id = "org.jimos.swell",
    .name = "swell",
    .state_size = sizeof(swell_state),
    .state_align = _Alignof(swell_state),
    .endless = 0xFu, /* every value is the core's: a turn asks for a change, none is kept here */
    .params = { { "delay", 0 }, { "rise", 0 }, { "pulse", 0 }, { "release", 0 } },
    .help = { "a late, soft start, then a pulse" },
    .init = init,
    .handle_event = handle_event,
    .background = background,
    .show = show,
};
