/*
 * fold (modules.h), from jim/dsp's blocks alone: a wave that turns back at the top instead of clipping there, at twice
 * the rate. Blue how many times it folds, green the lean (even harmonics), white the mix, orange the level.
 */
#include "modules.h"

#include "jim/dsp/smooth.h"
#include "jim/dsp/twice.h"

#define SUB 32u
enum { FOLDS, LEAN, MIX, LEVEL };

typedef struct knobs {
    q31 folds, lean, mix, level;
} knobs;

typedef struct fold_state {
    jim_twice twice[2];
    jim_dc dc[2];
    knobs now, to;
} fold_state;

static void set_param(fold_state *s, unsigned param, q15 value)
{
    const q31 v = q15_to_q31(value < 0 ? 0 : value);
    switch (param) {
    case FOLDS: s->to.folds = 0x08000000 + (v >> 1) + (v >> 2); break; /* none at first: a quarter turn at full scale */
    case LEAN: s->to.lean = v >> 4; break;
    case MIX: s->to.mix = v; break;
    case LEVEL: s->to.level = v; break;
    default: break;
    }
}

static void init(void *state, const jim_module_config *config)
{
    (void)config;
    fold_state *s = state;
    for (unsigned p = 0; p < 4u; p++) {
        set_param(s, p, jim_test_fold.params[p].initial);
    }
    s->now = s->to;
}

static void handle_event(void *state, const jim_event *e)
{
    if (e->type == JIM_EVENT_PARAM) {
        set_param(state, e->param, e->value);
    }
}

/* One side: n frames from the knobs `now`, gliding; returns where they end. Both sides replay the same. */
static knobs side(fold_state *s, unsigned k, knobs now, const q31 *in, q31 *out, uint32_t n)
{
    q31 two[2 * SUB], dry[SUB];
    jim_twice_up(&s->twice[k], in, two, n);
    jim_twice_dry(&s->twice[k], two, dry, n);
    for (uint32_t i = 0; i < n; i++) {
        now.folds = jim_glide(now.folds, s->to.folds, 7);
        now.lean = jim_glide(now.lean, s->to.lean, 7);
        two[2 * i] = jim_fold(two[2 * i] + now.lean, now.folds);
        two[2 * i + 1] = jim_fold(two[2 * i + 1] + now.lean, now.folds);
    }
    jim_twice_down(&s->twice[k], two, out, n);
    jim_dc_block(&s->dc[k], out, n, 9);
    for (uint32_t i = 0; i < n; i++) {
        now.mix = jim_glide(now.mix, s->to.mix, 7);
        now.level = jim_glide(now.level, s->to.level, 7);
        out[i] = q31_shl_sat(q31_mul_q31(q31_crossfade(dry[i], out[i], now.mix), now.level), 1);
    }
    return now;
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    fold_state *s = state;
    for (uint32_t at = 0, n; at < frames; at += n) {
        n = frames - at < SUB ? frames - at : SUB;
        (void)side(s, 0, s->now, in_left + at, left + at, n);
        s->now = side(s, 1, s->now, in_right + at, right + at, n);
    }
}

const jim_module jim_test_fold = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_EFFECT,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(fold_state),
    .state_align = _Alignof(fold_state),
    .listed = { FOLDS + 1u, 0, MIX + 1u },
    .params = { [FOLDS] = { "folds", 12000 }, [LEAN] = { "lean", 0 }, [MIX] = { "mix", Q15_MAX }, [LEVEL] = { "level", 16384 } },
    .help = { "a wave folder" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
};
