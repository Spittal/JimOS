/*
 * Bricks: an FM synth (phase modulation). Four sine operators, put together in one of six stackings; an operator
 * resting on another modulates it, operators side by side are heard together (the picture: a hand building towers of
 * toy bricks, screen.c).
 *
 *   stack      4 on 3 on 2 on 1: one carrier, a tower of modulators (bright, brassy, metallic)
 *   branch     2 and 3 side by side on 1, 4 on 3
 *   3 into 1   2, 3 and 4 side by side on 1
 *   2 + 2      2 on 1 beside 4 on 3: two carriers, each with its modulator
 *   1 into 3   4 across 1, 2 and 3: one modulator, three carriers
 *   parallel   all four side by side: four carriers, no modulation but 4's feedback
 * Operator 4 is always the top or the last brick, and feeds back into itself (the mean of its last two outputs, which
 * keeps the loop from hunting), up to a saw and then a hiss.
 *
 * Parameters: algorithm (a choice), depth (the modulation index, squared on the knob: up to two cycles of phase,
 * 4 pi radians, at a modulator's full level), ratio (2 and 3 as modulators: 0.5, then 1 to 12), feedback; with shift,
 * detune (the operators pulled apart, up to 30 cents), mod decay and mod sustain (the modulators' envelope: the
 * index falls from the full depth to the sustain, 20 ms to 4 s), top ratio (4's, harmonic or not: bells).
 * Carriers play at the note (but parallel's 2 and 3, at the ratio: an organ). The index is lower for high notes (from
 * C4 up, to a quarter four octaves on) and grows with the velocity.
 *
 * Eight voices; the shared voice (jim/dsp/voice.h; the expression service) plays them: the carriers' amp envelope, play mode,
 * glide, unison and bend are the host's voice bank (T2), the same on every engine.
 *
 * Control rate, as Gears: levels, envelopes and increments every TICK frames on an absolute grid, each operator's
 * level ramped linearly per sample to its next value, so the output doesn't depend on how the host splits blocks.
 * The audio rate runs one operator at a time over at most TICK samples (a short loop each, in registers), through two
 * buffers: a modulator writes its output where the operator under it reads its phase offset.
 */
#include "jim/engines/bricks.h"

#include <stdbool.h>
#include <stddef.h>

#include "jim/dsp/env.h"
#include "jim/dsp/osc_sine.h"
#include "jim/dsp/voice.h"
#include "jim/gfx.h"
#include "jim/ui.h"
#include "screen.h"

#define VOICES JIM_VOICES
#define TICK JIM_VOICE_TICK
#define TICK_SHIFT 5
#define OPS BRICKS_OPS
/* A voice's carriers sum to at most 1.4 in Q30 (0.7 of full scale); added up shifted 3 bits down, eight voices can't
 * overflow (unison's spread is at most 1.41 a side, four voices). The sum's gain afterwards: 0.2 a voice (as loud as
 * Gears, near enough), times 0.707 (the middle of the stereo field), times 8 (the shift undone): 1.13, applied as
 * twice OUT_GAIN. */
#define ACC_SHIFT 3
#define WORK_WORDS (3 * TICK) /* the operators' two buffers of modulation and a unison voice's own sum */
#define OUT_GAIN ((q15)18537)
/* A carrier modulated at a ratio of 1 (or any whole ratio's difference tone at 0 Hz) has a DC offset: a one-pole
 * high-pass on the output takes it out, y = x - x1 + y1 - y1 / 2^9, its corner at about 14 Hz. */
#define DC_SHIFT 9
/* An operator's output is its sine (Q15) times its level (Q15): Q30. Shifted 3 more, a modulator's full level moves
 * the phase 2^33 units: two cycles. */
#define MOD_SHIFT 3
#define FEEDBACK_TOP 26214 /* 0.8: the mean of the last two outputs times this, half a cycle a unit: 0.4 cycle */
#define DETUNE_TOP 573     /* 30 cents: 2^(30/1200) - 1 in Q15 */
#define NOT_TURNED 0xFFu
#define TURNING_TIME (JIM_SAMPLE_RATE * 4u / 5u) /* a turned value's words stay 0.8 s, in audio frames (drawing.md 7) */

enum { PARAM_ALGORITHM, PARAM_DEPTH, PARAM_RATIO, PARAM_FEEDBACK, PARAM_DETUNE, PARAM_DECAY, PARAM_SUSTAIN, PARAM_TOP };

