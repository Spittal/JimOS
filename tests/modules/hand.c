/*
 * hand: the core's test input that hands a sample over (modules.h). It asks for no route, so it is an input that
 * makes its own sound (silence) and its page shows over an instrument's. An orange click hands the first file of the
 * library's folder "samples" to the instrument on screen: the samples service's entry for its id (asked from
 * background(), answered at once or, isolated, after the call), then the input service's jim_input_take. Its page
 * says what it handed over.
 */
#include "modules.h"

#include "jim/gfx.h"
#include "jim/ui.h"

#ifndef TEST_ID
#define TEST_ID "test.hand"
#define TEST_NAME "hand"
#endif

enum { RESTING, WANTED, ASKED };

typedef struct hand_state {
    const jim_input_service *input;
    const jim_samples *samples;
    jim_sample_entry entry;
    uint32_t asked_at; /* the samples service's `done` when it was asked */
    uint8_t phase, handed;
} hand_state;

static void init(void *state, const jim_module_config *config)
{
    hand_state *s = state;
    s->input = config ? config->input : 0;
    s->samples = config ? config->samples : 0;
}

static void handle_event(void *state, const jim_event *e)
{
    hand_state *s = state;
    if (e->type == JIM_EVENT_TAP && e->param == 3u && s->samples && s->phase == RESTING) {
        s->phase = WANTED;
    }
}

/* Every main-loop pass: the entry asked for once the drive is walked; answered, a file is handed over. */
static JIM_COLD void background(void *state)
{
    hand_state *s = state;
    int answer = -1;
    if (s->phase == WANTED && !(s->samples->indexing && s->samples->indexing())) {
        s->asked_at = s->samples->state ? s->samples->state->done : 0u;
        answer = s->samples->entry("samples", 0, &s->entry);
        s->phase = answer == JIM_ASKED ? ASKED : RESTING;
    } else if (s->phase == ASKED && s->samples->state->done != s->asked_at) {
        answer = s->samples->state->result;
        s->phase = RESTING;
    } else {
        return;
    }
    if (s->phase == RESTING) {
        s->handed = answer == 0 && !s->entry.folder && jim_input_take(s->input, s->entry.id) == 0;
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    (void)state, (void)in_left, (void)in_right;
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = right[n] = 0;
    }
}

static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const hand_state *s = state;
    const char *text = s->handed ? s->entry.name : "nothing handed over";
    (void)x1, (void)y1;
    jim_text(canvas, x0 + 4, y0 + 4, 1, text, s->handed ? JIM_UI_TEXT : JIM_UI_DIM);
    jim_ui_note("hand.sample", text, x0 + 4, y0 + 4, jim_text_width(1, text), JIM_GLYPH_H);
}

const jim_module jim_test_hand = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_INPUT,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(hand_state),
    .state_align = _Alignof(hand_state),
    .taps = { 0, 0, 0, "hand over" },
    .help = { "the core's test input that hands a sample over" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .visual = visual,
    .background = background,
};
