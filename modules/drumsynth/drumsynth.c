/*
 * Drumsynth: a drum synth, a kit of 24 keys with eight controls each (E98).
 *
 * The control layout follows the owner's reference, Opus 2's SIM drum engine (by LizardMan, as its plugin page
 * describes it; its source is not published, and nothing of it is used): per key, blue pitch, green decay, white
 * sweep, orange noise; with shift, colour, shape, choke and drive. The sound is this module's own:
 *
 *   body    a sine at the key's pitch, starting `sweep` octaves above it and falling to it exponentially (8x faster than
 *           the decay), waveshaped towards a square by `shape`
 *   noise   white noise through a band-pass (Q 1) at `colour`
 *   voice   body and noise blended by `noise`, times one exponential decay (to -60 dB in `decay`) and the velocity,
 *           then saturated by `drive`
 *
 * T2, the dynamic envelope (jim/dsp/drum_env.h; the expression service), shapes each hit over its decay time (T60): its
 * level scales the envelope's target at each tick. A voice still ends where its decay does.
 *
 * Eight voices, one-shot (note-offs are ignored), summed through a soft knee so coinciding hits saturate smoothly.
 * Voices are mixed at quarter scale for headroom. A key played again takes its own voice back (a drum machine's
 * habit: a hi-hat roll doesn't pile up); otherwise a free voice, or the oldest. A hit in a choke group cuts the other
 * keys of that group, finished within 8 ms (a closed hi-hat stopping an open one).
 *
 * A hit takes its key's controls when it starts: turning an encoder changes the next hit. The encoders are endless
 * (JIM_EVENT_TURN): they edit the key played last, so the host keeps no values for them.
 *
 * Control rate: every 16 samples of a voice's age the pitch and the envelope step on (the envelope ramps linearly in
 * between), so the output never depends on the host's block size. Fixed point: Q31 audio, log2 pitch in Q16, exp2 by
 * a 33-point table; no 64-bit arithmetic, no floating point.
 */
#include "jim/engines/drumsynth.h"

#include <stddef.h>

#include "jim/dsp/drum_env.h"
#include "jim/dsp/osc_sine.h"
#include "jim/dsp/svf.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#define VOICES 8u
#define TICK 16u
#define TURN_STEP 683          /* a control's change per encoder detent: 48 detents end to end */
#define END_LEVEL (1 << 16)    /* a voice below this (-90 dB) has finished: 1.5 times its decay time */
#define CHOKE_FACTOR 0x40000000 /* per tick when choked: -6 dB, so -60 dB in 3.6 ms and finished within 8 ms */

#define ONE_Q28 (1 << 28)
#define LOG2_INC_A4 1661526    /* log2(440 Hz as a phase increment, 2^32 / 44100 a cycle per sample), Q16 */
#define LOG2_T60_MIN 575710    /* log2(441 samples: 10 ms), Q16 */
#define LOG2_T60_SPAN 500948   /* log2(200): to 2 s, Q16 */
#define T60_PER_STEP 31309     /* LOG2_T60_SPAN / 16: a control's v times it, >> 11, is v x LOG2_T60_SPAN >> 15 */
#define LOG2_60DB_TICK 479526  /* log2(16 samples x 9.966 octaves: -60 dB), Q16 */
#define LOG2_INC_MAX (30 << 16) /* a quarter of the sample rate */

enum { CONTROLS = 8 };

typedef struct voice {
    uint8_t active, key, group, choked;
    uint8_t has_noise, has_shape, has_drive;
    uint32_t age;           /* samples since the hit */
    jim_phase phase;
    uint32_t increment;     /* this tick's */
    int32_t pitch;          /* the resting pitch as log2(increment), Q16 */
    int32_t sweep;          /* octaves above it now, Q16 */
    q31 sweep_factor;       /* per tick */
    q31 level;              /* the envelope at the next tick, velocity included */
    q31 env, env_step;      /* now, and per sample until the next tick */
    q31 env_factor;         /* per tick */
    jim_drum_env shape_env; /* T2's envelope over the hit */
    q31 noise_mix, shape_gain, drive_gain; /* Q31, Q28, Q28 */
    jim_svf_coefs colour;
    jim_svf filter;         /* the noise filter */
    uint32_t rng;
} voice;

typedef struct drum_state {
    int16_t kit[JIM_DRUMSYNTH_KEYS][CONTROLS];
    voice voices[VOICES];
    jim_drum_env_shape shape; /* T2's dynamic envelope (the host's drum bank) */
    jim_expression_reader style; /* the channel's expression, the core's (T2): read, E283 */
    uint8_t current;        /* the key the encoders edit */
    uint32_t hits;          /* for the oldest voice, and noise seeds */
    uint32_t ages[VOICES];  /* hit order */
} drum_state;

static const char *const key_names[JIM_DRUMSYNTH_KEYS] = {
    "kick", "kick 2", "snare", "snare 2", "rim", "clap", "hat", "open hat", "low tom", "mid tom", "high tom",
    "cowbell", "clave", "shaker", "crash", "ride", "zap", "laser", "boom", "blip", "burst", "metal", "tick", "thump",
};

