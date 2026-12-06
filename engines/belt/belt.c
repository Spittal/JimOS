/*
 * Belt: a granular synth (docs/plans/engine-series.md). A sample from the library (as the sampler takes one: the host
 * fills big memory with it, then load()) is read by grains: short windowed pieces, a new one every half a grain's
 * size, each from the position, at the note's pitch. C4 plays the sample as it is.
 *
 * Parameters (the owner, 2026-12-06): position, grain size, cutoff, resonance; with shift: shape, variation,
 * transpose, volume.
 *   position   where in the sample grains start
 *   size       a grain's length, 5 ms .. 1 s, exponential; a new grain every half of it
 *   cutoff     the low-pass after the grains, notes 24..124 (as Gears')
 *   resonance  its peak
 *   shape      the grains' window: 50 % a smooth Hann, overlapping by half (the sum is flat); below, each grain is a
 *              shorter burst with a gap after it (rhythmic, down to a tenth of its size); above, longer, overlapping
 *              more (up to twice its size), its level brought down to match
 *   variation  each new grain's start (up to 200 ms either way), length (up to half again or half less), pitch (up to a
 *              semitone either way) and level (down to silence), at random
 *   transpose  -24..+24 semitones, whole ones
 *   volume     the sample's level
 *
 * Eight voices; the shared voice (jim/dsp/voice.h, JIM_FLAG_VOICE) plays them: amp envelope, play modes, glide,
 * unison and bend. Each voice: up to GRAINS grains, summed, through its low-pass, its level, its place in the stereo
 * field. Control rate as Gears: every TICK frames on an absolute grid, so the output doesn't depend on how the host
 * splits blocks. A voice's random numbers start from its slot at each note, so a render is the same every time.
 * Prototype (the owner: rapid): no presets, no recording of its own, the standard screen.
 */
#include "jim/engines/belt.h"

#include <stdbool.h>
#include <stddef.h>

#include "jim/dsp/osc_sine.h"
#include "jim/dsp/pitch.h"
#include "jim/dsp/svf.h"
#include "jim/dsp/voice.h"

#define VOICES JIM_VOICES
#define TICK JIM_VOICE_TICK
#define TICK_SHIFT 5
#define GRAINS 4                /* a voice's grains at once: at the longest shape, a grain overlaps three others */
#define VOICE_GAIN ((q15)22938) /* 0.7 a voice, of grains summed at half scale: 0.35, as Gears */
#define CAPACITY (12u * JIM_SAMPLE_RATE) /* frames: the sampler's 12 s */
#define MIN_LENGTH 64u
#define SPREAD_FRAMES 8820 /* variation's reach in position: 200 ms */
#define SILENT_RUN 2       /* a grain shorter than this many frames isn't started */

enum { PARAM_POSITION, PARAM_SIZE, PARAM_CUTOFF, PARAM_RESONANCE, PARAM_SHAPE, PARAM_VARIATION, PARAM_TRANSPOSE,
       PARAM_VOLUME };

/* A grain's length in frames over the size knob: 5 ms .. 1 s, a doubling a little under each eighth. */
static const int32_t sizes[9] = { 220, 428, 829, 1606, 3111, 6029, 11684, 22641, 44100 };
/* 2^(k/12), Q16: a semitone's rate. */
static const uint32_t semitone[12] = { 65536, 69433, 73562, 77936, 82570, 87480, 92682, 98193, 104032, 110218,
                                       116772, 123715 };

typedef struct grain {
    uint32_t pos;    /* in the sample, frames Q12 */
    uint32_t step;   /* frames Q12 a frame */
    uint32_t phase;  /* through its window, 2^32 the whole */
    uint32_t dphase; /* a frame */
    q15 gain;
    bool on;
} grain;

typedef struct voice {
    grain grains[GRAINS];
    uint32_t until; /* frames to the next grain */
    uint32_t rng;
    jim_svf filter;
    jim_svf_coefs coefs;
    q31 level, level_step, level_target; /* the amp envelope times the velocity, ramped per sample */
    q31 gain_l, gain_r;
    q15 pan_l, pan_r;
    bool active;
} voice;

typedef struct belt_state {
    voice voices[VOICES];
    jim_voices shared;
    uint32_t tick_pos;
    const int16_t *data; /* the sample, in big memory (a guard frame after it) */
    uint32_t capacity, length;
    uint32_t root;       /* C4's oscillator increment >> 12: a note's rate is its increment over this */
    /* The settings as the grains use them. */
    q15 position;
    uint32_t size;       /* frames */
    uint32_t active_q15; /* a grain's window over this part of its size (shape below half), Q15 */
    uint32_t long_q15;   /* a grain's length over its size (shape above half), Q15: 1 .. 2 */
    q15 shape_gain;      /* 1 / long */
    q15 variation;
    uint32_t transpose;  /* rate, Q16 */
    q15 volume;
    int32_t cutoff;      /* 1/256 semitone */
    q31 damping;
} belt_state;

