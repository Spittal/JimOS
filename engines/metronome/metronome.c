/*
 * The metronome: the clock slot's module (ADR 0009; docs/plans/m5-time.md; the OP-1 guide 10.1-10.3, p. 32).
 *
 * The tempo: blue turns it a BPM a detent, shift + blue a tenth (10.2); the tempo key pressed on its page taps it:
 * the average of the last four intervals, rounded to a whole BPM, a gap of over 2 s starting again. 40-300 BPM (the
 * owner). Green sets the beats a bar. It asks the core for them (ABI 7, ADR 0012: SET_TEMPO, SET_METER); the core's
 * counter (core/os/src/clock.c) does the arithmetic and every module reads the result in the shared state.
 *
 * The click (10.3): it sounds while the transport runs (the state's `running`: play and stop are the host's, on every
 * page); orange is its pitch, all the way down off;
 * white its level. A short sine with a fast decay (7.5 ms) on every beat, starting on the beat's exact frame, the bar's first
 * beat an octave up and louder. It goes to every output (the owner, ADR 0009): the host adds it after the master.
 *
 * Tap timing: the module counts the frames it has been asked for, and a tap arrives between blocks, so a tap is timed
 * to the block (2.9 ms on the unit); four averaged. The tempo's division is idle()'s, in the main loop, before the
 * page's next frame (taps come from its page): nothing on the audio path divides.
 */
#include "jim/engines/metronome.h"

#include <stddef.h>

#include "jim/dsp/osc_sine.h"
#include "jim/dsp/tick.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#define BPM_MIN 4000u
#define BPM_MAX 30000u
#define FRAMES_X100_A_MINUTE 264600000u /* 60 s * 44100 * 100: bpm_x100 = this / frames a beat */
#define CLICK_FRAMES 1764u              /* 40 ms */
#define DECAY 2141041050                /* 0.997 a frame, Q31: 7.5 ms; 40 ms on it is down 46 dB */
#define METERS 6u

static const char *const meter_names[METERS + 1] = { "2/4", "3/4", "4/4", "5/4", "6/4", "7/4", 0 };

typedef struct metronome_state {
    const jim_state *shared; /* the core's state (ADR 0012) */
    int (*post)(const void *self, const jim_action *action);
    const jim_clock *clock;  /* the core's: the ticks (in the state's transport) */
    uint16_t bpm_x100;       /* the tempo asked for, as the state had it at the last block (or as just asked) */
    uint8_t beats_per_bar;
    q15 level;
    uint8_t pitch;           /* 0: off; else a MIDI note */
    uint32_t increment;      /* the click's phase step, and the accent's */
    uint32_t accent_increment;
    /* the click sounding */
    jim_phase phase;
    uint32_t step;
    q31 env;
    uint32_t left;           /* frames of it left */
    /* the beat in the bar */
    uint32_t beat;           /* the last beat counted (tick / 96) */
    uint8_t bar_beat;        /* its place in the bar, 0 the first */
    uint8_t counted;         /* beat holds a beat */
    /* taps */
    uint32_t now;            /* frames processed */
    uint32_t last_tap;
    uint8_t tapped;          /* last_tap holds a tap */
    uint32_t intervals[JIM_METRONOME_TAPS];
    uint8_t interval_count;
    volatile uint8_t tap_pending; /* a tap for idle() to turn into a tempo */
    jim_tick_reader reader;
} metronome_state;

static void ask(metronome_state *s, uint8_t type, int32_t value)
{
    if (s->post) {
        const jim_action a = { type, 0, 0, value };
        s->post(s, &a);
    }
}

static int running(const metronome_state *s)
{
    return s->clock && s->clock->running;
}

static void set_bpm(metronome_state *s, int32_t bpm_x100)
{
    s->bpm_x100 = (uint16_t)(bpm_x100 < (int32_t)BPM_MIN ? BPM_MIN : bpm_x100 > (int32_t)BPM_MAX ? BPM_MAX : (uint32_t)bpm_x100);
    ask(s, JIM_ACTION_SET_TEMPO, s->bpm_x100); /* the OP-1's rule: the tape's speed back to 0, a new grid */
}

