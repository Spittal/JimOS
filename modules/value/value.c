/*
 * Value (from the follower, E356): a modulator (docs/modules.md, the modulator type) moved by a value it reads from the
 * unit. Once a chunk the core calls modulate(); value reads its source, follows it, and returns what it follows times
 * the amount as the offset the core adds to its target (white and orange: the core's, as for the LFO).
 *
 * The sources (blue, endless; value.h's list), each read once a chunk, as -1..+1 (Q15):
 *   live, track 1-16    how loud the live sound or a tape track was: the levels service's peaks (capability "levels")
 *   master              how loud the master is: the output service's peak (capability "output")
 *   envelope            an ADSR, started by each of the channel's notes (the core sends a channel's notes to its
 *                       modulators), held while any is, let go when the last is
 *   velocity, note      the last note's velocity (0..1) and pitch (C4 none, four octaves down or up full)
 *   tilt x, y, z        the accelerometer (capability "motion"), 1 g full, signed
 *   volume              the volume knob (output), 0..1
 *   mod wheel, pressure, bend   USB MIDI (capability "midi"), any channel: controller 1, channel pressure (0..1), the
 *                       pitch bend (signed)
 *
 * Every source but the envelope is made louder by the gain (0 to +24 dB, at most full) and followed by a one-pole in
 * Q30: toward the source at the attack's speed while moving away from none, at the release's while coming back. Over
 * `frames` frames at a constant source it moves (source - value) x (1 - 2^(-frames x rate)), rate = log2(e) / (the
 * time in frames): the time is the time constant (63 % of the way). Computed once a call, not per frame.
 *
 * The envelope: attack toward 1.3 (an analog envelope's overshoot, so it arrives) until it reaches 1, then decay toward
 * the sustain; with no key held, release toward 0. A note restarts the attack from where it is.
 *
 * The shift page's names change with the source (controls()): attack, release, gain; or, for the envelope, attack,
 * decay, sustain, release. All endless: the module keeps them, so the gain and the sustain are each their own.
 *
 * Its page (docs/drawing.md): the UI kit's blocks under a picture of the last 2.2 s scrolling right to left, the
 * source as faded blue columns (blue chooses the source; the envelope's: the keys held) and what it moves as a green
 * line (green its amount), the newest on the right with a dot where it is now. A level is drawn on a decibel scale
 * (48 dB), a signed source around a middle line, the others from the bottom.
 */
#include "jim/engines/value.h"

#include "jim/dsp/curve.h"
#include "jim/gfx.h"
#include "jim/path.h"
#include "jim/ui.h"

#define STATE_VERSION 1u
/* The times (log2 of frames at 44.1 kHz, Q16): the attack 1 ms (44.1 frames) x 1000, the release 10 ms x 500 */
#define ATTACK_LOG2_BASE 358003u  /* log2(44.1) */
#define ATTACK_LOG2_RANGE 653117u /* log2(1000) */
#define RELEASE_LOG2_BASE 575710u /* log2(441) */
#define RELEASE_LOG2_RANGE 587580u /* log2(500) */
#define LOG2_LOG2_E 34653u        /* log2(log2(e)), Q16 */
#define GAIN_OCTAVES 261247u      /* 24 dB in octaves (24 / 6.0206), Q16 */
#define CALL_MAX 256u             /* frames a step at most: frames x the fastest rate stays within 32 bits */
#define ONE (1 << 30)             /* the value's full, Q30 */
#define PEAK 1395864371           /* the attack's aim, 1.3 in Q30 */
#define KNOB_STEP 328             /* a detent: a hundredth of a knob's range */

/* The knobs the module keeps, and which the shift page's controls turn. */
enum { K_ATTACK, K_RELEASE, K_GAIN, K_DECAY, K_SUSTAIN, KNOBS, K_NONE = KNOBS };
static const q15 knob_start[KNOBS] = { 9487, 13107, 0, 13107, 16384 }; /* 7.4 ms, 120 ms, +0 dB, 120 ms, 50 % */
static const uint8_t knob_follow[4] = { K_ATTACK, K_RELEASE, K_GAIN, K_NONE };
static const uint8_t knob_envelope[4] = { K_ATTACK, K_DECAY, K_SUSTAIN, K_RELEASE };

