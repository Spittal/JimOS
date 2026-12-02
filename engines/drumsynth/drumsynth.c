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
    q31 noise_mix, shape_gain, drive_gain; /* Q31, Q28, Q28 */
    jim_svf_coefs colour;
    q31 ic1, ic2;           /* the noise filter */
    uint32_t rng;
} voice;

typedef struct drum_state {
    int16_t kit[JIM_DRUMSYNTH_KEYS][CONTROLS];
    voice voices[VOICES];
    uint8_t current;        /* the key the encoders edit */
    uint8_t last_voice;     /* the voice of the latest hit: drawn */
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

#define INLINE static inline __attribute__((always_inline))

/* x times gain (1..8), saturated, then 1.5g - 0.5g^3; the cube in Q15, as the drive's (E94): it only shapes. */
INLINE q31 soft_clip(q31 x, q31 gain_q28)
{
    q31 g = q31_mul_q31(x, gain_q28);
    const q31 high = Q31_MAX >> 3, low = -high - 1;
    g = g > high ? high : g < low ? low : g;
    g = (q31)((uint32_t)g << 3);
    q15 g15 = q31_to_q15(g);
    q31 cube = q15_mul_q31(q31_to_q15(q15_mul_q31(g15, g15)), g15);
    return q31_add_sat(g, (g - cube) >> 1);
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
    s->last_voice = (uint8_t)pick;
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
    n->noise_mix = q15_to_q31(k[JIM_DRUMSYNTH_NOISE]);
    n->has_noise = k[JIM_DRUMSYNTH_NOISE] > 0;
    n->shape_gain = ONE_Q28 + k[JIM_DRUMSYNTH_SHAPE] * 57344; /* 1 + 7 v */
    n->has_shape = k[JIM_DRUMSYNTH_SHAPE] > 0;
    n->drive_gain = ONE_Q28 + k[JIM_DRUMSYNTH_DRIVE] * 57344;
    n->has_drive = k[JIM_DRUMSYNTH_DRIVE] > 0;
    /* colour: the band-pass at MIDI note 36 + 92 v, damping 1 (Q 1) */
    n->colour = jim_svf_design((36 << 8) + ((k[JIM_DRUMSYNTH_COLOUR] * (92 << 8)) >> 15), ONE_Q28);
    n->ic1 = n->ic2 = 0;
    n->rng = 0x9E3779B9u ^ (s->hits * 2654435761u); /* each hit its own noise, the same every run */
}

/* On a voice's tick: the pitch and the envelope step on. Returns 0 once the voice has finished. */
static int voice_tick(voice *v)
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
    v->env_step = (v->level - v->env) >> 4; /* to the level over the tick's 16 samples */
    return 1;
}

enum { HAS_NOISE = 1, HAS_SHAPE = 2, HAS_DRIVE = 4 };

/*
 * One stretch of a voice within a tick, added into the mix at quarter scale. `features` is a constant at each call
 * (render_voice's switch), so each combination is its own loop with only its work; the voice's values are copied into
 * locals, which the compiler keeps in registers (through the pointer, every write to `mix` might change them).
 */
INLINE void run_voice(voice *v, q31 *restrict mix, uint32_t run, int features)
{
    q31 env = v->env, ic1 = v->ic1, ic2 = v->ic2;
    jim_phase phase = v->phase;
    uint32_t rng = v->rng;
    const q31 env_step = v->env_step, noise_mix = v->noise_mix, shape_gain = v->shape_gain, drive_gain = v->drive_gain;
    const q31 a1 = v->colour.a1, a2 = v->colour.a2, a3 = v->colour.a3;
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
            /* svf.h's step, keeping the band-pass: white noise in at half scale, its band out times four (a band
             * holds a small share of white noise's power) */
            q31 v3 = q31_sub_sat((q31)rng >> 1, ic2);
            q31 v1 = q31_add_sat(q31_mul_q31(a1, ic1), q31_mul_q31(a2, v3));
            q31 v2 = q31_add_sat(ic2, q31_add_sat(q31_mul_q31(a2, ic1), q31_mul_q31(a3, v3)));
            ic1 = q31_sub_sat(q31_add_sat(v1, v1), ic1);
            ic2 = q31_sub_sat(q31_add_sat(v2, v2), ic2);
            q31 noise = q31_add_sat(q31_add_sat(v1, v1), q31_add_sat(v1, v1));
            q31 half = q31_mul_q31((noise >> 1) - (x >> 1), noise_mix);
            x = q31_add_sat(q31_add_sat(x, half), half);
        }
        x = q31_mul_q31(x, env);
        if (features & HAS_DRIVE) {
            x = soft_clip(x, drive_gain);
        }
        mix[i] = q31_add_sat(mix[i], x >> 2); /* quarter scale: the bus's headroom */
    }
    v->env = env;
    v->ic1 = ic1;
    v->ic2 = ic2;
    v->phase = phase;
    v->rng = rng;
}