static uint32_t choice(q15 value, uint32_t n)
{
    /* The host sends floor(i * Q15_MAX / (n - 1)) for the i-th of n: times n - 1 that is i * 2^15 less under 2^15, so
     * rounding by 2^15 gives i back (n < 128), with a multiply and a shift, no division (the audio path calls this). */
    const uint32_t v = value < 0 ? 0u : (uint32_t)value;
    const uint32_t i = (v * (n - 1u) + 16384u) >> 15;
    return i < n ? i : n - 1u;
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    metronome_state *s = state;
    s->shared = config ? config->state : NULL;
    s->post = config ? config->post : NULL;
    s->clock = s->shared ? &s->shared->transport.clock : NULL;
    s->bpm_x100 = s->shared ? s->shared->transport.tempo_x100 : 12000;
    s->beats_per_bar = s->shared ? s->shared->transport.clock.beats_per_bar : 4;
    s->level = 16384;
    s->pitch = 84; /* C6 */
    s->increment = jim_note_to_increment(84);
    s->accent_increment = jim_note_to_increment(96);
}

/* A tap (the tempo key on its page): the interval since the last goes in; idle() works out the tempo (a division:
 * the main loop's). */
static void tap(metronome_state *s)
{
    if (s->tapped && s->now - s->last_tap <= JIM_METRONOME_TAP_GAP) {
        if (s->now != s->last_tap) {
            for (uint32_t i = JIM_METRONOME_TAPS - 1u; i > 0; i--) {
                s->intervals[i] = s->intervals[i - 1u];
            }
            s->intervals[0] = s->now - s->last_tap;
            if (s->interval_count < JIM_METRONOME_TAPS) {
                s->interval_count++;
            }
            s->tap_pending = 1;
        }
    } else {
        s->interval_count = 0; /* the first tap, or after a pause: start again */
    }
    s->last_tap = s->now;
    s->tapped = 1;
}

/* The tapped tempo: 264,600,000 x count / the intervals' sum, to a whole BPM. Main loop. */
static JIM_COLD void idle(void *state)
{
    metronome_state *s = state;
    if (!s->tap_pending) {
        return;
    }
    s->tap_pending = 0;
    const uint32_t count = s->interval_count;
    uint32_t sum = 0;
    for (uint32_t i = 0; i < count; i++) {
        sum += s->intervals[i];
    }
    if (!count || !sum) {
        return;
    }
    const uint32_t frames_x4 = (sum * 4u + count / 2u) / count; /* a beat, x4: sum < 2^19 */
    const uint32_t bpm = (FRAMES_X100_A_MINUTE / 25u + frames_x4 / 2u) / frames_x4;
    set_bpm(s, (int32_t)(bpm * 100u));
}

static void handle_event(void *state, const jim_event *e)
{
    metronome_state *s = state;
    switch (e->type) {
    case JIM_EVENT_TURN:
        if (e->param == JIM_METRONOME_PARAM_TEMPO) {
            set_bpm(s, (int32_t)s->bpm_x100 + 100 * (int32_t)e->value);
        } else if (e->param == JIM_METRONOME_PARAM_FINE) {
            set_bpm(s, (int32_t)s->bpm_x100 + 10 * (int32_t)e->value);
        }
        break;
    case JIM_EVENT_PARAM:
        if (e->param == JIM_METRONOME_PARAM_METER) {
            s->beats_per_bar = (uint8_t)(2u + choice(e->value, METERS));
            s->counted = 0; /* count the bar again from the ticks */
            ask(s, JIM_ACTION_SET_METER, s->beats_per_bar);
        } else if (e->param == JIM_METRONOME_PARAM_LEVEL) {
            s->level = e->value;
        } else if (e->param == JIM_METRONOME_PARAM_CLICK) {
            const uint32_t i = choice(e->value, 37u); /* off, then C4 to C7 by semitones */
            s->pitch = i ? (uint8_t)(59u + i) : 0u;
            if (s->pitch) {
                s->increment = jim_note_to_increment(s->pitch);
                s->accent_increment = jim_note_to_increment((uint8_t)(s->pitch + 12u));
            }
        }
        break;
    case JIM_EVENT_KEY:
        if (!e->velocity) {
            break;
        }
        if (e->param == JIM_MKEY_MODE) {
            tap(s);
        }
        break;
    default:
        break;
    }
}

/* floor(x / b) for b in 2..7 and x < 2^26 (a beat count: ticks / 96), by a multiply: ceil(2^32 / b). */
static const uint32_t over[8] = { 0, 0, 0x80000000u, 0x55555556u, 0x40000000u, 0x33333334u, 0x2AAAAAABu, 0x24924925u };