enum { STAGE_RELEASE, STAGE_ATTACK, STAGE_DECAY };
enum { SCALE_LEVEL, SCALE_UNIPOLAR, SCALE_BIPOLAR };

typedef struct value_state {
    const jim_levels_status *levels; /* the core's (not into this state): kept from init */
    const jim_output_status *output;
    const jim_motion *motion;
    jim_midi_reader midi;
    q31 value;                       /* what it follows, Q30: -ONE..ONE */
    uint32_t attack_rate, release_rate, decay_rate; /* octaves a frame, Q28 */
    uint32_t gain_q12;               /* 4096 = 0 dB */
    q15 amount;                      /* -Q15_MAX..Q15_MAX */
    q15 knob[KNOBS];                 /* 0..Q15_MAX each */
    uint8_t source;                  /* VALUE_* */
    uint8_t stage;                   /* the envelope's */
    uint8_t velocity, note;          /* the last note's */
    uint8_t mod_wheel, pressure;     /* MIDI's, 0..127 */
    int16_t bend;                    /* MIDI's, -8192..8191 */
    uint8_t held[16];                /* the notes held, a bit each */
    uint8_t head;                    /* the picture's next point */
    uint8_t padding;
    int16_t level;                   /* the source as last read, gained */
    int16_t loudest;                 /* the largest since the picture's last point */
    uint16_t step;                   /* frames since the picture's last point */
    int16_t history_level[VALUE_HISTORY]; /* the picture's: written here, read by visual() behind it */
    int16_t history_value[VALUE_HISTORY];
} value_state;

/* What save() keeps: what the host's values don't (all but the amount are endless). */
typedef struct value_saved {
    uint8_t source;
    uint8_t reserved[3];
    int16_t knob[KNOBS];
} value_saved;

/* ---- the curves (the follower's) ---- */

/* 2^(x / 65536) as an integer, x below 32 << 16 (jim_curve_exp2_q16's fraction, shifted by the whole octaves). */
static uint32_t exp2_int(uint32_t x)
{
    const uint32_t e = jim_curve_exp2_q16(x & 0xFFFFu), octaves = x >> 16; /* 65536..131071 */
    return octaves >= 16u ? e << (octaves - 16u) : e >> (16u - octaves);
}

/* A knob's place along an exponential range, log2 Q16: base + range x v / Q15_MAX. */
static uint32_t along(uint32_t base, uint32_t range, q15 v)
{
    const uint32_t k = v < 0 ? 0u : (uint32_t)v;
    return base + ((k * (range >> 4) / (uint32_t)Q15_MAX) << 4); /* range under 2^20: within 32 bits */
}

/* A time (log2 of its frames, Q16) as a rate: log2(e) / frames, octaves a frame, Q28. */
static uint32_t rate_of(uint32_t log2_frames)
{
    return exp2_int((28u << 16) + LOG2_LOG2_E - log2_frames);
}

/* 2^(-x), x octaves in Q16, as Q31: 1 at 0, nothing past 31 octaves. */
static q31 fall(uint32_t x)
{
    if (x == 0u) {
        return Q31_MAX;
    }
    const uint32_t whole = (x + 0xFFFFu) >> 16; /* at least 1 */
    if (whole > 31u) {
        return 0;
    }
    const uint32_t e = jim_curve_exp2_q16((whole << 16) - x); /* 2^(whole - x) x 65536, 65536..131071 */
    return (q31)((e << 15) >> whole);
}

/* ---- the controls ---- */

