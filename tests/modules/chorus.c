/*
 * chorus (modules.h), from jim/dsp's blocks alone: the sound beside two copies of itself, 8 ms late, each side's delay
 * swaying a quarter turn apart. Blue the rate, green the depth, white the mix.
 */
#include "modules.h"

#include "jim/dsp/osc_sine.h"
#include "jim/dsp/ring.h"
#include "jim/dsp/smooth.h"

#define SUB 32u
#define LONGEST 1024u
#define BURST (SUB + 12u) /* and the sway's 7 frames a pass at its fastest */
#define CENTRE (353 << 12) /* 8 ms, Q12 frames */
enum { RATE, DEPTH, MIX };

typedef struct glides {
    q31 depth, mix;
} glides;

typedef struct chorus_state {
    jim_ring ring;
    jim_phase phase;
    uint32_t rate;
    glides now;
    q31 depth_to, mix_to;
} chorus_state;

static void set_param(chorus_state *s, unsigned param, q15 value)
{
    const int32_t v = value < 0 ? 0 : value;
    switch (param) {
    case RATE: s->rate = 4870u + (uint32_t)v * 15u; break; /* a frame: 0.05 to 5 Hz */
    case DEPTH: s->depth_to = v * 35; break;               /* Q12 frames: to 6.3 ms either way */
    case MIX: s->mix_to = v << 15; break;                  /* to a half */
    default: break;
    }
}

static void init(void *state, const jim_module_config *config)
{
    chorus_state *s = state;
    jim_ring_init(&s->ring, config->bulk, LONGEST);
    for (unsigned p = 0; p < 3u; p++) {
        set_param(s, p, jim_test_chorus.params[p].initial);
    }
    s->now = (glides){ s->depth_to, s->mix_to };
}

static void handle_event(void *state, const jim_event *e)
{
    if (e->type == JIM_EVENT_PARAM) {
        set_param(state, e->param, e->value);
    }
}

/* One side: n frames from the glides `now`; returns where they end. Both sides replay the same. */
static glides side(const chorus_state *s, glides now, uint32_t quarter, const q31 *in, q31 *out, uint32_t n)
{
    int32_t burst[BURST];
    uint32_t delay[SUB];
    for (uint32_t i = 0; i < n; i++) {
        now.depth = jim_glide(now.depth, s->depth_to, 10);
        delay[i] = (uint32_t)(CENTRE + q31_mul_q31(jim_sine_at(s->phase + s->rate * i + quarter), now.depth));
    }
    const uint32_t first = jim_ring_span4(&s->ring, delay[0], delay[n - 1u], burst, n, BURST);
    for (uint32_t i = 0; i < n; i++) {
        now.mix = jim_glide(now.mix, s->mix_to, 7);
        out[i] = q31_crossfade(in[i], jim_ring_at4(burst, first, delay[i], i), now.mix);
    }
    return now;
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    chorus_state *s = state;
    for (uint32_t at = 0, n; at < frames; at += n) {
        n = frames - at < SUB ? frames - at : SUB;
        q31 mono[SUB];
        for (uint32_t i = 0; i < n; i++) {
            mono[i] = (in_left[at + i] >> 1) + (in_right[at + i] >> 1);
        }
        (void)side(s, s->now, 0, in_left + at, left + at, n);
        s->now = side(s, s->now, 0x40000000u, in_right + at, right + at, n);
        s->phase += s->rate * n;
        jim_ring_put(&s->ring, mono, n);
    }
}

const jim_module jim_test_chorus = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_EFFECT,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(chorus_state),
    .state_align = _Alignof(chorus_state),
    .bulk_size = LONGEST * sizeof(int32_t),
    .listed = { 0, 0, MIX + 1u },
    .params = { [RATE] = { "rate", 6000 }, [DEPTH] = { "depth", 8000 }, [MIX] = { "mix", Q15_MAX } },
    .help = { "the sound and two copies" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
};