/* A beat at `tick` (a multiple of 96): its place in the bar, counted on from the last, or worked out afresh when the
 * count was lost. No division: the audio path. */
static uint8_t bar_place(metronome_state *s, uint32_t tick)
{
    const uint32_t beat = jim_tick_mul_hi(tick, 0xAAAAAAABu) >> 6; /* tick / 96: / 3 by its magic number, / 32 */
    if (s->counted && beat == s->beat + 1u) {
        s->bar_beat = (uint8_t)(s->bar_beat + 1u < s->beats_per_bar ? s->bar_beat + 1u : 0u);
    } else {
        s->bar_beat = (uint8_t)(beat - jim_tick_mul_hi(beat, over[s->beats_per_bar]) * s->beats_per_bar);
    }
    s->beat = beat;
    s->counted = 1;
    return s->bar_beat;
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    (void)in_left, (void)in_right;
    metronome_state *s = state;
    uint32_t ticks[4], at[4];
    const jim_clock *c = s->clock;
    if (s->shared) { /* what the state says now: the tempo asked for (by anyone) and the meter */
        s->bpm_x100 = s->shared->transport.tempo_x100;
        if (s->shared->transport.clock.beats_per_bar != s->beats_per_bar) {
            s->beats_per_bar = s->shared->transport.clock.beats_per_bar;
            s->counted = 0;
        }
    }
    if (!running(s)) {
        s->left = 0; /* stopped: the click with it */
    }
    const uint32_t k = c ? jim_tick_read(&s->reader, c->tick, c->tick_fraction, c->frames_per_tick_q16, frames, ticks,
                                         at, 4)
                         : jim_tick_read_own(&s->reader, frames, ticks, at, 4);
    uint32_t start[4], n = 0;
    uint8_t accent[4];
    for (uint32_t t = 0; t < k; t++) {
        if (ticks[t] == (jim_tick_mul_hi(ticks[t], 0xAAAAAAABu) >> 6) * JIM_PPQN) { /* a beat: tick % 96 == 0 */
            const uint8_t place = bar_place(s, ticks[t]);
            if (running(s) && s->pitch && s->level > 0) {
                start[n] = at[t];
                accent[n++] = place == 0u;
            }
        }
    }
    uint32_t next = 0;
    for (uint32_t i = 0; i < frames; i++) {
        if (next < n && start[next] == i) { /* a click begins on its frame */
            s->phase = 0x40000000u; /* a cosine: full at once, a click */
            s->step = accent[next] ? s->accent_increment : s->increment;
            s->env = accent[next] ? q15_to_q31(s->level) : q15_to_q31(s->level) / 2;
            s->left = CLICK_FRAMES;
            next++;
        }
        q31 v = 0;
        if (s->left) {
            v = q31_mul_q31(jim_sine_at(s->phase), s->env);
            s->phase += s->step;
            s->env = q31_mul_q31(s->env, DECAY);
            s->left--;
        }
        out_left[i] = v;
        out_right[i] = v;
    }
    s->now += frames;
}

static JIM_COLD int animating(const void *state)
{
    const metronome_state *s = state;
    return running(s);
}

/* The BPM big (to a tenth), beats a second under it, the bar's beats as dots (the one now lit while it runs), the
 * click's state. */
