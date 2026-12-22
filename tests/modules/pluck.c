/*
 * pluck: a plucked string (modules.h), from jim/dsp's blocks alone. A burst of noise goes round a delay line one period
 * long; each time round it is dulled a little and is a little quieter. Blue the brightness, green the decay, orange the
 * level. Eight voices by the channel's expression.
 */
#include "modules.h"

#include "jim/dsp/math.h"
#include "jim/dsp/noise.h"
#include "jim/dsp/ring.h"
#include "jim/dsp/smooth.h"
#include "jim/dsp/voice.h"

#define TICK JIM_VOICE_TICK
#define LONGEST 1500u /* words a string: 29 Hz */
#define BURST (TICK + 5u)
enum { BRIGHT, DECAY, LEVEL = 3 };

typedef struct string {
    jim_ring ring;
    jim_dc dc;
    q31 low;           /* the loop's low-pass */
    uint32_t delay;    /* Q12 frames: a period, less the low-pass's */
    uint32_t noise;    /* frames of the burst still to come */
    uint32_t seed;     /* its own, so the strings' order doesn't matter */
} string;

typedef struct pluck_state {
    jim_voices voices;
    jim_expression_reader style;
    string string[JIM_VOICES];
    q31 amp[JIM_VOICES];
    q31 bright, keep, level;
    uint32_t tick_left;
} pluck_state;

static void set_param(pluck_state *s, unsigned param, q15 value)
{
    const q31 v = q15_to_q31(value < 0 ? 0 : value);
    switch (param) {
    case BRIGHT: s->bright = 0x40000000 + (v >> 1); break;             /* the low-pass: 5 kHz to open */
    case DECAY: s->keep = Q31_MAX - ((Q31_MAX - v) >> 5) - 200000; break; /* a round keeps 97 % to 99.99 % */
    case LEVEL: s->level = v; break;
    default: break;
    }
}

static void init(void *state, const jim_module_config *config)
{
    pluck_state *s = state;
    jim_voices_init(&s->voices);
    jim_expression_open(&s->style, config ? config->expression : 0);
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        jim_ring_init(&s->string[i].ring, (int32_t *)config->bulk + i * LONGEST, LONGEST);
        s->string[i].seed = i;
    }
    for (unsigned p = 0; p < 4u; p++) {
        set_param(s, p, jim_test_pluck.params[p].initial);
    }
}

static void handle_event(void *state, const jim_event *e)
{
    pluck_state *s = state;
    switch (e->type) {
    case JIM_EVENT_NOTE_ON: (void)jim_voices_note_on(&s->voices, e->note, e->velocity); break;
    case JIM_EVENT_NOTE_OFF: (void)jim_voices_note_off(&s->voices, e->note); break;
    case JIM_EVENT_BEND: jim_voices_bend(&s->voices, e->value); break;
    case JIM_EVENT_STOP: (void)jim_voices_stop(&s->voices); break;
    case JIM_EVENT_PARAM: set_param(s, e->param, e->value); break;
    default: break;
    }
}

static void tick(pluck_state *s)
{
    (void)jim_voices_tick(&s->voices);
    for (unsigned i = 0; i < JIM_VOICES; i++) {
        const jim_voice *v = &s->voices.voice[i];
        const uint32_t news = jim_voice_take(&s->voices, i);
        s->amp[i] = v->active ? q31_mul_q15(jim_voice_tick(&s->voices, i), v->velocity) : 0;
        if (v->active) {
            s->string[i].delay = jim_exp2((44 << 16) - jim_log2(v->increment)) /* 2^32 / increment, Q12 */
                                 - (uint32_t)(Q31_MAX - s->bright) / ((uint32_t)s->bright >> 12); /* (1 - a) / a */
        }
        if (news & JIM_VOICE_STARTED) {
            s->string[i].noise = s->string[i].delay >> 12;
        }
    }
}

/* n frames of one string, added; n is 2 under its delay, so all it reads is written. */
static void play(const pluck_state *s, string *t, q31 amp, q31 *out, uint32_t n)
{
    int32_t burst[BURST];
    q31 y[TICK], back[TICK];
    const uint32_t delay = t->delay, first = jim_ring_span4(&t->ring, delay, delay, burst, n, BURST);
    for (uint32_t i = 0; i < n; i++) {
        t->low = jim_lowpass(t->low, jim_ring_at4(burst, first, delay, i), s->bright);
        const q31 pluck = t->noise ? (t->noise--, (q31)jim_random(&t->seed) >> 2) : 0;
        back[i] = q31_add_sat(q31_mul_q31(t->low, s->keep), pluck);
        y[i] = back[i];
    }
    jim_ring_put(&t->ring, back, n);
    jim_dc_block(&t->dc, y, n, 9);
    for (uint32_t i = 0; i < n; i++) {
        out[i] = q31_add_sat(out[i], q31_mul_q31(q31_mul_q31(y[i], amp), s->level));
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    (void)in_left, (void)in_right;
    pluck_state *s = state;
    if (jim_expression_changed(&s->style)) {
        (void)JIM_EXPRESSION_FOLLOW(&s->voices, s->style.state);
    }
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = 0;
    }
    for (uint32_t done = 0, span; done < frames; done += span, s->tick_left -= span) {
        if (s->tick_left == 0) {
            tick(s);
            s->tick_left = TICK;
        }
        span = frames - done < s->tick_left ? frames - done : s->tick_left;
        for (unsigned i = 0; i < JIM_VOICES; i++) {
            string *t = &s->string[i];
            const uint32_t most = (t->delay >> 12) - 2u; /* a high note's period is under a tick */
            for (uint32_t at = 0, n; s->amp[i] && at < span; at += n) {
                n = span - at < most ? span - at : most;
                play(s, t, s->amp[i], left + done + at, n);
            }
        }
    }
    for (uint32_t n = 0; n < frames; n++) {
        right[n] = left[n];
    }
}

const jim_module jim_test_pluck = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = TEST_ID,
    .name = TEST_NAME,
    .state_size = sizeof(pluck_state),
    .state_align = _Alignof(pluck_state),
    .bulk_size = JIM_VOICES * LONGEST * sizeof(int32_t),
    .params = { [BRIGHT] = { "bright", 20000 }, [DECAY] = { "decay", 29000 }, [LEVEL] = { "level", 16384 } },
    .help = { "a plucked string" },
    .init = init,
    .handle_event = handle_event,
    .process = process,
};