static uint32_t mul_q16(uint32_t a, uint32_t b) /* a x b, Q16, b < 2^17: 32-bit products */
{
    return (a >> 16) * b + (((a & 0xFFFFu) * (b >> 1)) >> 15);
}

static uint32_t random_next(uint32_t *x) /* xorshift32 */
{
    uint32_t v = *x;
    v ^= v << 13;
    v ^= v >> 17;
    v ^= v << 5;
    *x = v;
    return v;
}

static q15 random_signed(uint32_t *x) /* -Q15_MAX..Q15_MAX */
{
    return (q15)((int32_t)(random_next(x) >> 16) - 32768 + (random_next(x) >> 31));
}

static void set_param(belt_state *s, uint8_t index, q15 value)
{
    const int32_t v = value < 0 ? 0 : value;
    switch (index) {
    case PARAM_POSITION: s->position = (q15)v; break;
    case PARAM_SIZE: {
        const int32_t at = v * 8, i = at >> 15, f = at & 0x7FFF;
        s->size = (uint32_t)(i >= 8 ? sizes[8] : sizes[i] + (((sizes[i + 1] - sizes[i]) * (f >> 3)) >> 12));
        break;
    }
    case PARAM_CUTOFF: s->cutoff = (24 << 8) + ((v * 25600) >> 15); break;
    case PARAM_RESONANCE: s->damping = jim_svf_damping((q15)v); break;
    case PARAM_SHAPE:
        if (v < 16384) { /* a burst over a tenth .. all of the grain */
            s->active_q15 = 3277u + (uint32_t)((v * 29491) >> 14);
            s->long_q15 = 32768u;
        } else { /* the whole grain, up to twice as long */
            s->active_q15 = 32768u;
            s->long_q15 = 32768u + (uint32_t)((v - 16384) * 2);
        }
        s->shape_gain = (q15)(((uint32_t)32768u * 32767u) / s->long_q15);
        break;
    case PARAM_VARIATION: s->variation = (q15)v; break;
    case PARAM_TRANSPOSE: {
        int32_t semis = ((v - 16384) * 48 + (v >= 16384 ? 16384 : -16384)) / 32767; /* -24..24 */
        semis = semis < -24 ? -24 : semis > 24 ? 24 : semis;
        const int32_t octave = (semis + 48) / 12 - 4, k = semis - octave * 12;
        s->transpose = octave >= 0 ? semitone[k] << octave : semitone[k] >> -octave;
        break;
    }
    case PARAM_VOLUME: s->volume = (q15)v; break;
    default: break;
    }
}

static void place_voices(belt_state *s) /* as Gears: constant power, spread 70 %, scattered */
{
    for (uint32_t i = 0; i < VOICES; i++) {
        const int32_t position = (int32_t)((i * 5u) % VOICES) - 3;
        const int32_t angle = 32768 + (position * 45875) / 8;
        const jim_phase phase = (uint32_t)angle << 14;
        s->voices[i].pan_l = jim_sine_q15_at(phase + 0x40000000u);
        s->voices[i].pan_r = jim_sine_q15_at(phase);
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    belt_state *s = state;
    if (config && config->bulk && config->bulk_bytes >= 4096u) {
        uint32_t frames = config->bulk_bytes / 2u - 1u; /* a guard frame after */
        s->capacity = frames > CAPACITY ? CAPACITY : frames;
        s->data = config->bulk;
    }
    s->root = jim_pitch_increment(60 << 8) >> 12;
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        set_param(s, i, jim_engine_belt.params[i].initial);
    }
    place_voices(s);
    jim_voices_init(&s->shared);
}

/* A sample on its own (the library's): `bytes` of 16-bit mono in big memory. No saved state of its own. */
static JIM_COLD int load(void *state, const void *in, uint32_t bytes, uint16_t version)
{
    (void)version;
    belt_state *s = state;
    if (in) {
        return -1;
    }
    uint32_t length = bytes / 2u > s->capacity ? s->capacity : bytes / 2u;
    s->length = length < MIN_LENGTH ? 0u : length;
    if (s->data && s->length) {
        ((int16_t *)s->data)[s->length] = s->data[0]; /* the guard: grains wrap round to the start */
    }
    return 0;
}

static JIM_COLD uint32_t bulk_used(const void *state)
{
    return ((const belt_state *)state)->length * 2u;
}