#define RATIOS 13
#define TOPS 14
/* Q8 */
static const uint16_t ratios[RATIOS] = { 128, 256, 512, 768, 1024, 1280, 1536, 1792, 2048, 2304, 2560, 2816, 3072 };
static const uint16_t tops[TOPS] = { 128, 256, 361, 512, 640, 768, 896, 1024, 1280, 1536, 1792, 2304, 2816, 3584 };
static const char *const ratio_names[RATIOS + 1] = { "0.5", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11",
                                                      "12", 0 };
static const char *const top_names[TOPS + 1] = { "0.5", "1", "1.41", "2", "2.5", "3", "3.5", "4", "5", "6", "7", "9",
                                                  "11", "14", 0 };
static const char *const algorithm_names[BRICKS_ALGORITHMS + 1] = { "stack", "branch", "3 into 1", "2 + 2",
                                                                     "1 into 3", "parallel", 0 };

/* Each stacking: which operators are heard (bit i: operator i + 1), each modulator's share of the depth (kept so that
 * the modulators feeding one operator sum to under 1.9: their Q30 outputs add without overflow), and the carriers'
 * gain (about 1 / sqrt(n): their sum at most 1.4 of Q30). */
typedef struct algorithm {
    uint8_t carriers;
    q15 weight[OPS];
    q15 carrier_gain;
} algorithm;

static const algorithm algorithms[BRICKS_ALGORITHMS] = {
    [BRICKS_STACK] = { 0x1, { 0, 32767, 22938, 16384 }, 32767 },
    [BRICKS_BRANCH] = { 0x1, { 0, 26214, 26214, 19661 }, 32767 },
    [BRICKS_THREE] = { 0x1, { 0, 19661, 19661, 19661 }, 32767 },
    [BRICKS_PAIRS] = { 0x5, { 0, 32767, 0, 32767 }, 19661 },
    [BRICKS_FAN] = { 0x7, { 0, 0, 0, 32767 }, 14746 },
    [BRICKS_PARALLEL] = { 0xF, { 0, 0, 0, 0 }, 11469 },
};

typedef struct voice {
    /* Audio rate. */
    jim_phase phase[OPS];
    uint32_t increment[OPS];
    q31 level[OPS], step[OPS]; /* Q31, ramped per sample */
    q31 target[OPS];
    int32_t y1, y2;            /* operator 4's last two outputs (Q15): its feedback */
    q15 gain_l, gain_r;        /* unison's place in the stereo field, each side's gain over the middle's, halved */
    bool panned;               /* off the middle (unison) */
    /* Control rate. */
    jim_adsr menv;             /* the modulators' envelope */
    q15 scale;                 /* the index's scale for this note: its pitch and velocity */
    bool active;
} voice;

typedef struct bricks_state {
    voice voices[VOICES];
    jim_voices shared;
    jim_expression_reader style; /* the channel's expression, the core's (T2): read, E283 */
    uint32_t tick_pos;
    q31 dc_x[2], dc_y[2];      /* the output's high-pass: its last input and output, left and right */
    bool spread;               /* a voice off the middle sounded this block (unison): the sides differ */
    int32_t *scratch;          /* the host's audio scratch (outside the state: it may move), or null: the stack */
    jim_adsr_shape menv_shape;
    uint8_t algorithm, ratio, top;
    uint16_t op_ratio[OPS];    /* Q8, from the algorithm and the two ratios */
    q15 depth;                 /* as set */
    q15 index;                 /* depth squared */
    q15 feedback;              /* as set */
    q15 fb;                    /* times FEEDBACK_TOP */
    q15 detune;                /* as set */
    int32_t detune_k;          /* Q15 fraction of the increment */
    q15 decay, sustain;        /* as set */
    /* The screen: written by process() and handle_event(), read by draw(). */
    int32_t heard_x, amp_x, bright_x; /* the output's level, the carriers' level, the modulators' envelope: Q15,
                                       * smoothed, 8 bits more */
    uint8_t turned;            /* the parameter whose words show (NOT_TURNED: none) */
    uint8_t shown;             /* what the last frame drew: one frame more redraws it away */
    bool fresh;                /* a parameter was set since the last frame (idle() clears it) */
    uint32_t turning_left;     /* audio frames until the words go */
    jim_voices_expression expression; /* E326: the notes' own bend, pressure and timbre (per-note expression) */
} bricks_state;

static uint32_t choice_of(q15 value, uint32_t n)
{
    const int32_t v = value < 0 ? 0 : value;
    const uint32_t i = ((uint32_t)v * (n - 1u) + Q15_MAX / 2) / Q15_MAX;
    return i < n ? i : n - 1u;
}

/* 2^(x / 256) in Q8 for x 0..2047 (within 0.3 %: a quadratic for the fraction; as Gears'). */
static int32_t exp2_q8(int32_t x)
{
    const int32_t e = x >> 8, f = x & 255;
    const int32_t frac = 256 + ((f * (168 + ((f * 88) >> 8))) >> 8);
    return frac << e;
}