/* The kit's starting sounds, designed in physical terms and turned into controls by the mappings above. */
static const int16_t default_kit[JIM_DRUMSYNTH_KEYS][CONTROLS] = {
    { 2867, 23542, 20479, 1638, 23590, 3277, 0, 9830 },        /*  0 kick: 50 Hz, 450 ms, 2.5 oct, noise 0.05 */
    { 4098, 19907, 24575, 2621, 25363, 9830, 0, 16384 },       /*  1 kick 2: 60 Hz, 250 ms, 3 oct, drive 0.5 */
    { 11883, 19116, 6553, 21299, 24540, 0, 0, 6553 },          /*  2 snare: 190 Hz, 220 ms, noise 0.65 at 3.5 kHz */
    { 13173, 16321, 4096, 24575, 27864, 3277, 0, 9830 },       /*  3 snare 2: 230 Hz, 140 ms, noise 0.75 at 6 kHz */
    { 19648, 8573, 2458, 9830, 25363, 19660, 0, 9830 },        /*  4 rim: 600 Hz, 40 ms, shape 0.6 */
    { 22387, 20149, 0, 31129, 19316, 0, 0, 3277 },             /*  5 clap: noise 0.95 at 1.5 kHz, 260 ms */
    { 30517, 11081, 0, 32112, 31013, 0, 12288, 0 },            /*  6 hat: noise at 10 kHz, 60 ms, choke 1 */
    { 30517, 25321, 0, 32112, 30364, 0, 12288, 0 },            /*  7 open hat: noise at 9 kHz, 600 ms, choke 1 */
    { 6837, 24194, 8192, 3277, 21090, 0, 0, 3277 },            /*  8 low tom: 90 Hz, 500 ms, 1 oct */
    { 9320, 23115, 8192, 3277, 22465, 0, 0, 3277 },            /*  9 mid tom: 130 Hz, 420 ms */
    { 11883, 22162, 8192, 3277, 23590, 0, 0, 3277 },           /* 10 high tom: 190 Hz, 360 ms */
    { 19182, 21034, 0, 0, 23590, 26214, 0, 6553 },             /* 11 cowbell: 560 Hz, 300 ms, shape 0.8 */
    { 28423, 9953, 0, 0, 23590, 6553, 0, 0 },                  /* 12 clave: 2.2 kHz, 50 ms */
    { 32460, 13589, 0, 32767, 28814, 0, 0, 0 },                /* 13 shaker: noise at 7 kHz, 90 ms */
    { 32460, 32115, 0, 32767, 27864, 0, 20479, 3277 },         /* 14 crash: noise at 6 kHz, 1.8 s, choke 2 */
    { 31558, 30561, 0, 22937, 30364, 13107, 0, 0 },            /* 15 ride: 3.5 kHz bell, noise 0.7, 1.4 s */
    { 16910, 21034, 32767, 0, 23590, 0, 0, 0 },                /* 16 zap: 400 Hz, 4 oct sweep */
    { 24329, 18527, 24575, 3277, 23590, 16384, 0, 0 },         /* 17 laser: 1.2 kHz, 3 oct, shape 0.5 */
    { 1360, 30988, 8192, 0, 23590, 0, 0, 19660 },              /* 18 boom: 40 Hz, 1.5 s, drive 0.6 */
    { 25836, 6794, 8192, 0, 23590, 0, 0, 0 },                  /* 19 blip: 1.5 kHz, 30 ms */
    { 23098, 22814, 0, 32767, 15440, 0, 0, 0 },                /* 20 burst: noise at 800 Hz, 400 ms */
    { 21591, 25321, 1638, 9830, 26739, 29490, 0, 16384 },      /* 21 metal: 800 Hz, shape 0.9, drive 0.5 */
    { 32460, 2508, 0, 16384, 31013, 0, 0, 0 },                 /* 22 tick: 15 ms, noise 0.5 at 10 kHz */
    { 5139, 15368, 12288, 6553, 19316, 0, 0, 26214 },          /* 23 thump: 70 Hz, 120 ms, drive 0.8 */
};

/* ---- exp2 ---- */

/* 2^(k/32) x 2^30 for k = 0..32. */
static const uint32_t exp2_table[33] = {
    1073741824, 1097253708, 1121280436, 1145833280, 1170923762, 1196563654, 1222764986, 1249540052, 1276901417,
    1304861917, 1333434672, 1362633090, 1392470869, 1422962010, 1454120821, 1485961921, 1518500250, 1551751076,
    1585730000, 1620452965, 1655936265, 1692196547, 1729250827, 1767116489, 1805811301, 1845353420, 1885761398,
    1927054196, 1969251188, 2012372174, 2056437387, 2101467502, 2147483648u,
};