static JIM_COLD void draw(const void *state, const struct jim_canvas *canvas)
{
    const metronome_state *s = state;
    const jim_canvas *c = canvas;
    const jim_rect a = jim_ui_safe();
    const int x0 = a.x0 + JIM_UI_MARGIN, w = a.x1 - JIM_UI_MARGIN - x0;
    const int top = a.y0 + JIM_UI_MARGIN;
    char text[24], part[12];

    /* the tempo heard: the clock's, which is this one times the tape's speed (the owner, 2026-12-04); when the tape
     * moves it, the tempo set small beside it */
    const uint32_t heard = s->clock && s->clock->bpm_x100 ? s->clock->bpm_x100 : s->bpm_x100;
    jim_decimal(text, heard / 100u);
    jim_str_append(text, sizeof text, ".");
    jim_decimal(part, (heard / 10u) % 10u);
    jim_str_append(text, sizeof text, part);
    jim_text(c, x0, top, 4, text, jim_ui_encoder_colour(JIM_ENCODER_1));
    jim_ui_note("metronome.bpm", text, x0, top, jim_text_width(4, text), 4 * JIM_GLYPH_H);
    const int lx = x0 + jim_text_width(4, text) + 6;
    jim_text(c, lx, top + 3 * JIM_GLYPH_H, 1, "bpm", JIM_UI_DIM);
    if (heard != s->bpm_x100) {
        jim_str_copy(text, sizeof text, "set ");
        jim_decimal(part, s->bpm_x100 / 100u);
        jim_str_append(text, sizeof text, part);
        jim_str_append(text, sizeof text, ".");
        jim_decimal(part, (s->bpm_x100 / 10u) % 10u);
        jim_str_append(text, sizeof text, part);
        jim_text(c, lx, top + JIM_GLYPH_H - 2, 1, text, JIM_UI_DIM);
        jim_text(c, lx, top + 2 * JIM_GLYPH_H - 1, 1, "tape speed", JIM_UI_DIM);
        jim_ui_note("metronome.set", text, lx, top, jim_text_width(1, text), JIM_GLYPH_H);
    }

    const int y = top + 4 * JIM_GLYPH_H + 10;
    jim_text(c, x0, y, 2, meter_names[s->beats_per_bar - 2u], jim_ui_encoder_colour(JIM_ENCODER_2));
    jim_ui_note("metronome.meter", meter_names[s->beats_per_bar - 2u], x0, y, 40, 2 * JIM_GLYPH_H);
    for (uint8_t b = 0; b < s->beats_per_bar; b++) {
        const int dx = x0 + 50 + b * 12;
        const int lit = running(s) && s->counted && b == s->bar_beat;
        jim_fill(c, dx, y + 2, dx + 7, y + 9, lit ? JIM_UI_ACCENT : b == 0 ? JIM_UI_TEXT : JIM_UI_LINE);
    }
    if (!s->pitch) {
        jim_str_copy(text, sizeof text, "click off");
    } else {
        jim_str_copy(text, sizeof text, running(s) ? "click on" : "click: play");
    }
    jim_text(c, x0 + w / 2 + 10, y, 1, text, jim_ui_encoder_colour(JIM_ENCODER_4));
    jim_ui_note("metronome.click", text, x0 + w / 2 + 10, y, w / 2 - 10, JIM_GLYPH_H);
    /* the click's volume (white): a bar, labelled, its percent at its end (the owner, 2026-12-04: "a little volume bar
     * for its strength of clicking"; a bare "49%" read as swing) */
    const int vx = x0 + w / 2 + 10, vy = y + JIM_GLYPH_H + 6, vw = w / 2 - 10;
    const jim_rgb565 white = jim_ui_encoder_colour(JIM_ENCODER_3);
    jim_text(c, vx, vy, 1, "volume", JIM_UI_DIM);
    jim_decimal(text, s->level * 100 / Q15_MAX);
    jim_str_append(text, sizeof text, "%");
    const int pw = jim_text_width(1, text), bx = vx, by = vy + JIM_GLYPH_H + 3, bw = vw - pw - 6;
    jim_frame(c, bx, by, bx + bw, by + 6, JIM_UI_LINE);
    jim_fill(c, bx + 1, by + 1, bx + 1 + (bw - 2) * s->level / Q15_MAX, by + 5, white);
    jim_text(c, bx + bw + 6, by, 1, text, white);
    jim_ui_note("metronome.level", text, bx, by, vw, 6);
}

static const jim_key_help key_help[] = {
    { JIM_MKEY_MODE, "tap", NULL },
    { 0, NULL, NULL },
};

const jim_module jim_engine_metronome = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_CLOCK,
    .id = "org.jimos.metronome",
    .name = "tempo",
    .state_size = sizeof(metronome_state),
    .state_align = _Alignof(metronome_state),
    .keys = JIM_MKEY_BIT(JIM_MKEY_MODE),
    .endless = (1u << JIM_METRONOME_PARAM_TEMPO) | (1u << JIM_METRONOME_PARAM_FINE),
    .params = {
        { "tempo", 0 },
        { "meter", 13106 }, /* 4/4: the 3rd of 6 */
        { "click volume", 16384 },
        { "click", 22754 }, /* C6: the 26th of 37 */
        { "fine", 0 },
    },
    .choices = { [JIM_METRONOME_PARAM_METER] = meter_names },
    .help = { "tempo key, again: tap the tempo", "40 to 300 bpm", "the click: every output, while playing" },
    .key_help = key_help,
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .draw = draw,
    .animating = animating,
    .idle = idle,
};