/* The mod decay's time constant in ticks: 20 ms * 200^v (27.6 ticks .. 5512, 20 ms .. 4 s). */
static int32_t decay_ticks(q15 v)
{
    const int32_t x = ((int32_t)v * 1956) >> 15; /* log2(200) = 7.64, Q8 */
    return (7056 * exp2_q8(x)) >> 16;            /* 27.56 ticks, Q8, times 2^x (Q8) */
}

static void set_ratios(bricks_state *s)
{
    const algorithm *a = &algorithms[s->algorithm];
    for (unsigned op = 0; op < OPS; op++) {
        const bool heard = (a->carriers >> op) & 1u;
        uint16_t r = 256;
        if (op == 3) {
            r = tops[s->top];
        } else if (op > 0 && (!heard || s->algorithm == BRICKS_PARALLEL)) {
            r = ratios[s->ratio];
        }
        s->op_ratio[op] = r;
    }
}

static void set_param(bricks_state *s, uint8_t index, q15 value)
{
    const int32_t v = value < 0 ? 0 : value;
    switch (index) {
    case PARAM_ALGORITHM:
        s->algorithm = (uint8_t)choice_of(value, BRICKS_ALGORITHMS);
        set_ratios(s);
        break;
    case PARAM_DEPTH:
        s->depth = (q15)v;
        s->index = (q15)((v * v) >> 15);
        break;
    case PARAM_RATIO:
        s->ratio = (uint8_t)choice_of(value, RATIOS);
        set_ratios(s);
        break;
    case PARAM_FEEDBACK:
        s->feedback = (q15)v;
        s->fb = (q15)((v * FEEDBACK_TOP) >> 15);
        break;
    case PARAM_DETUNE:
        s->detune = (q15)v;
        s->detune_k = (v * DETUNE_TOP) >> 15;
        break;
    case PARAM_DECAY: {
        s->decay = (q15)v;
        const q31 coef = Q31_MAX - Q31_MAX / decay_ticks((q15)v);
        s->menv_shape.decay_coef = coef;
        s->menv_shape.release_coef = coef; /* released, the index falls as it decays */
        break;
    }
    case PARAM_SUSTAIN:
        s->sustain = (q15)v;
        s->menv_shape.sustain = (q31)v << 16;
        break;
    case PARAM_TOP:
        s->top = (uint8_t)choice_of(value, TOPS);
        set_ratios(s);
        break;
    default: break;
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    bricks_state *s = state;
    s->menv_shape.attack_step = Q31_MAX; /* the index starts at its top: a strike */
    if (config && config->audio_scratch && config->audio_scratch_bytes >= WORK_WORDS * sizeof(int32_t)) {
        s->scratch = config->audio_scratch;
    }
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        set_param(s, i, jim_engine_bricks.params[i].initial);
    }
    jim_voices_init(&s->shared);
    jim_voices_expressive(&s->shared, &s->expression); /* E326 */
    jim_expression_open(&s->style, config ? config->expression : 0);
    s->turned = NOT_TURNED;
    s->shown = NOT_TURNED;
}

/* The operators' increments from the voice's (the note, with glide, bend and unison): each times its ratio (Q8, in
 * 32 bits: a ratio far above the note wraps, as it would alias anyway), then detuned, 2 up, 3 down, 4 up half. */
static void tune(const bricks_state *s, voice *v, uint32_t base)
{
    static const int8_t spread[OPS] = { 0, 2, -2, 1 };
    for (unsigned op = 0; op < OPS; op++) {
        uint32_t inc = (base >> 8) * s->op_ratio[op];
        const int32_t d = (s->detune_k * spread[op]) >> 1;
        inc += (uint32_t)((int32_t)(inc >> 15) * d);
        v->increment[op] = inc;
    }
}

static void voice_control(bricks_state *s, unsigned i, uint32_t frames)
{
    voice *v = &s->voices[i];
    jim_voice *shared = &s->shared.voice[i];
    const q31 amp = jim_voice_tick(&s->shared, i);
    const q31 menv = jim_adsr_tick(&v->menv, &s->menv_shape);
    tune(s, v, shared->increment); /* every tick: glide, bend, a new ratio or detune; four multiplies */
    shared->moved = 0;
    const algorithm *a = &algorithms[s->algorithm];
    const q31 carrier = q31_mul_q15(q31_mul_q15(amp, shared->velocity), a->carrier_gain);
    const q31 mod = q31_mul_q15(q31_mul_q15(menv, s->index), v->scale);
    for (unsigned op = 0; op < OPS; op++) {
        v->target[op] = ((a->carriers >> op) & 1u) ? carrier : q31_mul_q15(mod, a->weight[op]);
        v->step[op] = frames == TICK ? (v->target[op] - v->level[op]) >> TICK_SHIFT
                                     : (v->target[op] - v->level[op]) / (int32_t)frames;
    }
    v->panned = shared->pan != 0;
    if (v->panned) { /* cos and sin of the place, over the middle's 0.707, halved: times 0.707 */
        const jim_phase place = (uint32_t)(shared->pan + 32768) << 14;
        v->gain_l = (q15)(q15_mul_q31(jim_sine_q15_at(place + 0x40000000u), 23170) >> 16);
        v->gain_r = (q15)(q15_mul_q31(jim_sine_q15_at(place), 23170) >> 16);
    }
}