static void set_knob(value_state *s, uint32_t k, int32_t v)
{
    if (k >= KNOBS) {
        return;
    }
    s->knob[k] = (q15)(v < 0 ? 0 : v > Q15_MAX ? Q15_MAX : v);
    s->attack_rate = rate_of(along(ATTACK_LOG2_BASE, ATTACK_LOG2_RANGE, s->knob[K_ATTACK]));
    s->release_rate = rate_of(along(RELEASE_LOG2_BASE, RELEASE_LOG2_RANGE, s->knob[K_RELEASE]));
    s->decay_rate = rate_of(along(RELEASE_LOG2_BASE, RELEASE_LOG2_RANGE, s->knob[K_DECAY]));
    s->gain_q12 = exp2_int(along(12u << 16, GAIN_OCTAVES, s->knob[K_GAIN]));
}

/* The knob a shift control turns for the source chosen (K_NONE: none). */
static uint32_t knob_of(const value_state *s, uint32_t param)
{
    if (param < VALUE_PARAM_SHIFT_1 || param > VALUE_PARAM_SHIFT_4) {
        return K_NONE;
    }
    return (s->source == VALUE_ENVELOPE ? knob_envelope : knob_follow)[param - VALUE_PARAM_SHIFT_1];
}

/* The tracks the list shows: the tape's, as the service measures them, and the one chosen if it is past them. */
static uint32_t tracks_shown(const value_state *s)
{
    const uint32_t tracks = s->levels ? s->levels->tracks : 0u;
    return s->source >= VALUE_TRACK_1 && s->source < VALUE_MASTER && s->source > tracks ? s->source : tracks;
}

/* The list blue steps through: the live sound, the master and the rest, then the tracks shown (as many as the tape
 * has, so they come last). */
#define FIXED (1u + (VALUE_SOURCES - VALUE_MASTER))
static uint32_t list_length(const value_state *s)
{
    return FIXED + tracks_shown(s);
}

static uint32_t list_place(const value_state *s)
{
    return s->source == VALUE_LIVE ? 0u : s->source >= VALUE_MASTER ? 1u + (s->source - VALUE_MASTER)
                                                                      : FIXED - 1u + s->source;
}

static uint8_t list_source(uint32_t place)
{
    return (uint8_t)(place == 0u ? VALUE_LIVE : place < FIXED ? VALUE_MASTER + place - 1u : place - FIXED + 1u);
}

static void choose(value_state *s, uint8_t source)
{
    s->source = source < VALUE_SOURCES ? source : (uint8_t)VALUE_LIVE;
    s->loudest = 0;
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    value_state *s = state;
    s->levels = config->levels ? config->levels->state : 0;
    s->output = config->output ? config->output->state : 0;
    s->motion = config->motion;
    jim_midi_open(&s->midi, config->midi);
    s->note = 60;
    for (uint32_t k = 0; k < KNOBS; k++) {
        set_knob(s, k, knob_start[k]);
    }
    const q15 a = jim_engine_value.params[VALUE_PARAM_AMOUNT].initial;
    s->amount = (q15)(((int32_t)a - 16384) * 2);
}

static JIM_COLD uint32_t save(const void *state, void *out, uint32_t max)
{
    const value_state *s = state;
    if (max < sizeof(value_saved)) {
        return 0;
    }
    value_saved *o = out;
    *o = (value_saved){ .source = s->source };
    for (uint32_t k = 0; k < KNOBS; k++) {
        o->knob[k] = s->knob[k];
    }
    return sizeof(value_saved);
}

static JIM_COLD int load(void *state, const void *in, uint32_t bytes, uint16_t version)
{
    value_state *s = state;
    if (version != STATE_VERSION || bytes < sizeof(value_saved) || in == 0) {
        return -1;
    }
    const value_saved *i = in;
    choose(s, i->source);
    for (uint32_t k = 0; k < KNOBS; k++) {
        set_knob(s, k, i->knob[k]);
    }
    return 0;
}