/* 2^(f / 65536) x 2^30 for f in [0, 65536), interpolated between the table's points (within 6e-5). */
static uint32_t exp2_fraction(uint32_t f)
{
    uint32_t i = f >> 11, r = f & 2047u;
    return exp2_table[i] + ((((exp2_table[i + 1u] - exp2_table[i]) >> 5) * r) >> 6);
}

/* 2^(x / 65536) as an integer, x in [0, 31 << 16): a phase increment from its log2. */
static uint32_t exp2_u32(int32_t x)
{
    x = x < 0 ? 0 : x > (31 << 16) - 1 ? (31 << 16) - 1 : x;
    uint32_t i = (uint32_t)x >> 16, v = exp2_fraction((uint32_t)x & 0xFFFFu);
    return i >= 30u ? v << (i - 30u) : v >> (30u - i);
}

/* 2^(-e / 65536) in Q31, e >= 0: a decay factor. */
static q31 exp2_q31_down(int32_t e)
{
    if (e <= 0) {
        return Q31_MAX;
    }
    int32_t x = -e;
    int32_t i = x >> 16; /* floor: -1 or below */
    uint32_t v = exp2_fraction((uint32_t)x & 0xFFFFu);
    int32_t shift = -(i + 1);
    return shift >= 31 ? 0 : (q31)(v >> shift);
}

/* ---- the sound ---- */

/* x times gain (1..8), saturated, then 1.5g - 0.5g^3 (q31_soft_clip, as the drive's: E94). */
JIM_INLINE q31 soft_clip(q31 x, q31 gain_q28)
{
    q31 g = q31_mul_q31(x, gain_q28);
    const q31 high = Q31_MAX >> 3, low = -high - 1;
    g = g > high ? high : g < low ? low : g;
    return q31_soft_clip((q31)((uint32_t)g << 3));
}

/* The per-tick decay factor for a decay control: -60 dB over T60 = 10 ms x 200^v, `faster` octaves quicker. */
static q31 decay_factor(int16_t v, int faster)
{
    int32_t log2_t60 = LOG2_T60_MIN + ((v * T60_PER_STEP) >> 11) - faster * 65536;
    /* octaves lost per tick = 2^(LOG2_60DB_TICK - log2_t60); the factor 2^-that */
    int32_t octaves_q16 = (int32_t)(exp2_q31_down(log2_t60 - LOG2_60DB_TICK) >> 15);
    return exp2_q31_down(octaves_q16);
}

static void hit(drum_state *s, unsigned key, uint8_t velocity)
{
    const int16_t *k = s->kit[key];
    const uint8_t group = (uint8_t)(((int32_t)k[JIM_DRUMSYNTH_CHOKE] * 4) >> 15);
    /* The key's own voice if it is sounding, else a free one, else the oldest. */
    unsigned pick = VOICES;
    for (unsigned v = 0; v < VOICES && pick == VOICES; v++) {
        if (s->voices[v].active && s->voices[v].key == key) {
            pick = v;
        }
    }
    for (unsigned v = 0; v < VOICES && pick == VOICES; v++) {
        if (!s->voices[v].active) {
            pick = v;
        }
    }
    if (pick == VOICES) {
        pick = 0;
        for (unsigned v = 1; v < VOICES; v++) {
            pick = s->ages[v] < s->ages[pick] ? v : pick;
        }
    }
    if (group != 0u) { /* the group's other keys stop */
        for (unsigned v = 0; v < VOICES; v++) {
            voice *o = &s->voices[v];
            if (v != pick && o->active && o->group == group && o->key != key) {
                o->choked = 1;
            }
        }
    }
    voice *n = &s->voices[pick];
    s->ages[pick] = ++s->hits;
    n->active = 1;
    n->choked = 0;
    n->key = (uint8_t)key;
    n->group = group;
    n->age = 0;
    n->phase = 0;
    /* pitch: MIDI note 24 + 84 v (v x 84 << 16 >> 15 is v x 168, exactly), as log2 of its phase increment */
    int32_t note_q16 = (24 << 16) + k[JIM_DRUMSYNTH_PITCH] * 168;
    n->pitch = LOG2_INC_A4 + (note_q16 - (69 << 16)) / 12;
    n->sweep = (int32_t)k[JIM_DRUMSYNTH_SWEEP] << 3; /* 4 octaves at the top, Q16 */
    n->sweep_factor = decay_factor(k[JIM_DRUMSYNTH_DECAY], 3);
    n->env = 0;
    n->level = (q31)((uint32_t)velocity << 24); /* 127: almost full scale */
    n->env_factor = decay_factor(k[JIM_DRUMSYNTH_DECAY], 0);
    /* T2 over the decay time: T60 = 10 ms x 200^v in samples, 2^log2_t60 */
    jim_drum_env_start(&n->shape_env, exp2_u32(LOG2_T60_MIN + ((k[JIM_DRUMSYNTH_DECAY] * T60_PER_STEP) >> 11)), TICK);
    n->noise_mix = q15_to_q31(k[JIM_DRUMSYNTH_NOISE]);
    n->has_noise = k[JIM_DRUMSYNTH_NOISE] > 0;
    n->shape_gain = ONE_Q28 + k[JIM_DRUMSYNTH_SHAPE] * 57344; /* 1 + 7 v */
    n->has_shape = k[JIM_DRUMSYNTH_SHAPE] > 0;
    n->drive_gain = ONE_Q28 + k[JIM_DRUMSYNTH_DRIVE] * 57344;
    n->has_drive = k[JIM_DRUMSYNTH_DRIVE] > 0;
    /* colour: the band-pass at MIDI note 36 + 92 v, damping 1 (Q 1) */
    n->colour = jim_svf_design((36 << 8) + ((k[JIM_DRUMSYNTH_COLOUR] * (92 << 8)) >> 15), ONE_Q28);
    n->filter = (jim_svf){ 0, 0 };
    n->rng = 0x9E3779B9u ^ (s->hits * 2654435761u); /* each hit its own noise, the same every run */
}