static void follow(bricks_state *s, uint32_t mask);

static void control_tick(bricks_state *s)
{
    const uint32_t started = jim_voices_tick(&s->shared);
    if (__builtin_expect(started != 0u, 0)) {
        follow(s, started); /* E349: a stolen voice's note, started after its fade */
    }
    for (unsigned i = 0; i < VOICES; i++) {
        voice *v = &s->voices[i];
        if (!v->active) {
            continue;
        }
        bool silent = true;
        for (unsigned op = 0; op < OPS; op++) {
            v->level[op] = v->target[op];
            if (((algorithms[s->algorithm].carriers >> op) & 1u) && v->level[op]) {
                silent = false;
            }
        }
        if (!s->shared.voice[i].active && silent) {
            v->active = false; /* released to silence, and the ramps have landed */
            continue;
        }
        voice_control(s, i, TICK);
    }
}

/* A new note: phases from zero (the output depends only on the events), the modulators' envelope struck. The index
 * falls for high notes: full to C4, then down to a quarter four octaves up (bright high notes only alias); and grows
 * with the velocity, from half. */
static void start(bricks_state *s, unsigned i)
{
    voice *v = &s->voices[i];
    const jim_voice *shared = &s->shared.voice[i];
    for (unsigned op = 0; op < OPS; op++) {
        v->phase[op] = 0;
        v->level[op] = 0;
    }
    v->y1 = v->y2 = 0;
    v->menv = (jim_adsr){ 0, JIM_ADSR_IDLE };
    int32_t keyed = Q15_MAX - ((int32_t)shared->note - 60) * 512; /* 1/64 a semitone */
    keyed = keyed > Q15_MAX ? Q15_MAX : keyed < 8192 ? 8192 : keyed;
    v->scale = (q15)((keyed * (16384 + (shared->velocity >> 1))) >> 15);
    v->active = true;
}

static void follow(bricks_state *s, uint32_t mask)
{
    for (unsigned i = 0; mask; i++, mask >>= 1) {
        if (!(mask & 1u)) {
            continue;
        }
        voice *v = &s->voices[i];
        const uint32_t news = jim_voice_take(&s->shared, i);
        if (news & JIM_VOICE_STARTED) {
            start(s, i);
        }
        if (news & JIM_VOICE_TRIGGERED) {
            jim_adsr_gate_on(&v->menv);
        }
        if (news & JIM_VOICE_RELEASED) {
            jim_adsr_gate_off(&v->menv);
        }
        if (news & JIM_VOICE_STARTED) {
            voice_control(s, i, TICK - s->tick_pos); /* ramp in from here to the next tick */
        }
    }
    for (unsigned i = 0; i < VOICES; i++) { /* a new pitch at the event's frame (mono, legato, unison) */
        if (s->voices[i].active && s->shared.voice[i].moved) {
            tune(s, &s->voices[i], s->shared.voice[i].increment);
            s->shared.voice[i].moved = 0;
        }
    }
}

/* The channel's expression (T2), as the core has it now (the expression service, jim/module.h): taken
 * when its serial moved. A call of its own, so handle_event() carries only the check. */
static __attribute__((noinline)) void restyle(bricks_state *s)
{
    follow(s, JIM_EXPRESSION_FOLLOW(&s->shared, s->style.state));
}