static void handle_event(void *state, const jim_event *event)
{
    value_state *s = state;
    switch (event->type) {
    case JIM_EVENT_PARAM:
        if (event->param == VALUE_PARAM_SOURCE) {
            const uint32_t v = event->value < 0 ? 0u : (uint32_t)event->value;
            choose(s, (uint8_t)((v * (VALUE_SOURCES - 1u) + 16383u) / (uint32_t)Q15_MAX));
        } else if (event->param == VALUE_PARAM_AMOUNT) {
            const int32_t d = ((int32_t)(event->value < 0 ? 0 : event->value) - 16384) * 2; /* the middle is none */
            s->amount = (q15)(d > Q15_MAX ? Q15_MAX : d < -Q15_MAX ? -Q15_MAX : d);
        } else {
            set_knob(s, knob_of(s, event->param), event->value);
        }
        break;
    case JIM_EVENT_TURN:
        if (event->param == VALUE_PARAM_SOURCE) { /* a source a detent */
            const int32_t to = (int32_t)list_place(s) + event->value, last = (int32_t)list_length(s) - 1;
            choose(s, list_source((uint32_t)(to < 0 ? 0 : to > last ? last : to)));
        } else {
            const uint32_t k = knob_of(s, event->param);
            if (k < KNOBS) {
                set_knob(s, k, (int32_t)s->knob[k] + (int32_t)event->value * KNOB_STEP);
            }
        }
        break;
    case JIM_EVENT_NOTE_ON:
        s->held[(event->note >> 3) & 15u] |= (uint8_t)(1u << (event->note & 7u));
        s->velocity = event->velocity;
        s->note = event->note;
        s->stage = STAGE_ATTACK;
        break;
    case JIM_EVENT_NOTE_OFF: s->held[(event->note >> 3) & 15u] &= (uint8_t)~(1u << (event->note & 7u)); break;
    default: break;
    }
}

/* ---- the sources ---- */

static int32_t clamp15(int32_t v)
{
    return v > Q15_MAX ? Q15_MAX : v < -Q15_MAX ? -Q15_MAX : v;
}

static int held_any(const value_state *s)
{
    uint8_t any = 0;
    for (uint32_t i = 0; i < 16u; i++) {
        any |= s->held[i];
    }
    return any != 0;
}

/* MIDI since the last chunk: the latest mod wheel, pressure and bend, on any channel. */
static void read_midi(value_state *s)
{
    jim_midi_message m;
    while (jim_midi_read(&s->midi, &m)) {
        if (m.kind == JIM_MIDI_CONTROL && m.number == 1u) {
            s->mod_wheel = m.value;
        } else if (m.kind == JIM_MIDI_PRESSURE) {
            s->pressure = m.value;
        } else if (m.kind == JIM_MIDI_BEND) {
            s->bend = m.bend;
        }
    }
}

/* The source now, -Q15_MAX..Q15_MAX, before the gain. */
static int32_t source_now(const value_state *s)
{
    const jim_levels_status *l = s->levels;
    const jim_output_status *o = s->output;
    const jim_motion *m = s->motion;
    switch (s->source) {
    case VALUE_LIVE: return l ? l->live : 0;
    case VALUE_MASTER: return o ? o->peak : 0;
    case VALUE_ENVELOPE: return held_any(s) ? Q15_MAX : 0; /* the picture's: the keys held */
    case VALUE_VELOCITY: return s->velocity * 258;
    case VALUE_NOTE: return clamp15(((int32_t)s->note - 60) * Q15_MAX / 48);
    case VALUE_TILT_X: return m ? clamp15(m->x_mg * Q15_MAX / 1000) : 0;
    case VALUE_TILT_Y: return m ? clamp15(m->y_mg * Q15_MAX / 1000) : 0;
    case VALUE_TILT_Z: return m ? clamp15(m->z_mg * Q15_MAX / 1000) : 0;
    case VALUE_VOLUME: return o && o->volume > 0 ? clamp15(o->volume * Q15_MAX / 1000) : 0;
    case VALUE_MOD_WHEEL: return s->mod_wheel * 258;
    case VALUE_PRESSURE: return s->pressure * 258;
    case VALUE_BEND: return s->bend * 4;
    default: /* a track */
        return l && s->source <= l->tracks ? l->track[s->source - VALUE_TRACK_1] : 0;
    }
}

