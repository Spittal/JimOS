/*
 * take: the core's test instrument that takes a sample (modules.h). Big memory for 16-bit mono frames; the core fills
 * it from the library and calls load(state, NULL, bytes, 0), as it does for any instrument with bulk_used (a sample
 * handed over by an input, a setup restored, the simulator's `instrument`). A note plays what it holds from the start,
 * at blue's level. Its page says how long the sample is.
 */
#include "modules.h"

#include "jim/gfx.h"
#include "jim/ui.h"

#ifndef TEST_ID
#define TEST_ID "test.take"
#define TEST_NAME "take"
#endif

#define BULK (2560u * 1024u) /* 29 s: a sample read over many passes fits */

typedef struct take_state {
    const int16_t *data;
    uint32_t capacity, frames; /* frames the memory holds; frames of the sample in it */
    uint32_t at;               /* the next frame to play; at the end: silent */
    q15 level;
} take_state;

static void init(void *state, const jim_module_config *config)
{
    take_state *s = state;
    s->data = config ? config->bulk : 0;
    s->capacity = s->data ? config->bulk_bytes / 2u : 0u;
    s->level = jim_test_take.params[0].initial;
}

static JIM_COLD int load(void *state, const void *in, uint32_t bytes, uint16_t version)
{
    take_state *s = state;
    (void)version;
    if (in) {
        return -1; /* it saves nothing */
    }
    s->frames = bytes / 2u > s->capacity ? s->capacity : bytes / 2u;
    s->at = s->frames;
    return 0;
}

static JIM_COLD uint32_t bulk_used(const void *state)
{
    return ((const take_state *)state)->frames * 2u;
}

static void handle_event(void *state, const jim_event *e)
{
    take_state *s = state;
    if (e->type == JIM_EVENT_NOTE_ON) {
        s->at = 0;
    } else if (e->type == JIM_EVENT_STOP) {
        s->at = s->frames;
    } else if (e->type == JIM_EVENT_PARAM && e->param == 0) {
        s->level = e->value < 0 ? 0 : e->value;
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    (void)in_left, (void)in_right;
    take_state *s = state;
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = right[n] = s->at < s->frames ? q31_mul_q15((q31)s->data[s->at++] * 32768, s->level) : 0;
    }
}

static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const take_state *s = state;
    const uint32_t hundredths = (s->frames * 100u + 22050u) / 44100u;
    char text[24], n[12];
    (void)x1, (void)y1;
    jim_decimal(text, (int32_t)(hundredths / 100u));
    jim_decimal(n, (int32_t)(hundredths % 100u));
    jim_str_append(text, sizeof text, hundredths % 100u < 10u ? ".0" : ".");
    jim_str_append(text, sizeof text, n);
    jim_str_append(text, sizeof text, " s");
    if (!s->frames) {
        jim_str_copy(text, sizeof text, "no sample");
    }
    jim_text(canvas, x0 + 4, y0 + 4, 1, text, s->frames ? JIM_UI_TEXT : JIM_UI_DIM);
    jim_ui_note("take.length", text, x0 + 4, y0 + 4, jim_text_width(1, text), JIM_GLYPH_H);
}

const jim_module jim_test_take = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(take_state),
    .state_align = _Alignof(take_state),
    .bulk_size = BULK,
    .params = { { "level", Q15_MAX } },
    .help = { "the core's test instrument that takes a sample" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .visual = visual,
    .load = load,
    .bulk_used = bulk_used,
};