static void handle_event(void *state, const jim_event *event)
{
    bricks_state *s = state;
    if (jim_expression_changed(&s->style)) {
        restyle(s);
    }
    switch (event->type) {
    case JIM_EVENT_NOTE_ON:
        follow(s, jim_voices_note_on_id(&s->shared, event->note, event->velocity, JIM_NOTE_ID(event)));
        break;
    case JIM_EVENT_NOTE_OFF: follow(s, jim_voices_note_off_id(&s->shared, event->note, JIM_NOTE_ID(event))); break;
    case JIM_EVENT_PARAM:
        set_param(s, event->param, event->value);
        if (s->fresh && s->turned != event->param) {
            s->turned = NOT_TURNED; /* several in one frame: a sound loading, not a hand; no words */
            s->turning_left = 0;
        } else if (s->turned != NOT_TURNED || !s->fresh) {
            s->turned = event->param;
            s->turning_left = TURNING_TIME;
        }
        s->fresh = true;
        break;
    case JIM_EVENT_EXPRESSION: /* a note's own bend and pressure (E314, E326): the shared voices play both */
        jim_voices_express(&s->shared, event->velocity, event->note, event->param, event->value);
        follow(s, 0);
        break;
    case JIM_EVENT_BEND: jim_voices_bend(&s->shared, event->value); break;
    case JIM_EVENT_STOP: follow(s, jim_voices_stop(&s->shared)); break;
    default: break;
    }
}

/* One operator over a span: its sine at its phase, moved by `mod` (null: not modulated), times its ramped level (Q30),
 * shifted down `shift` bits, written to `out` or added to it. Inlined with `mod`, `add` and `shift` constant, so each
 * use is its own short loop. `mod` and `out` may be the same buffer: each sample is read before it is written. */
JIM_INLINE void op_pass(voice *v, unsigned op, const int32_t *mod, int32_t *out, int add, int shift, uint32_t frames)
{
    jim_phase p = v->phase[op];
    q31 level = v->level[op];
    const q31 step = v->step[op];
    const uint32_t inc = v->increment[op];
    for (uint32_t i = 0; i < frames; i++) {
        level += step;
        const jim_phase at = mod ? p + ((uint32_t)mod[i] << MOD_SHIFT) : p;
        /* sine times level, Q30: one 16 x 16 multiply (Q31, never saturating: the level is never negative) */
        const int32_t y = q15_mul_q31(jim_sine_q15_at(at), (q15)(level >> 16)) >> (shift + 1);
        out[i] = add ? out[i] + y : y;
        p += inc;
    }
    v->phase[op] = p;
    v->level[op] = level;
}

/* Operator 4, fed back: its phase moved by the mean of its last two outputs times the feedback (16 x 16 bits, Q30,
 * doubled: a unit is half a cycle). Otherwise as op_pass, unmodulated. */
JIM_INLINE void op_feedback(voice *v, q15 fb, int32_t *out, int add, int shift, uint32_t frames)
{
    jim_phase p = v->phase[3];
    q31 level = v->level[3];
    const q31 step = v->step[3];
    const uint32_t inc = v->increment[3];
    int32_t y1 = v->y1, y2 = v->y2;
    for (uint32_t i = 0; i < frames; i++) {
        level += step;
        const q31 back = q15_mul_q31((q15)((y1 + y2) >> 1), fb); /* Q31: a unit half a cycle */
        const q15 y = jim_sine_q15_at(p + (uint32_t)back);
        y2 = y1;
        y1 = y;
        const int32_t sample = q15_mul_q31(y, (q15)(level >> 16)) >> (shift + 1);
        out[i] = add ? out[i] + sample : sample;
        p += inc;
    }
    v->phase[3] = p;
    v->level[3] = level;
    v->y1 = y1;
    v->y2 = y2;
}

/* Operator 4 into `out`: fed back if there is feedback, else the cheaper plain loop. */
#define TOP(OUT, ADD, SHIFT)                                                                                          \
    do {                                                                                                              \
        if (s->fb) {                                                                                                  \
            op_feedback(v, s->fb, OUT, ADD, SHIFT, frames);                                                           \
        } else {                                                                                                      \
            op_pass(v, 3, 0, OUT, ADD, SHIFT, frames);                                                                \
        }                                                                                                             \
    } while (0)