/* On a voice's tick: the pitch and the envelope step on. Returns 0 once the voice has finished. */
static int voice_tick(voice *v, const jim_drum_env_shape *shape)
{
    if (v->age != 0u) {
        v->sweep = q31_mul_q31(v->sweep, v->sweep_factor);
        v->level = q31_mul_q31(v->level, v->choked ? CHOKE_FACTOR : v->env_factor);
    }
    int32_t log2_inc = v->pitch + v->sweep;
    v->increment = exp2_u32(log2_inc > LOG2_INC_MAX ? LOG2_INC_MAX : log2_inc);
    if (v->level < END_LEVEL && v->env < END_LEVEL) {
        v->active = 0;
        return 0;
    }
    const q31 target = jim_drum_env_apply(&v->shape_env, shape, v->level); /* T2's level */
    v->env_step = (target - v->env) >> 4; /* to the level over the tick's 16 samples */
    return 1;
}

enum { HAS_NOISE = 1, HAS_SHAPE = 2, HAS_DRIVE = 4 };

/*
 * One stretch of a voice within a tick, added into the mix at quarter scale. `features` is a constant at each call
 * (render_voice's switch), so each combination is its own loop with only its work; the voice's values are copied into
 * locals, which the compiler keeps in registers (through the pointer, every write to `mix` might change them).
 */
JIM_INLINE void run_voice(voice *v, q31 *restrict mix, uint32_t run, int features)
{
    q31 env = v->env;
    jim_svf filter = v->filter;
    jim_phase phase = v->phase;
    uint32_t rng = v->rng;
    const q31 env_step = v->env_step, noise_mix = v->noise_mix, shape_gain = v->shape_gain, drive_gain = v->drive_gain;
    const jim_svf_coefs colour = v->colour;
    const uint32_t increment = v->increment;
    for (uint32_t i = 0; i < run; i++) {
        env += env_step;
        q31 x = jim_sine_at(phase);
        phase += increment;
        if (features & HAS_SHAPE) {
            x = soft_clip(x, shape_gain);
        }
        if (features & HAS_NOISE) {
            rng ^= rng << 13;
            rng ^= rng >> 17;
            rng ^= rng << 5;
            /* The band-pass: white noise in at half scale, its band out times four (a band holds a small share of
             * white noise's power) */
            q31 band = jim_svf_step(&filter, &colour, (q31)rng >> 1).band;
            q31 noise = q31_add_sat(q31_add_sat(band, band), q31_add_sat(band, band));
            x = q31_crossfade(x, noise, noise_mix);
        }
        x = q31_mul_q31(x, env);
        if (features & HAS_DRIVE) {
            x = soft_clip(x, drive_gain);
        }
        mix[i] = q31_add_sat(mix[i], x >> 2); /* quarter scale: the bus's headroom */
    }
    v->env = env;
    v->filter = filter;
    v->phase = phase;
    v->rng = rng;
}

/* One voice through `frames` samples, added into the mix. */
static void render_voice(voice *v, const jim_drum_env_shape *shape, q31 *mix, uint32_t frames)
{
    const int features = (v->has_noise ? HAS_NOISE : 0) | (v->has_shape ? HAS_SHAPE : 0) | (v->has_drive ? HAS_DRIVE : 0);
    uint32_t n = 0;
    while (n < frames) {
        if ((v->age % TICK) == 0u && !voice_tick(v, shape)) {
            return;
        }
        uint32_t run = TICK - v->age % TICK;
        run = run < frames - n ? run : frames - n;
        switch (features) {
        case 0: run_voice(v, mix + n, run, 0); break;
        case 1: run_voice(v, mix + n, run, 1); break;
        case 2: run_voice(v, mix + n, run, 2); break;
        case 3: run_voice(v, mix + n, run, 3); break;
        case 4: run_voice(v, mix + n, run, 4); break;
        case 5: run_voice(v, mix + n, run, 5); break;
        case 6: run_voice(v, mix + n, run, 6); break;
        default: run_voice(v, mix + n, run, 7); break;
        }
        v->age += run;
        n += run;
    }
}