/* One step of a one-pole toward `target`, `n` frames at `rate`. */
static q31 toward(q31 from, q31 target, uint32_t n, uint32_t rate)
{
    return target + q31_mul_q31(from - target, fall((n * rate) >> 12));
}

/* What it follows, -Q15_MAX..Q15_MAX. */
static int32_t value_q15(const value_state *s)
{
    return clamp15(s->value >> 15);
}

static void envelope(value_state *s, uint32_t frames)
{
    if (!held_any(s)) {
        s->stage = STAGE_RELEASE;
    }
    const q31 sustain = (q31)s->knob[K_SUSTAIN] << 15;
    for (uint32_t left = frames; left;) {
        const uint32_t n = left < CALL_MAX ? left : CALL_MAX;
        if (s->stage == STAGE_ATTACK) {
            s->value = toward(s->value, PEAK, n, s->attack_rate);
            if (s->value >= ONE) {
                s->value = ONE;
                s->stage = STAGE_DECAY;
            }
        } else if (s->stage == STAGE_DECAY) {
            s->value = toward(s->value, sustain, n, s->decay_rate);
        } else {
            s->value = toward(s->value, 0, n, s->release_rate);
        }
        left -= n;
    }
}

static void follow(value_state *s, int32_t level, uint32_t frames)
{
    const q31 target = (q31)level << 15;
    const int away = target >= 0 ? target > s->value : target < s->value; /* moving away from none */
    const uint32_t rate = away ? s->attack_rate : s->release_rate;     /* it never crosses the target */
    for (uint32_t left = frames; left;) {
        const uint32_t n = left < CALL_MAX ? left : CALL_MAX;
        s->value = toward(s->value, target, n, rate);
        left -= n;
    }
}

static q15 modulate(void *state, uint32_t frames)
{
    value_state *s = state;
    read_midi(s);
    int32_t level = source_now(s);
    if (s->source == VALUE_ENVELOPE) {
        envelope(s, frames);
    } else {
        level = clamp15((level * (int32_t)s->gain_q12) >> 12); /* 32767 x 65536: within 32 bits */
        follow(s, level, frames);
    }
    /* the picture's points: the largest source and the value every VALUE_STEP frames */
    s->level = (int16_t)level;
    if ((level < 0 ? -level : level) >= (s->loudest < 0 ? -s->loudest : s->loudest)) {
        s->loudest = (int16_t)level;
    }
    s->step = (uint16_t)(s->step + frames);
    if (s->step >= VALUE_STEP) {
        s->step = (uint16_t)(s->step - VALUE_STEP < VALUE_STEP ? s->step - VALUE_STEP : 0u);
        s->history_level[s->head] = s->loudest;
        s->history_value[s->head] = (int16_t)value_q15(s);
        s->head = (uint8_t)(s->head + 1u < VALUE_HISTORY ? s->head + 1u : 0u);
        s->loudest = 0;
    }
    return (q15)((value_q15(s) * (int32_t)s->amount) >> 15);
}

/* ---- the page ---- */

#define BLUE_FADED JIM_RGB(0x22, 0x35, 0x60) /* blue (the source's) at 0.375 (docs/drawing.md's tints) */
#define GREEN JIM_RGB(0x1f, 0xe3, 0x9a)      /* green: the amount's */
#define GREEN_FADED JIM_RGB(0x0b, 0x55, 0x3a)
#define DECIBELS_OCTAVES 8                   /* a level's scale: 48 dB, 8 octaves */

static const char *const source_names[VALUE_SOURCES] = {
    [VALUE_LIVE] = "live",         [VALUE_MASTER] = "master",       [VALUE_ENVELOPE] = "envelope",
    [VALUE_VELOCITY] = "velocity", [VALUE_NOTE] = "note",           [VALUE_TILT_X] = "tilt x",
    [VALUE_TILT_Y] = "tilt y",     [VALUE_TILT_Z] = "tilt z",       [VALUE_VOLUME] = "volume",
    [VALUE_MOD_WHEEL] = "mod wheel", [VALUE_PRESSURE] = "pressure", [VALUE_BEND] = "bend",
};