/* A voice's operators, its carriers added into `acc` (Q30 >> ACC_SHIFT), through two buffers of modulation. */
static void render_ops(const bricks_state *s, voice *v, int32_t *acc, int32_t *restrict x, int32_t *restrict y,
                       uint32_t frames)
{
    switch (s->algorithm) {
    case BRICKS_STACK:
        TOP(x, 0, 0);
        op_pass(v, 2, x, x, 0, 0, frames);
        op_pass(v, 1, x, x, 0, 0, frames);
        op_pass(v, 0, x, acc, 1, ACC_SHIFT, frames);
        break;
    case BRICKS_BRANCH:
        TOP(x, 0, 0);
        op_pass(v, 2, x, y, 0, 0, frames);
        op_pass(v, 1, 0, y, 1, 0, frames);
        op_pass(v, 0, y, acc, 1, ACC_SHIFT, frames);
        break;
    case BRICKS_THREE:
        TOP(x, 0, 0);
        op_pass(v, 2, 0, x, 1, 0, frames);
        op_pass(v, 1, 0, x, 1, 0, frames);
        op_pass(v, 0, x, acc, 1, ACC_SHIFT, frames);
        break;
    case BRICKS_PAIRS:
        TOP(x, 0, 0);
        op_pass(v, 2, x, acc, 1, ACC_SHIFT, frames);
        op_pass(v, 1, 0, x, 0, 0, frames);
        op_pass(v, 0, x, acc, 1, ACC_SHIFT, frames);
        break;
    case BRICKS_FAN:
        TOP(x, 0, 0);
        op_pass(v, 2, x, acc, 1, ACC_SHIFT, frames);
        op_pass(v, 1, x, acc, 1, ACC_SHIFT, frames);
        op_pass(v, 0, x, acc, 1, ACC_SHIFT, frames);
        break;
    default: /* parallel */
        TOP(acc, 1, ACC_SHIFT);
        op_pass(v, 2, 0, acc, 1, ACC_SHIFT, frames);
        op_pass(v, 1, 0, acc, 1, ACC_SHIFT, frames);
        op_pass(v, 0, 0, acc, 1, ACC_SHIFT, frames);
        break;
    }
}
#undef TOP

/* A voice in the middle (every voice but unison's) adds straight into `mid`, the sum both sides get. Unison's spread
 * apart: each side's share over the middle's (`side` gathers the right's difference from the left). */
static __attribute__((noinline)) void render_voice(const bricks_state *s, voice *v, int32_t *restrict mid,
                                                   int32_t *restrict side, int32_t *restrict work, uint32_t frames)
{
    if (!v->panned) {
        render_ops(s, v, mid, work, work + TICK, frames);
        return;
    }
    int32_t *z = work + 2 * TICK;
    for (uint32_t i = 0; i < frames; i++) {
        z[i] = 0;
    }
    render_ops(s, v, z, work, work + TICK, frames);
    const q15 gain_l = v->gain_l, gain_r = v->gain_r;
    for (uint32_t i = 0; i < frames; i++) {
        const q31 l = q31_mul_q15(z[i], gain_l), r = q31_mul_q15(z[i], gain_r);
        mid[i] += l << 1;
        side[i] += (r - l) << 1;
    }
}

/* The screen's measures of the sound (docs/drawing.md, style 8): the output's level, the loudest voice's carrier
 * level and its modulators' envelope, each smoothed over about 0.2 s. */
static void follow_sound(bricks_state *s, const q31 *left, const q31 *right, uint32_t frames)
{
    uint32_t sum = 0;
    for (uint32_t n = 0; n < frames; n++) {
        const int32_t mono = (left[n] >> 1) + (right[n] >> 1);
        sum += (uint32_t)((mono < 0 ? -mono : mono) >> 16);
    }
    q31 amp = 0, bright = 0;
    for (unsigned i = 0; i < VOICES; i++) {
        const voice *v = &s->voices[i];
        if (v->active && s->shared.voice[i].amp.level > amp) {
            amp = s->shared.voice[i].amp.level;
            bright = v->menv.level;
        }
    }
    const int32_t level = (int32_t)(sum / frames), k = (int32_t)frames * 7; /* Q16: frames / 0.2 s of them */
    s->heard_x += ((((level << 8) - s->heard_x) >> 4) * k) >> 12;
    s->amp_x += (((((amp >> 16) << 8) - s->amp_x) >> 4) * k) >> 12;
    s->bright_x += (((((bright >> 16) << 8) - s->bright_x) >> 4) * k) >> 12;
}