/* ---- the module ---- */

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    drum_state *s = state;
    for (unsigned k = 0; k < JIM_DRUMSYNTH_KEYS; k++) {
        for (unsigned c = 0; c < CONTROLS; c++) {
            s->kit[k][c] = default_kit[k][c];
        }
    }
    jim_drum_env_init(&s->shape);
    jim_expression_open(&s->style, config ? config->expression : 0);
}

/* The channel's expression (T2), as the core has it now (the expression service, jim/module.h): taken
 * when its serial moved. A call of its own, so handle_event() and process() carry only the check. */
static __attribute__((noinline)) void restyle(drum_state *s)
{
    jim_drum_env_follow(&s->shape, s->style.state->setting);
}

static void handle_event(void *state, const jim_event *event)
{
    drum_state *s = state;
    if (jim_expression_changed(&s->style)) {
        restyle(s);
    }
    switch (event->type) {
    case JIM_EVENT_NOTE_ON: {
        unsigned note = event->note;
        unsigned key = note >= JIM_DRUMSYNTH_NOTE_BASE && note < JIM_DRUMSYNTH_NOTE_BASE + JIM_DRUMSYNTH_KEYS
                           ? note - JIM_DRUMSYNTH_NOTE_BASE
                           : note % JIM_DRUMSYNTH_KEYS;
        s->current = (uint8_t)key;
        hit(s, key, event->velocity ? event->velocity : 1u);
        break;
    }
    case JIM_EVENT_TURN:
    case JIM_EVENT_PARAM:
        if (event->param < CONTROLS) {
            int32_t v = event->type == JIM_EVENT_TURN
                            ? s->kit[s->current][event->param] + (int32_t)event->value * TURN_STEP
                            : event->value;
            s->kit[s->current][event->param] = (int16_t)(v < 0 ? 0 : v > Q15_MAX ? Q15_MAX : v);
        }
        break;
    default: /* note-offs: one-shot hits ring out */
        break;
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    (void)in_left; /* a synth: no input (ADR 0007) */
    (void)in_right;
    drum_state *s = state;
    if (jim_expression_changed(&s->style)) {
        restyle(s);
    }
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = 0;
    }
    unsigned sounding = 0;
    for (unsigned v = 0; v < VOICES; v++) {
        if (s->voices[v].active) {
            render_voice(&s->voices[v], &s->shape, left, frames);
            sounding++;
        }
    }
    if (sounding == 0u) {
        for (uint32_t n = 0; n < frames; n++) {
            right[n] = 0;
        }
        return;
    }
    /* The bus: the voices' sum (at quarter scale) through a soft knee at unity gain, u - 4/27 u^3 for the sum at half
     * scale u (the drive's cubic, E94): a full hit comes out 0.3 dB softer, three together reach full scale smoothly,
     * more flatten instead of clipping hard. */
    for (uint32_t n = 0; n < frames; n++) {
        /* g = 2/3 u = 4/3 the quarter-scale sum: the sum x 2/3, doubled (saturating: the knee's top, u = 1.5) */
        q31 g = q31_mul_q31(left[n], 0x55555555);
        left[n] = right[n] = q31_soft_clip(q31_add_sat(g, g));
    }
}

/* ---- presets (ADR 0009; docs/further-reading/plans/m5-presets.md) ----
 * The kit is the module's state for a sound: 24 keys x 8 controls, each a little-endian 16-bit value (key by key, in
 * control order): 384 bytes, state version 1. The voices and the key being edited are not saved. */

#define KIT_VERSION 1u
#define KIT_BYTES (JIM_DRUMSYNTH_KEYS * CONTROLS * 2u)

static JIM_COLD uint32_t save(const void *state, void *out, uint32_t max)
{
    const drum_state *s = state;
    uint8_t *o = out;
    if (max < KIT_BYTES) {
        return 0;
    }
    for (unsigned k = 0; k < JIM_DRUMSYNTH_KEYS; k++) {
        for (unsigned c = 0; c < CONTROLS; c++) {
            const uint16_t v = (uint16_t)s->kit[k][c];
            *o++ = (uint8_t)v;
            *o++ = (uint8_t)(v >> 8);
        }
    }
    return KIT_BYTES;
}

static JIM_COLD int load(void *state, const void *in, uint32_t bytes, uint16_t version)
{
    drum_state *s = state;
    const uint8_t *p = in;
    if (version != KIT_VERSION || bytes != KIT_BYTES) {
        return -1;
    }
    for (unsigned k = 0; k < JIM_DRUMSYNTH_KEYS; k++) {
        for (unsigned c = 0; c < CONTROLS; c++) {
            const int32_t v = (int16_t)(uint16_t)(p[0] | p[1] << 8);
            s->kit[k][c] = (int16_t)(v < 0 ? 0 : v > Q15_MAX ? Q15_MAX : v);
            p += 2;
        }
    }
    return 0;
}