static JIM_COLD int scale_of(uint32_t source)
{
    if (source < VALUE_ENVELOPE) {
        return SCALE_LEVEL;
    }
    return source == VALUE_NOTE || source == VALUE_BEND || (source >= VALUE_TILT_X && source <= VALUE_TILT_Z)
               ? SCALE_BIPOLAR : SCALE_UNIPOLAR;
}

/* log2 of a level (1..32767), Q8; 0 for silence. */
static JIM_COLD int32_t log2_q8(uint32_t x)
{
    if (!x) {
        return 0;
    }
    int32_t b = 0;
    while (x >> (b + 1)) {
        b++;
    }
    return b * 256 + (int32_t)(((x << (31 - b)) >> 23) & 0xFFu);
}

/* A value's height above the picture's base line (JIM_SUB units, negative below it), in a picture `h` tall. */
static JIM_COLD int32_t height_of(int scale, int32_t v, int32_t h)
{
    if (scale == SCALE_LEVEL) {
        const int32_t above = log2_q8(v < 0 ? 0u : (uint32_t)v) - (15 - DECIBELS_OCTAVES) * 256;
        return above <= 0 ? 0 : above * h / (DECIBELS_OCTAVES * 256);
    }
    if (scale == SCALE_UNIPOLAR) {
        return v <= 0 ? 0 : v * h / Q15_MAX;
    }
    return v * (h / 2) / Q15_MAX;
}

static JIM_COLD void time_text(char *text, uint32_t max, uint32_t us)
{
    char n[12];
    const uint32_t tenths_ms = (us + 50u) / 100u;
    if (tenths_ms < 100u) { /* 1.0ms .. 9.9ms */
        jim_decimal(text, (int32_t)(tenths_ms / 10u));
        jim_str_append(text, (int)max, ".");
        jim_decimal(n, (int32_t)(tenths_ms % 10u));
        jim_str_append(text, (int)max, n);
        jim_str_append(text, (int)max, "ms");
    } else if ((tenths_ms + 5u) / 10u < 1000u) { /* 10ms .. 999ms */
        jim_decimal(text, (int32_t)((tenths_ms + 5u) / 10u));
        jim_str_append(text, (int)max, "ms");
    } else { /* 1.0s .. 5.0s */
        const uint32_t tenths_s = (tenths_ms + 500u) / 1000u;
        jim_decimal(text, (int32_t)(tenths_s / 10u));
        jim_str_append(text, (int)max, ".");
        jim_decimal(n, (int32_t)(tenths_s % 10u));
        jim_str_append(text, (int)max, n);
        jim_str_append(text, (int)max, "s");
    }
}

/* A time knob in microseconds: base_us x 2^(range x v / Q15_MAX). */
static JIM_COLD uint32_t knob_us(uint32_t base_us, uint32_t range, q15 v)
{
    const uint32_t x = along(0u, range, v);
    const uint32_t us = base_us * jim_curve_exp2_q16(x & 0xFFFFu); /* 10 ms x 2^17 at most: within 32 bits */
    return us >> (16u - (x >> 16));                                  /* at most 9 octaves */
}

static JIM_COLD void percent_text(char *text, uint32_t max, int32_t pc, int sign)
{
    char n[12];
    text[0] = sign && pc > 0 ? '+' : pc < 0 ? '-' : 0;
    text[1] = 0;
    jim_decimal(n, pc < 0 ? -pc : pc);
    jim_str_append(text, (int)max, n);
    jim_str_append(text, (int)max, "%");
}