/* The block, the operators' buffers in `work` (WORK_WORDS). */
static void render(bricks_state *s, q31 *left, q31 *right, uint32_t frames, int32_t *work)
{
    int32_t *mid = left, *side = right; /* the sums, Q30 >> ACC_SHIFT, before the gain */
    for (uint32_t n = 0; n < frames; n++) {
        mid[n] = 0;
        side[n] = 0;
    }
    uint32_t done = 0;
    s->spread = false;
    while (done < frames) {
        uint32_t span = TICK - s->tick_pos;
        span = span > frames - done ? frames - done : span;
        for (unsigned i = 0; i < VOICES; i++) {
            if (s->voices[i].active) {
                s->spread |= s->voices[i].panned;
                render_voice(s, &s->voices[i], mid + done, side + done, work, span);
            }
        }
        done += span;
        s->tick_pos += span;
        if (s->tick_pos == TICK) {
            s->tick_pos = 0;
            control_tick(s);
        }
    }
    /* The gain (twice OUT_GAIN, saturating), then the high-pass, each side; one side for both while the two are the
     * same: no voice off the middle (but unison, always), and the high-passes in the same state. */
    q31 lx = s->dc_x[0], ly = s->dc_y[0], rx = s->dc_x[1], ry = s->dc_y[1];
    if (!s->spread && lx == rx && ly == ry) {
        for (uint32_t n = 0; n < frames; n++) {
            q31 l = q31_mul_q15(mid[n], OUT_GAIN);
            l = q31_add_sat(l, l);
            ly = q31_add_sat(q31_sub_sat(l, lx), ly - (ly >> DC_SHIFT));
            lx = l;
            left[n] = ly;
            right[n] = ly;
        }
        rx = lx;
        ry = ly;
    } else { /* (once they have differed, the high-passes may never meet again: then always here) */
        for (uint32_t n = 0; n < frames; n++) {
            const q31 m = mid[n];
            q31 l = q31_mul_q15(m, OUT_GAIN), r = q31_mul_q15(m + side[n], OUT_GAIN);
            l = q31_add_sat(l, l);
            r = q31_add_sat(r, r);
            ly = q31_add_sat(q31_sub_sat(l, lx), ly - (ly >> DC_SHIFT));
            ry = q31_add_sat(q31_sub_sat(r, rx), ry - (ry >> DC_SHIFT));
            lx = l;
            rx = r;
            left[n] = ly;
            right[n] = ry;
        }
    }
    s->dc_x[0] = lx;
    s->dc_y[0] = ly;
    s->dc_x[1] = rx;
    s->dc_y[1] = ry;
    if (frames) {
        follow_sound(s, left, right, frames);
    }
}

/* Without the host's scratch (a test's runner), the operators' buffers on the stack: 384 bytes. */
static __attribute__((noinline)) void render_on_stack(bricks_state *s, q31 *left, q31 *right, uint32_t frames)
{
    int32_t work[WORK_WORDS];
    render(s, left, right, frames, work);
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    (void)in_left; /* a synth: no input (ADR 0007) */
    (void)in_right;
    bricks_state *s = state;
    if (jim_expression_changed(&s->style)) {
        /* the settings only (a shallow call: process()'s stack is counted): what a change leaves for the voices (a
         * play mode changed lets them all go, a unison voice moved) is theirs at the next control tick, and the news
         * is still there for the next event's follow() */
        (void)JIM_EXPRESSION_FOLLOW(&s->shared, s->style.state);
    }
    if (s->turning_left) {
        s->turning_left = s->turning_left > frames ? s->turning_left - frames : 0;
    }
    /* The operators' buffers in the host's fast scratch: on the unit the audio interrupt shares its stack with drawing
     * (docs/drawing.md, speed 8), so they don't go there. */
    if (s->scratch) {
        render(s, left, right, frames, s->scratch);
    } else {
        render_on_stack(s, left, right, frames);
    }
}

/* ---- The screen (screen.c draws it). ---- */

/* log2 of x in Q8 (the fraction linear between powers of two); 0 for x < 2 (as Gears'). */
static JIM_COLD int32_t log2_q8(uint32_t x)
{
    if (x < 2u) {
        return 0;
    }
    uint32_t e = 0;
    while (x >> (e + 1u)) {
        e++;
    }
    const uint32_t frac = e >= 8u ? (x >> (e - 8u)) & 255u : (x << (8u - e)) & 255u;
    return (int32_t)((e << 8) + frac);
}

/* The words for a value the picture doesn't show (the modulators' envelope), while it is turned. */
static JIM_COLD const char *words_of(const bricks_state *s, uint8_t *part)
{
    static char text[32];
    if (!s->turning_left) {
        return 0;
    }
    char number[12];
    if (s->turned == PARAM_DECAY) {
        const int32_t ms = (decay_ticks(s->decay) * 1000) / 1378;
        *part = BRICKS_PART_GREEN;
        jim_str_copy(text, sizeof text, "mod decay ");
        if (ms < 1000) {
            jim_decimal(number, ms);
            jim_str_append(text, sizeof text, number);
            jim_str_append(text, sizeof text, " ms");
        } else {
            jim_decimal(number, ms / 1000);
            jim_str_append(text, sizeof text, number);
            jim_str_append(text, sizeof text, ".");
            jim_decimal(number, (ms / 100) % 10);
            jim_str_append(text, sizeof text, number);
            jim_str_append(text, sizeof text, " s");
        }
        return text;
    }
    if (s->turned == PARAM_SUSTAIN) {
        *part = BRICKS_PART_WHITE;
        jim_str_copy(text, sizeof text, "mod sustain ");
        jim_decimal(number, (s->sustain * 100 + 16383) / 32767);
        jim_str_append(text, sizeof text, number);
        jim_str_append(text, sizeof text, "%");
        return text;
    }
    return 0;
}