/* The factory kits, in the standard layout (the keys' names above: kick, kick 2, snare, snare 2, rim, clap, hat, open
 * hat, toms...), so a sequence still makes sense after a kit change (as the OP-1's kits, the OP-1 guide 6.6).
 * Each is the default kit changed in physical terms. A kit's state is its table's bytes: both targets are
 * little-endian, as the saved form is. */
/* shorter decays, less sweep */
static const int16_t kit_tight[JIM_DRUMSYNTH_KEYS][CONTROLS] = {
    { 2867, 20542, 13652, 1638, 23590, 3277, 0, 9830 },
    { 4098, 16907, 16383, 2621, 25363, 9830, 0, 16384 },
    { 11883, 16116, 4368, 21299, 24540, 0, 0, 6553 },
    { 13173, 13321, 2730, 24575, 27864, 3277, 0, 9830 },
    { 19648, 5573, 1638, 9830, 25363, 19660, 0, 9830 },
    { 22387, 17149, 0, 31129, 19316, 0, 0, 3277 },
    { 30517, 8081, 0, 32112, 31013, 0, 12288, 0 },
    { 30517, 22321, 0, 32112, 30364, 0, 12288, 0 },
    { 6837, 21194, 5461, 3277, 21090, 0, 0, 3277 },
    { 9320, 20115, 5461, 3277, 22465, 0, 0, 3277 },
    { 11883, 19162, 5461, 3277, 23590, 0, 0, 3277 },
    { 19182, 18034, 0, 0, 23590, 26214, 0, 6553 },
    { 28423, 6953, 0, 0, 23590, 6553, 0, 0 },
    { 32460, 10589, 0, 32767, 28814, 0, 0, 0 },
    { 32460, 29115, 0, 32767, 27864, 0, 20479, 3277 },
    { 31558, 27561, 0, 22937, 30364, 13107, 0, 0 },
    { 16910, 18034, 21844, 0, 23590, 0, 0, 0 },
    { 24329, 15527, 16383, 3277, 23590, 16384, 0, 0 },
    { 1360, 27988, 5461, 0, 23590, 0, 0, 19660 },
    { 25836, 3794, 5461, 0, 23590, 0, 0, 0 },
    { 23098, 19814, 0, 32767, 15440, 0, 0, 0 },
    { 21591, 22321, 1092, 9830, 26739, 29490, 0, 16384 },
    { 32460, 1500, 0, 16384, 31013, 0, 0, 0 },
    { 5139, 12368, 8192, 6553, 19316, 0, 0, 26214 },
};
/* longer decays; the kicks, toms, boom and thump lower and driven */
static const int16_t kit_boomy[JIM_DRUMSYNTH_KEYS][CONTROLS] = {
    { 1667, 26042, 20479, 1638, 23590, 3277, 0, 15830 },
    { 2898, 22407, 24575, 2621, 25363, 9830, 0, 22384 },
    { 11883, 21616, 6553, 21299, 24540, 0, 0, 6553 },
    { 13173, 18821, 4096, 24575, 27864, 3277, 0, 9830 },
    { 19648, 11073, 2458, 9830, 25363, 19660, 0, 9830 },
    { 22387, 22649, 0, 31129, 19316, 0, 0, 3277 },
    { 30517, 13581, 0, 32112, 31013, 0, 12288, 0 },
    { 30517, 27821, 0, 32112, 30364, 0, 12288, 0 },
    { 5637, 26694, 8192, 3277, 21090, 0, 0, 9277 },
    { 8120, 25615, 8192, 3277, 22465, 0, 0, 9277 },
    { 10683, 24662, 8192, 3277, 23590, 0, 0, 9277 },
    { 19182, 23534, 0, 0, 23590, 26214, 0, 6553 },
    { 28423, 12453, 0, 0, 23590, 6553, 0, 0 },
    { 32460, 16089, 0, 32767, 28814, 0, 0, 0 },
    { 32460, 32767, 0, 32767, 27864, 0, 20479, 3277 },
    { 31558, 32767, 0, 22937, 30364, 13107, 0, 0 },
    { 16910, 23534, 32767, 0, 23590, 0, 0, 0 },
    { 24329, 21027, 24575, 3277, 23590, 16384, 0, 0 },
    { 160, 32767, 8192, 0, 23590, 0, 0, 25660 },
    { 25836, 9294, 8192, 0, 23590, 0, 0, 0 },
    { 23098, 25314, 0, 32767, 15440, 0, 0, 0 },
    { 21591, 27821, 1638, 9830, 26739, 29490, 0, 16384 },
    { 32460, 5008, 0, 16384, 31013, 0, 0, 0 },
    { 3939, 17868, 12288, 6553, 19316, 0, 0, 32214 },
};
/* darker noise, squarer bodies, more drive */
static const int16_t kit_lofi[JIM_DRUMSYNTH_KEYS][CONTROLS] = {
    { 2867, 23542, 20479, 1638, 19590, 8277, 0, 17830 },
    { 4098, 19907, 24575, 2621, 21363, 14830, 0, 24384 },
    { 11883, 19116, 6553, 21299, 20540, 5000, 0, 14553 },
    { 13173, 16321, 4096, 24575, 23864, 8277, 0, 17830 },
    { 19648, 8573, 2458, 9830, 21363, 24660, 0, 17830 },
    { 22387, 20149, 0, 31129, 15316, 5000, 0, 11277 },
    { 30517, 11081, 0, 32112, 27013, 5000, 12288, 8000 },
    { 30517, 25321, 0, 32112, 26364, 5000, 12288, 8000 },
    { 6837, 24194, 8192, 3277, 17090, 5000, 0, 11277 },
    { 9320, 23115, 8192, 3277, 18465, 5000, 0, 11277 },
    { 11883, 22162, 8192, 3277, 19590, 5000, 0, 11277 },
    { 19182, 21034, 0, 0, 19590, 31214, 0, 14553 },
    { 28423, 9953, 0, 0, 19590, 11553, 0, 8000 },
    { 32460, 13589, 0, 32767, 24814, 5000, 0, 8000 },
    { 32460, 32115, 0, 32767, 23864, 5000, 20479, 11277 },
    { 31558, 30561, 0, 22937, 26364, 18107, 0, 8000 },
    { 16910, 21034, 32767, 0, 19590, 5000, 0, 8000 },
    { 24329, 18527, 24575, 3277, 19590, 21384, 0, 8000 },
    { 1360, 30988, 8192, 0, 19590, 5000, 0, 27660 },
    { 25836, 6794, 8192, 0, 19590, 5000, 0, 8000 },
    { 23098, 22814, 0, 32767, 11440, 5000, 0, 8000 },
    { 21591, 25321, 1638, 9830, 22739, 32767, 0, 24384 },
    { 32460, 2508, 0, 16384, 27013, 5000, 0, 8000 },
    { 5139, 15368, 12288, 6553, 15316, 5000, 0, 32767 },
};

