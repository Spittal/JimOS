/*
 * tone: the core's test synth (modules.h). Eight voices by the channel's expression (jim/dsp/voice.h), each a square
 * or a saw. Blue the level, green the shape (a choice), white the octave (in words), orange a drift (endless: its
 * detents counted); shift + blue the width. A note's own bend and pressure go to the shared voices. Three factory
 * presets. Its page is the kit's blocks under a picture.
 */
#include "modules.h"

#include "jim/dsp/voice.h"
#include "jim/gfx.h"
#include "jim/path.h"
#include "jim/ui.h"

#ifndef TEST_ID
#define TEST_ID "test.tone"
#define TEST_NAME "tone"
#endif
#define TICK 32u
enum { LEVEL, SHAPE, OCTAVE, DRIFT, WIDTH };

typedef struct tone_state {
    jim_voices voices;
    jim_voices_expression expression; /* the notes' own bend and pressure (per-note expression) */
    jim_expression_reader style;
    uint32_t phase[JIM_VOICES];
    q31 amp[JIM_VOICES];
    uint32_t tick_left;
    int32_t drift;
    q15 values[5];
} tone_state;

static void init(void *state, const jim_module_config *config)
{
    tone_state *s = state;
    jim_voices_init(&s->voices);
    jim_voices_expressive(&s->voices, &s->expression);
    jim_expression_open(&s->style, config ? config->expression : 0);
    for (unsigned p = 0; p < 5u; p++) {
        s->values[p] = jim_test_tone.params[p == WIDTH ? JIM_PARAM_SHIFT : p].initial;
    }
}

static void handle_event(void *state, const jim_event *e)
{
    tone_state *s = state;
    if (jim_expression_changed(&s->style)) {
        (void)JIM_EXPRESSION_FOLLOW(&s->voices, s->style.state);
    }
    switch (e->type) {
    case JIM_EVENT_NOTE_ON: (void)jim_voices_note_on_id(&s->voices, e->note, e->velocity, JIM_NOTE_ID(e)); break;
    case JIM_EVENT_NOTE_OFF: (void)jim_voices_note_off_id(&s->voices, e->note, JIM_NOTE_ID(e)); break;
    case JIM_EVENT_BEND: jim_voices_bend(&s->voices, e->value); break;
    case JIM_EVENT_EXPRESSION: jim_voices_express(&s->voices, e->velocity, e->note, e->param, e->value); break;
    case JIM_EVENT_STOP: (void)jim_voices_stop(&s->voices); break;
    case JIM_EVENT_PARAM:
        if (e->param < 3u || e->param == JIM_PARAM_SHIFT) {
            s->values[e->param == JIM_PARAM_SHIFT ? WIDTH : e->param] = e->value < 0 ? 0 : e->value;
        }
        break;
    case JIM_EVENT_TURN: s->drift += e->param == DRIFT ? e->value : 0; break;
    default: break;
    }
}

static int octave_of(const tone_state *s)
{
    return (s->values[OCTAVE] * 2 + Q15_MAX / 2) / Q15_MAX - 1; /* -1, 0, +1 */
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    (void)in_left, (void)in_right;
    tone_state *s = state;
    if (jim_expression_changed(&s->style)) {
        (void)JIM_EXPRESSION_FOLLOW(&s->voices, s->style.state);
    }
    const int saw = s->values[SHAPE] > Q15_MAX / 2, octave = octave_of(s);
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = 0;
    }
    for (uint32_t done = 0; done < frames;) {
        if (s->tick_left == 0) {
            (void)jim_voices_tick(&s->voices);
            for (unsigned i = 0; i < JIM_VOICES; i++) {
                const jim_voice *v = &s->voices.voice[i];
                (void)jim_voice_take(&s->voices, i);
                s->amp[i] = v->active ? q31_mul_q15(q31_mul_q15(jim_voice_tick(&s->voices, i), v->velocity) >> 3,
                                                    s->values[LEVEL])
                                      : 0;
            }
            s->tick_left = TICK;
        }
        const uint32_t span = frames - done < s->tick_left ? frames - done : s->tick_left;
        for (unsigned i = 0; i < JIM_VOICES; i++) {
            if (s->amp[i] == 0) {
                continue;
            }
            const uint32_t base = s->voices.voice[i].increment + (uint32_t)(s->drift * 4096);
            const uint32_t increment = octave > 0 ? base << 1 : octave < 0 ? base >> 1 : base;
            const q31 amp = s->amp[i];
            uint32_t phase = s->phase[i];
            for (uint32_t n = 0; n < span; n++) {
                phase += increment;
                left[done + n] += saw ? q31_mul_q31((q31)(phase - 0x80000000u), amp) : (phase >> 31) ? amp : -amp;
            }
            s->phase[i] = phase;
        }
        s->tick_left -= span;
        done += span;
    }
    for (uint32_t n = 0; n < frames; n++) {
        right[n] = left[n];
    }
}