static JIM_COLD void draw(const void *state, const struct jim_canvas *canvas)
{
    const bricks_state *s = state;
    int32_t loud = ((log2_q8((uint32_t)(s->heard_x >> 8)) - 1541) * 51) >> 8; /* -54 dB .. -24 dB: 0..256 */
    loud = loud < 0 ? 0 : loud > 256 ? 256 : loud;
    bricks_picture p = {
        .algorithm = s->algorithm,
        .carriers = algorithms[s->algorithm].carriers,
        .depth = s->depth,
        .feedback = s->feedback,
        .detune = s->detune,
        .sustain = s->sustain,
        .amp = (q15)(s->amp_x >> 8),
        .bright = (q15)(s->bright_x >> 8),
        .loud = loud,
    };
    for (unsigned op = 0; op < OPS; op++) {
        p.ratio[op] = s->op_ratio[op];
    }
    p.word = words_of(s, &p.word_part);
    bricks_draw_picture(&p, canvas);
    const jim_rect a = jim_ui_safe();
    const int w = a.x1 - a.x0, h = BRICKS_ART_ROWS - a.y0;
    jim_ui_note("bricks.algorithm", algorithm_names[s->algorithm], a.x0, a.y0, w, h);
    jim_ui_note("bricks.ratio", ratio_names[s->ratio], a.x0, a.y0, w, h);
    jim_ui_note("bricks.top", top_names[s->top], a.x0, a.y0, w, h);
    jim_ui_note("bricks.playing", loud > 0 ? "yes" : "no", a.x0, a.y0, w, h);
    jim_ui_note("bricks.words", p.word ? p.word : "none", a.x0, a.y0, w, h);
}

/* Redrawn while it sounds, while the sound dies away (the hand lifts), and while words show. */
static JIM_COLD int animating(const void *state)
{
    const bricks_state *s = state;
    for (unsigned i = 0; i < VOICES; i++) {
        if (s->voices[i].active) {
            return 1;
        }
    }
    return (s->heard_x >> 8) > 32 || (s->amp_x >> 8) > 32 || (s->bright_x >> 8) > 32 || s->turning_left ||
           s->shown != NOT_TURNED;
}

static JIM_COLD void idle(void *state)
{
    bricks_state *s = state;
    s->fresh = false;
    s->shown = s->turning_left ? s->turned : NOT_TURNED;
}

/* A choice's value on the host's grid: the i-th of n. */
#define CHOICE(i, n) ((q15)(((i) * 32767) / ((n) - 1)))

static const char *const notes[JIM_HELP_LINES] = {
    "a brick on another modulates it",
    "side by side, they are heard together",
    "the top brick feeds back on itself",
};

/* Presets: values for the eight parameters, as the host sends them. */
static const jim_module_preset presets[] = {
    { "tower", { CHOICE(0, 6), 13000, CHOICE(2, 13), 6000, 4000, 14000, 9000, CHOICE(1, 14) }, 0, 0 },
    { "e.piano", { CHOICE(3, 6), 11000, CHOICE(1, 13), 0, 3000, 12000, 3000, CHOICE(13, 14) }, 0, 0 },
    { "bell", { CHOICE(3, 6), 16000, CHOICE(4, 13), 0, 6000, 22000, 0, CHOICE(2, 14) }, 0, 0 },
    { "bass", { CHOICE(0, 6), 15000, CHOICE(1, 13), 12000, 0, 9000, 6000, CHOICE(0, 14) }, 0, 0 },
    { "organ", { CHOICE(5, 6), 0, CHOICE(2, 13), 4000, 5000, 16000, 32767, CHOICE(5, 14) }, 0, 0 },
    { "brass", { CHOICE(1, 6), 14000, CHOICE(1, 13), 9000, 5000, 18000, 20000, CHOICE(1, 14) }, 0, 0 },
};

const jim_module jim_engine_bricks = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = "org.jimos.bricks",
    .name = "bricks",
    .state_size = sizeof(bricks_state),
    .state_align = _Alignof(bricks_state),
    .params = {
        { "algorithm", CHOICE(0, 6) },
        { "depth", 13000 },
        { "ratio", CHOICE(2, 13) },
        { "feedback", 6000 },
        { "detune", 4000 },
        { "mod decay", 14000 },
        { "mod sustain", 9000 },
        { "top ratio", CHOICE(1, 14) },
    },
    .choices = { [PARAM_ALGORITHM] = algorithm_names, [PARAM_RATIO] = ratio_names, [PARAM_TOP] = top_names },
    .help = { notes[0], notes[1], notes[2] },
    .preset_count = sizeof presets / sizeof presets[0],
    .presets = presets,
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .draw = draw,
    .animating = animating,
    .idle = idle,
};