static const jim_module_preset kits[] = {
    { "standard", { 0 }, default_kit, KIT_BYTES },
    { "tight", { 0 }, kit_tight, KIT_BYTES },
    { "boomy", { 0 }, kit_boomy, KIT_BYTES },
    { "lo-fi", { 0 }, kit_lofi, KIT_BYTES },
};

static JIM_COLD int animating(const void *state)
{
    return jim_drumsynth_voices_sounding(state) != 0u; /* the key strip lights the sounding keys */
}

unsigned jim_drumsynth_current_key(const void *state)
{
    return ((const drum_state *)state)->current;
}

int32_t jim_drumsynth_control(const void *state, unsigned key, unsigned control)
{
    return key < JIM_DRUMSYNTH_KEYS && control < CONTROLS ? ((const drum_state *)state)->kit[key][control] : 0;
}

unsigned jim_drumsynth_voices_sounding(const void *state)
{
    const drum_state *s = state;
    unsigned n = 0;
    for (unsigned v = 0; v < VOICES; v++) {
        n += s->voices[v].active;
    }
    return n;
}

/* ---- the screen ---- */

/* A control as shown: "50 hz", "3.5 khz", "450 ms", "2.5 oct", "65%", "off". */
static JIM_COLD void control_text(char *out, int max, unsigned control, int32_t v)
{
    char n[12];
    out[0] = 0;
    switch (control) {
    case JIM_DRUMSYNTH_PITCH:
    case JIM_DRUMSYNTH_COLOUR: {
        /* Hz from the note: 440 x 2^((note - 69) / 12), through exp2 of the increment's log2 */
        int32_t note_q16 = control == JIM_DRUMSYNTH_PITCH ? (24 << 16) + v * 168 : (36 << 16) + v * 184;
        /* Hz x 16: log2(440 x 16) = 12.7814, Q16 837639 */
        uint32_t hz16 = exp2_u32(837639 + (note_q16 - (69 << 16)) / 12);
        int32_t hz = (int32_t)((hz16 + 8u) >> 4);
        if (hz < 1000) {
            jim_decimal(n, hz);
            jim_str_copy(out, max, n);
            jim_str_append(out, max, " hz");
        } else { /* "3.5 khz": tenths of a kHz */
            int32_t tenths = (hz + 50) / 100;
            jim_decimal(n, tenths / 10);
            jim_str_copy(out, max, n);
            jim_str_append(out, max, ".");
            jim_decimal(n, tenths % 10);
            jim_str_append(out, max, n);
            jim_str_append(out, max, " khz");
        }
        break;
    }
    case JIM_DRUMSYNTH_DECAY: { /* 10 ms x 200^v; ms x 16: log2(160) = 7.3219, Q16 479850 */
        uint32_t ms16 = exp2_u32(479850 + ((v * T60_PER_STEP) >> 11));
        jim_decimal(n, (int32_t)((ms16 + 8u) >> 4));
        jim_str_copy(out, max, n);
        jim_str_append(out, max, " ms");
        break;
    }
    case JIM_DRUMSYNTH_SWEEP: { /* tenths of an octave */
        int32_t tenths = (v * 40 + 16384) >> 15;
        jim_decimal(n, tenths / 10);
        jim_str_copy(out, max, n);
        jim_str_append(out, max, ".");
        jim_decimal(n, tenths % 10);
        jim_str_append(out, max, n);
        jim_str_append(out, max, " oct");
        break;
    }
    case JIM_DRUMSYNTH_CHOKE: {
        int32_t group = (v * 4) >> 15;
        if (group == 0) {
            jim_str_copy(out, max, "off");
        } else {
            jim_decimal(n, group);
            jim_str_copy(out, max, "group ");
            jim_str_append(out, max, n);
        }
        break;
    }
    default: /* noise, shape, drive: percent */
        jim_decimal(n, (v * 100 + 16383) / Q15_MAX);
        jim_str_copy(out, max, n);
        jim_str_append(out, max, "%");
        break;
    }
}