static JIM_COLD int animating(const void *state)
{
    const tone_state *s = state;
    q31 any = 0;
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        any |= s->amp[i];
    }
    return any != 0;
}

/* The picture: two cycles of the wave, as tall as the level, brighter while it sounds. */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const tone_state *s = state;
    const int saw = s->values[SHAPE] > Q15_MAX / 2, mid = (y0 + y1) / 2 * JIM_SUB;
    const int half = (y1 - y0 - 8) * JIM_SUB / 2 * s->values[LEVEL] / Q15_MAX, w = (x1 - x0 - 8) * JIM_SUB / 2;
    jim_path p;
    jim_path_begin(&p, 0, 0);
    jim_move(&p, (x0 + 4) * JIM_SUB, mid + half);
    for (int i = 0; i < 2; i++) {
        const int x = (x0 + 4) * JIM_SUB + i * w;
        if (saw) {
            jim_line_to(&p, x + w, mid - half);
        } else {
            jim_line_to(&p, x, mid - half);
            jim_line_to(&p, x + w / 2, mid - half);
            jim_line_to(&p, x + w / 2, mid + half);
        }
        jim_line_to(&p, x + w, mid + half);
    }
    jim_style st = JIM_STYLE(jim_ui_encoder_colour(JIM_ENCODER_2));
    st.alpha = animating(s) ? 256 : 128;
    jim_stroke(canvas, &p, &st);
    jim_ui_note("tone.shape", saw ? "saw" : "square", x0, y0, x1 - x0, y1 - y0);
}

static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const tone_state *s = state;
    if ((param != OCTAVE && param != DRIFT) || max < 12u) {
        return -2;
    }
    if (param == DRIFT) {
        jim_decimal(text, s->drift);
        return -1;
    }
    const int octave = octave_of(s);
    jim_str_copy(text, (int)max, octave > 0 ? "up" : octave < 0 ? "down" : "middle");
    return (octave + 1) * 500;
}

static const char *const shapes[] = { "square", "saw", 0 };
static const jim_module_preset presets[] = {
    { "soft", { 9830, 0, 16384, 0, 16384 }, 0, 0 },
    { "sharp", { 29491, Q15_MAX, 16384, 0, 16384 }, 0, 0 },
    { "low", { 22937, 0, 0, 0, 16384 }, 0, 0 },
};

const jim_module jim_test_tone = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(tone_state),
    .state_align = _Alignof(tone_state),
    .endless = 1u << DRIFT,
    .params = { [LEVEL] = { "level", 22937 }, [SHAPE] = { "shape", 0 }, [OCTAVE] = { "octave", 16384 },
                [DRIFT] = { "drift", 0 }, [JIM_PARAM_SHIFT] = { "width", 16384 } },
    .choices = { [SHAPE] = shapes },
    .help = { "the core's test synth" },
    .preset_count = 3,
    .presets = presets,
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .animating = animating,
    .visual = visual,
    .show = show,
};