/* A new grain on voice v, at its pitch now. */
static void spawn(belt_state *s, voice *v, uint32_t rate_q16)
{
    if (!s->length) {
        return;
    }
    grain *g = 0;
    for (unsigned i = 0; i < GRAINS && !g; i++) {
        g = v->grains[i].on ? 0 : &v->grains[i];
    }
    if (!g) { /* every one busy: the one furthest through */
        g = &v->grains[0];
        for (unsigned i = 1; i < GRAINS; i++) {
            g = v->grains[i].phase > g->phase ? &v->grains[i] : g;
        }
    }
    const q15 var = s->variation;
    /* Where: the position, and variation's reach either way. */
    int32_t start = (int32_t)(((s->length >> 4) * (uint32_t)s->position) >> 11);
    int32_t length = (int32_t)s->size;
    q15 gain = s->shape_gain;
    if (var) {
        start += (((random_signed(&v->rng) * var) >> 15) * SPREAD_FRAMES) >> 15;
        length += (((random_signed(&v->rng) * var) >> 15) * (length >> 1)) >> 15;
        rate_q16 = mul_q16(rate_q16, (uint32_t)(65536 + ((((random_signed(&v->rng) * var) >> 15) * 3932) >> 15)));
        gain = (q15)((gain * (32767 - (((int32_t)(random_next(&v->rng) >> 17) * var) >> 15))) >> 15);
    }
    const int32_t len = (int32_t)s->length;
    start %= len;
    start += start < 0 ? len : 0;
    /* How long its window runs: the size, shortened (a burst) or lengthened (overlapping more) by the shape. */
    uint32_t frames = ((uint32_t)length * ((s->active_q15 < 32768u ? s->active_q15 : s->long_q15) >> 1)) >> 14;
    if (frames < SILENT_RUN) {
        g->on = false;
        return;
    }
    g->pos = (uint32_t)start << 12;
    g->step = rate_q16 >> 4;
    g->phase = 0;
    g->dphase = 0xFFFFFFFFu / frames;
    g->gain = gain;
    g->on = true;
}

static void voice_control(belt_state *s, voice *v, uint32_t frames)
{
    const unsigned slot = (unsigned)(v - s->voices);
    jim_voice *shared = &s->shared.voice[slot];
    const q31 amp = jim_voice_tick(&s->shared, slot);
    shared->moved = 0;
    v->coefs = jim_svf_design(s->cutoff, s->damping);
    v->level_target = q31_mul_q15(q31_mul_q15(amp, shared->velocity), s->volume);
    q15 pan_l = v->pan_l, pan_r = v->pan_r;
    if (s->shared.mode != JIM_VOICE_POLY) {
        const jim_phase phase = (uint32_t)(shared->pan + 32768) << 14;
        pan_l = jim_sine_q15_at(phase + 0x40000000u);
        pan_r = jim_sine_q15_at(phase);
    }
    v->gain_l = q31_mul_q15((q31)pan_l << 16, VOICE_GAIN);
    v->gain_r = q31_mul_q15((q31)pan_r << 16, VOICE_GAIN);
    v->level_step = frames == TICK ? (v->level_target - v->level) >> TICK_SHIFT
                                   : (v->level_target - v->level) / (int32_t)frames;
}

static void control_tick(belt_state *s)
{
    jim_voices_tick(&s->shared);
    for (size_t i = 0; i < VOICES; i++) {
        voice *v = &s->voices[i];
        if (!v->active) {
            continue;
        }
        v->level = v->level_target;
        if (!s->shared.voice[i].active && v->level == 0) {
            v->active = false;
            continue;
        }
        voice_control(s, v, TICK);
    }
}

static void start(belt_state *s, unsigned slot)
{
    voice *v = &s->voices[slot];
    for (unsigned i = 0; i < GRAINS; i++) {
        v->grains[i].on = false;
    }
    v->until = 0;
    v->rng = 0x9E3779B9u * (slot + 1u);
    v->filter = (jim_svf){ 0, 0 };
    v->level = 0;
    v->active = true;
}

static void follow(belt_state *s, uint32_t mask)
{
    for (unsigned i = 0; mask; i++, mask >>= 1) {
        if (!(mask & 1u)) {
            continue;
        }
        const uint32_t news = jim_voice_take(&s->shared, i);
        if (news & JIM_VOICE_STARTED) {
            start(s, i);
            voice_control(s, &s->voices[i], TICK - s->tick_pos);
        }
    }
}