static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const value_state *s = state;
    if (param == VALUE_PARAM_SOURCE) {
        if (s->source >= VALUE_TRACK_1 && s->source < VALUE_MASTER) {
            char n[12];
            jim_str_copy(text, (int)max, "track ");
            jim_decimal(n, s->source);
            jim_str_append(text, (int)max, n);
        } else {
            jim_str_copy(text, (int)max, source_names[s->source < VALUE_SOURCES ? s->source : 0]);
        }
        return (int)(list_place(s) * 1000u / (list_length(s) - 1u));
    }
    if (param == VALUE_PARAM_AMOUNT) {
        percent_text(text, max, s->amount * 100 / Q15_MAX, 1);
        return (s->amount + Q15_MAX) * 500 / Q15_MAX;
    }
    const uint32_t k = knob_of(s, param);
    if (k >= KNOBS) {
        return -2;
    }
    const q15 v = s->knob[k];
    switch (k) {
    case K_ATTACK: time_text(text, max, knob_us(1000u, ATTACK_LOG2_RANGE, v)); break;
    case K_GAIN:
        text[0] = '+';
        jim_decimal(text + 1, (v * 24 + Q15_MAX / 2) / Q15_MAX);
        jim_str_append(text, (int)max, "db");
        break;
    case K_SUSTAIN: percent_text(text, max, (v * 100 + Q15_MAX / 2) / Q15_MAX, 0); break;
    default: time_text(text, max, knob_us(10000u, RELEASE_LOG2_RANGE, v)); break; /* release, decay */
    }
    return v * 1000 / Q15_MAX;
}

static JIM_COLD void visual(const void *state, const struct jim_canvas *canvas, int x0, int y0, int x1, int y1)
{
    const value_state *s = state;
    const jim_canvas *c = canvas;
    const int scale = scale_of(s->source);
    const int top = y0 + 6, bottom = y1 - 4; /* the scale's full and none (a signed source: full either way) */
    const int base = scale == SCALE_BIPOLAR ? (top + bottom) / 2 : bottom;
    const int32_t h = (bottom - top) * JIM_SUB;
    const int w = x1 - x0 - 12;              /* room on the right for the dot */
    const int column = w / (int)VALUE_HISTORY > 1 ? w / (int)VALUE_HISTORY : 1;
    const int left = x1 - 12 - column * (int)VALUE_HISTORY;
    const uint32_t head = s->head; /* the oldest point: modulate() writes ahead of it */
    jim_fill(c, left, base, x1 - 6, base + 1, JIM_UI_LINE); /* none */
    for (int q = 1; q < 4; q++) {                         /* quarters (a level's: -12, -24, -36 dB), faint */
        const int y = top + (bottom - top) * q / 4;
        if (y == base) {
            continue;
        }
        for (int x = left; x < x1 - 8; x += 6) {
            jim_fill(c, x, y, x + 2, y + 1, JIM_UI_LINE);
        }
    }
    /* the source: a column a point, oldest on the left */
    for (uint32_t i = 0; i < VALUE_HISTORY; i++) {
        const uint32_t k = (head + i) % VALUE_HISTORY;
        const int32_t y = height_of(scale, s->history_level[k], h) / JIM_SUB;
        if (y != 0) {
            const int x = left + (int)i * column, xe = x + (column > 1 ? column - 1 : 1);
            jim_fill(c, x, y > 0 ? base - y : base + 1, xe, y > 0 ? base : base + 1 - y, BLUE_FADED);
        }
    }
    /* the value: a green line through the points, on to where it is now */
    jim_path p;
    jim_path_begin(&p, 0, 0);
    for (uint32_t i = 0; i < VALUE_HISTORY; i++) {
        const uint32_t k = (head + i) % VALUE_HISTORY;
        const int x = (left + (int)i * column) * JIM_SUB + column * JIM_SUB / 2;
        const int y = base * JIM_SUB - height_of(scale, s->history_value[k], h);
        if (i) {
            jim_line_to(&p, x, y);
        } else {
            jim_move(&p, x, y);
        }
    }
    const int32_t now = value_q15(s);
    const int now_x = (x1 - 6) * JIM_SUB, now_y = base * JIM_SUB - height_of(scale, now, h);
    jim_line_to(&p, now_x, now_y);
    jim_style style = JIM_STYLE(s->amount ? GREEN : GREEN_FADED); /* no amount: it moves nothing */
    style.width = 22;
    style.join = JIM_JOIN_BEVEL;
    jim_stroke(c, &p, &style);
    jim_path dot;
    jim_path_begin(&dot, 0, 0);
    jim_circle(&dot, now_x, now_y, 3 * JIM_SUB);
    jim_fill_path(c, &dot, s->amount ? GREEN : GREEN_FADED, 256);
    char text[12];
    jim_decimal(text, now * 100 / Q15_MAX);
    jim_ui_note("value.now", text, x1 - 12, y0, 12, y1 - y0);
    jim_decimal(text, s->level);
    jim_ui_note("value.source", text, left, y0, x1 - left, y1 - y0);
}

