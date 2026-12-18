/*
 * The master (issue #84): the platform's input it asks for is the master (JIM_ROUTE_MASTER: at init and whenever its
 * page is shown), passed through to the input channel, and watched by a scope (jim/dsp/scope.h) on its page. The gain
 * does nothing to the master, and it is never heard through the input channel, so its page says that, and nothing more.
 */
#include "jim/engines/input_master.h"

#include "jim/dsp/scope.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#define SCOPE_FRAMES 1024u /* a column: 23 ms, so the waveform shows the last 1.5 s */

typedef struct input_master {
    jim_scope scope;
    const jim_input_service *input; /* the input service: the route */
} input_master;

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    input_master *s = state;
    jim_scope_init(&s->scope, SCOPE_FRAMES);
    s->input = config->input;
    (void)jim_input_route(s->input, JIM_ROUTE_MASTER);
}

static void handle_event(void *state, const jim_event *e)
{
    input_master *s = state;
    if (e->type == JIM_EVENT_SHOWN && e->value) {
        (void)jim_input_route(s->input, JIM_ROUTE_MASTER); /* its page shown: the input is the master */
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *out_left, q31 *out_right,
                    uint32_t frames)
{
    input_master *s = state;
    for (uint32_t i = 0; i < frames; i++) { /* in place allowed: each frame read before it is written */
        const q31 l = in_left ? in_left[i] : 0, r = in_right ? in_right[i] : 0;
        out_left[i] = l;
        out_right[i] = r;
    }
    jim_scope_feed(&s->scope, out_left, out_right, frames);
}

/* The top row: what it is, then the scope. */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const input_master *s = state;
    static const char said[] = "what the unit plays";
    jim_text(canvas, x0 + 2, y0 + 2, 1, said, JIM_UI_DIM);
    jim_ui_note("input.master", said, x0 + 2, y0 + 2, jim_text_width(1, said), JIM_GLYPH_H);
    jim_ui_scope(canvas, x0, y0 + 4 + JIM_GLYPH_H, x1, y1 - 2, s->scope.lo, s->scope.hi, JIM_SCOPE_COLUMNS,
                 s->scope.head, jim_ui_encoder_colour(JIM_ENCODER_1));
}

/* The waveform moves while it holds sound; silence (every column within a step of 0) is still. */
static JIM_COLD int animating(const void *state)
{
    const input_master *s = state;
    return jim_scope_peak(&s->scope) > 1;
}

const jim_module jim_engine_input_master = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_INPUT,
    .id = "org.jimos.input.master",
    .name = "master",
    .state_size = sizeof(input_master),
    .state_align = _Alignof(input_master),
    .help = { "what the unit plays, to sample", "never heard here: it would hear itself" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .animating = animating,
    .visual = visual,
};