static void handle_event(void *state, const jim_event *event)
{
    belt_state *s = state;
    switch (event->type) {
    case JIM_EVENT_NOTE_ON: follow(s, jim_voices_note_on(&s->shared, event->note, event->velocity)); break;
    case JIM_EVENT_NOTE_OFF: follow(s, jim_voices_note_off(&s->shared, event->note)); break;
    case JIM_EVENT_PARAM: set_param(s, event->param, event->value); break;
    case JIM_EVENT_VOICE: follow(s, jim_voices_set(&s->shared, event->param, event->value)); break;
    case JIM_EVENT_BEND: jim_voices_bend(&s->shared, event->value); break;
    case JIM_EVENT_STOP: follow(s, jim_voices_stop(&s->shared)); break;
    default: break;
    }
}

/* One voice's grains for `frames` frames: summed, filtered, its level, into the stereo mix. */
static void render_voice(belt_state *s, voice *v, q31 *restrict left, q31 *restrict right, uint32_t frames)
{
    q31 buffer[TICK];
    const int16_t *data = s->data;
    const uint32_t end = s->length << 12;
    const uint32_t rate = mul_q16((s->shared.voice[v - s->voices].increment / s->root) << 4, s->transpose);
    for (uint32_t i = 0; i < frames; i++) {
        buffer[i] = 0;
    }
    uint32_t done = 0;
    while (done < frames) {
        if (v->until == 0) {
            spawn(s, v, rate);
            v->until = s->size >> 1;
            v->until += !v->until;
        }
        uint32_t run = frames - done < v->until ? frames - done : v->until;
        for (unsigned k = 0; k < GRAINS; k++) {
            grain *g = &v->grains[k];
            if (!g->on) {
                continue;
            }
            uint32_t pos = g->pos, phase = g->phase;
            const uint32_t step = g->step, dphase = g->dphase;
            const q15 gain = g->gain;
            uint32_t n = 0;
            for (; n < run; n++) {
                const uint32_t i = pos >> 12;
                const int32_t a = data[i], b = data[i + 1];
                const int32_t x = a + (((b - a) * (int32_t)(pos & 0xFFFu)) >> 12);
                const int32_t w = jim_sine_table[(phase >> 1) >> JIM_SINE_INDEX_SHIFT]; /* sin(pi t) */
                const int32_t window = (w * w) >> 15;                                 /* sin^2: Hann */
                buffer[done + n] += ((x * ((window * gain) >> 15)) >> 15) << 15; /* half scale: grains overlap */
                pos += step;
                pos -= pos >= end ? end : 0u;
                const uint32_t next = phase + dphase;
                if (next < phase) { /* its window is over */
                    g->on = false;
                    n++;
                    break;
                }
                phase = next;
            }
            g->pos = pos;
            g->phase = phase;
        }
        done += run;
        v->until -= run;
    }
    q31 level = v->level;
    const q31 lstep = v->level_step, gl = v->gain_l, gr = v->gain_r;
    jim_svf filter = v->filter;
    for (uint32_t i = 0; i < frames; i++, level += lstep) {
        const q31 y = q31_mul_q31(jim_svf_lowpass(&filter, &v->coefs, buffer[i]), level);
        left[i] = q31_add_sat(left[i], q31_mul_q31(y, gl));
        right[i] = q31_add_sat(right[i], q31_mul_q31(y, gr));
    }
    v->filter = filter;
    v->level = level;
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    (void)in_left;
    (void)in_right;
    belt_state *s = state;
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = 0;
        right[n] = 0;
    }
    uint32_t done = 0;
    while (done < frames) {
        uint32_t span = TICK - s->tick_pos;
        span = span > frames - done ? frames - done : span;
        for (size_t i = 0; i < VOICES; i++) {
            if (s->voices[i].active && s->length) {
                render_voice(s, &s->voices[i], left + done, right + done, span);
            }
        }
        done += span;
        s->tick_pos += span;
        if (s->tick_pos == TICK) {
            s->tick_pos = 0;
            control_tick(s);
        }
    }
}

static const char *const notes[JIM_HELP_LINES] = {
    "a sample from the library",
    "c4 plays it as recorded",
};

const jim_module jim_engine_belt = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = "org.jimos.belt",
    .name = "belt",
    .state_size = sizeof(belt_state),
    .state_align = _Alignof(belt_state),
    .bulk_size = (CAPACITY + 1u) * 2u,
    .flags = JIM_FLAG_VOICE,
    .params = {
        { "position", 0 },
        { "size", 16384 },
        { "cutoff", 32767 },
        { "resonance", 0 },
        { "shape", 16384 },
        { "variation", 0 },
        { "transpose", 16384 },
        { "volume", 26214 },
    },
    .help = { notes[0], notes[1] },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .load = load,
    .bulk_used = bulk_used,
};