static const char *const control_names[CONTROLS] = { "pitch", "decay", "sweep", "noise",
                                                     "colour", "shape", "choke", "drive" };

/* A block's words and gauge (the core's standard page: docs/further-reading/plans/ui-kit.md, "Blocks"): the key played last's
 * control, "50 hz", "450 ms", "group 1". The controls are endless (they edit that key), so this is their value. */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const drum_state *s = state;
    if (param >= CONTROLS) {
        return -2;
    }
    const int32_t v = s->kit[s->current][param];
    control_text(text, (int)max, param, v);
    return (int)((v < 0 ? 0 : v) * 1000 / Q15_MAX);
}

/* The page's picture, over the blocks: the kit, 24 keys in two rows of 12 (the edited key yellow, the sounding keys
 * lit), and the edited key's name under it. Records "drumsynth.sounding", "drumsynth.key" and "drumsynth.<control>"
 * for all eight, the shift row's too ("drumsynth.pitch": "50 hz"). */
static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const drum_state *s = state;
    const jim_canvas *c = canvas;
    const int w = x1 - x0;
    char text[24];

    unsigned sounding = 0;
    for (unsigned v = 0; v < VOICES; v++) {
        if (s->voices[v].active) {
            sounding |= 1u << s->voices[v].key;
        }
    }
    const int key_w = w / 12, key_h = 12, top = y0 + 4;
    for (unsigned k = 0; k < JIM_DRUMSYNTH_KEYS; k++) {
        const int kx = x0 + (int)(k % 12u) * key_w, ky = top + (int)(k / 12u) * (key_h + 3);
        const jim_rgb565 colour = k == s->current ? JIM_UI_ACCENT : (sounding >> k) & 1u ? JIM_UI_TEXT : JIM_UI_LINE;
        jim_fill(c, kx + 1, ky, kx + key_w - 1, ky + key_h, colour);
    }
    jim_ui_note("drumsynth.sounding", "", x0, top, w, 2 * key_h + 3);

    /* The edited key's name, big, under the kit. */
    const int name_y = y1 - 2 * JIM_GLYPH_H - 2;
    jim_decimal(text, (int32_t)s->current + 1);
    jim_str_append(text, sizeof text, " ");
    jim_str_append(text, sizeof text, key_names[s->current]);
    jim_text(c, x0 + 1, name_y, 2, text, JIM_UI_TEXT);
    jim_ui_note("drumsynth.key", key_names[s->current], x0, name_y, jim_text_width(2, text), 2 * JIM_GLYPH_H);

    const int cell = w / 4;
    for (unsigned ctl = 0; ctl < CONTROLS; ctl++) {
        char note[16] = "drumsynth.";
        show(s, ctl, text, sizeof text);
        jim_str_append(note, sizeof note, control_names[ctl]);
        jim_ui_note(note, text, x0 + (int)(ctl % 4u) * cell, y1, cell, JIM_GLYPH_H);
    }
}

const jim_module jim_engine_drumsynth = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_DRUM,
    .id = "org.jimos.drumsynth",
    .name = "drumsynth",
    .state_size = sizeof(drum_state),
    .state_align = _Alignof(drum_state),
    .endless = 0xFFu, /* all eight: they edit the key played last, so the host keeps no values */
    .params = {
        { "pitch", 0 }, { "decay", 0 }, { "sweep", 0 }, { "noise", 0 },
        { "colour", 0 }, { "shape", 0 }, { "choke", 0 }, { "drive", 0 },
    },
    .help = { "a key plays it, knobs edit it", "choke: a hit cuts its group" }, /* notes only (ui-kit.md) */
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .animating = animating,
    .visual = visual,
    .show = show,
    .state_version = KIT_VERSION,
    .presets = kits,
    .preset_count = sizeof kits / sizeof kits[0],
    .save = save,
    .load = load,
};