/* One voice through `frames` samples, added into the mix. */
static void render_voice(voice *v, q31 *mix, uint32_t frames)
{
    const int features = (v->has_noise ? HAS_NOISE : 0) | (v->has_shape ? HAS_SHAPE : 0) | (v->has_drive ? HAS_DRIVE : 0);
    uint32_t n = 0;
    while (n < frames) {
        if ((v->age % TICK) == 0u && !voice_tick(v)) {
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

static void init(void *state, const jim_module_config *config)
{
    (void)config;
    drum_state *s = state;
    for (unsigned k = 0; k < JIM_DRUMSYNTH_KEYS; k++) {
        for (unsigned c = 0; c < CONTROLS; c++) {
            s->kit[k][c] = default_kit[k][c];
        }
    }
}

static void handle_event(void *state, const jim_event *event)
{
    drum_state *s = state;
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
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = 0;
    }
    unsigned sounding = 0;
    for (unsigned v = 0; v < VOICES; v++) {
        if (s->voices[v].active) {
            render_voice(&s->voices[v], left, frames);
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
        g = q31_add_sat(g, g);
        q15 g15 = q31_to_q15(g);
        q31 cube = q15_mul_q31(q31_to_q15(q15_mul_q31(g15, g15)), g15);
        q31 y = q31_add_sat(g, (g - cube) >> 1);
        left[n] = right[n] = y;
    }
}

static int animating(const void *state)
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
static void control_text(char *out, int max, unsigned control, int32_t v)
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

static void draw(const void *state, const struct jim_canvas *canvas)
{
    const drum_state *s = state;
    const jim_canvas *c = canvas;
    const jim_rect a = jim_ui_safe();
    const int x0 = a.x0 + 6, x1 = a.x1 - 6, w = x1 - x0;
    const int bottom = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR;
    char text[24];

    /* The kit: 24 keys in two rows of 12, the edited key yellow, the sounding keys lit. */
    unsigned sounding = 0;
    for (unsigned v = 0; v < VOICES; v++) {
        if (s->voices[v].active) {
            sounding |= 1u << s->voices[v].key;
        }
    }
    const int key_w = w / 12, key_h = 14, top = a.y0 + 6;
    for (unsigned k = 0; k < JIM_DRUMSYNTH_KEYS; k++) {
        const int kx = x0 + (int)(k % 12u) * key_w, ky = top + (int)(k / 12u) * (key_h + 3);
        const jim_rgb565 colour = k == s->current ? JIM_UI_ACCENT : (sounding >> k) & 1u ? JIM_UI_TEXT : JIM_UI_LINE;
        jim_fill(c, kx + 1, ky, kx + key_w - 1, ky + key_h, colour);
    }
    jim_ui_note("drumsynth.sounding", "", x0, top, w, 2 * key_h + 3);

    /* The edited key's name, big. */
    const int name_y = top + 2 * (key_h + 3) + 6;
    jim_decimal(text, (int32_t)s->current + 1);
    jim_str_append(text, sizeof text, " ");
    jim_str_append(text, sizeof text, key_names[s->current]);
    jim_text(c, x0, name_y, 2, text, JIM_UI_TEXT);
    jim_ui_note("drumsynth.key", key_names[s->current], x0, name_y, jim_text_width(2, text), 2 * JIM_GLYPH_H);

    /* Its eight controls: the encoders' row, then the shift row (dimmer names). */
    static const char *const names[CONTROLS] = { "pitch", "decay", "sweep", "noise", "colour", "shape", "choke", "drive" };
    const int row_h = 2 * (JIM_GLYPH_H + 3) + 2, cell = w / 4;
    for (unsigned ctl = 0; ctl < CONTROLS; ctl++) {
        const int cx = x0 + (int)(ctl % 4u) * cell, cy = bottom - (2 - (int)(ctl / 4u)) * row_h;
        const jim_rgb565 colour = jim_ui_encoder_colour((jim_encoder)(ctl % 4u));
        const int32_t v = s->kit[s->current][ctl];
        jim_text(c, cx, cy, 1, names[ctl], ctl < 4u ? colour : JIM_UI_DIM);
        /* a thin bar of the value under the name, in the encoder's colour */
        jim_fill(c, cx, cy + JIM_GLYPH_H + 1, cx + (cell - 6) * v / Q15_MAX + 1, cy + JIM_GLYPH_H + 2, colour);
        control_text(text, sizeof text, ctl, v);
        jim_text(c, cx, cy + JIM_GLYPH_H + 4, 1, text, JIM_UI_TEXT);
        char note[16] = "drumsynth.";
        jim_str_append(note, sizeof note, names[ctl]);
        jim_ui_note(note, text, cx, cy, cell, row_h);
    }
}

const jim_module jim_engine_drumsynth = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = "org.jimos.drumsynth",
    .name = "drumsynth",
    .state_size = sizeof(drum_state),
    .state_align = _Alignof(drum_state),
    .endless = 0xFFu, /* all eight: they edit the key played last, so the host keeps no values */
    .params = {
        { "pitch", 0 }, { "decay", 0 }, { "sweep", 0 }, { "noise", 0 },
        { "colour", 0 }, { "shape", 0 }, { "choke", 0 }, { "drive", 0 },
    },
    .help = {
        "a key plays it, knobs edit it",
        "pitch decay sweep noise",
        "shift: colour shape choke drive",
        "choke: a hit cuts its group",
    },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .draw = draw,
    .animating = animating,
};