static JIM_COLD int animating(const void *state)
{
    (void)state;
    return 1; /* the picture scrolls */
}

/* ---- the controls of each page: a source followed, or the envelope ---- */

#define ENDLESS (0xFFu & ~(1u << VALUE_PARAM_AMOUNT) & ~(3u << 2)) /* all the module's but the amount */
static const jim_param_info follow_params[JIM_PARAM_COUNT] = {
    [VALUE_PARAM_SOURCE] = { "source", 0 },    [VALUE_PARAM_AMOUNT] = { "amount", 24576 }, /* +50% */
    [VALUE_PARAM_SHIFT_1] = { "attack", 0 },   [VALUE_PARAM_SHIFT_2] = { "release", 0 },
    [VALUE_PARAM_SHIFT_3] = { "gain", 0 },
};
static const jim_param_info envelope_params[JIM_PARAM_COUNT] = {
    [VALUE_PARAM_SOURCE] = { "source", 0 },    [VALUE_PARAM_AMOUNT] = { "amount", 24576 },
    [VALUE_PARAM_SHIFT_1] = { "attack", 0 },   [VALUE_PARAM_SHIFT_2] = { "decay", 0 },
    [VALUE_PARAM_SHIFT_3] = { "sustain", 0 },  [VALUE_PARAM_SHIFT_4] = { "release", 0 },
};
static const char *const follow_help[JIM_HELP_LINES] = { "moves the parameter on white and orange",
                                                         "by a level, a note, the tilt, a knob, midi",
                                                         "amount: the middle is none, below it inverts" };
static const char *const envelope_help[JIM_HELP_LINES] = { "moves the parameter on white and orange",
                                                           "by an envelope the channel's notes play",
                                                           "amount: the middle is none, below it inverts" };
static const char *const no_taps[JIM_TAP_COUNT] = { 0 };
static const jim_controls page_controls[2] = {
    { follow_params, no_taps, ENDLESS, follow_help, 0 },
    { envelope_params, no_taps, ENDLESS, envelope_help, 0 },
};

static JIM_COLD const jim_controls *controls(const void *state)
{
    const value_state *s = state;
    return &page_controls[s->source == VALUE_ENVELOPE];
}

const jim_module jim_engine_value = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_MODULATOR,
    .listed = { 0, VALUE_PARAM_AMOUNT + 1, 0 }, /* the modulators list's bar: green */
    .id = "org.jimos.value",
    .name = "value",
    .state_size = sizeof(value_state),
    .state_align = _Alignof(value_state),
    .endless = ENDLESS,
    .state_version = STATE_VERSION,
    .params = {
        [VALUE_PARAM_SOURCE] = { "source", 0 },
        [VALUE_PARAM_AMOUNT] = { "amount", 24576 }, /* +50% */
        [VALUE_PARAM_SHIFT_1] = { "attack", 0 },
        [VALUE_PARAM_SHIFT_2] = { "release", 0 },
        [VALUE_PARAM_SHIFT_3] = { "gain", 0 },
    },
    .help = { "moves the parameter on white and orange", "by a level, a note, the tilt, a knob, midi",
              "amount: the middle is none, below it inverts" },
    .init = init,
    .handle_event = handle_event,
    .modulate = modulate,
    .save = save,
    .load = load,
    .animating = animating,
    .visual = visual,
    .show = show,
    .controls = controls,
};
