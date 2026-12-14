/*
 * Collage: an oscillator cluster (docs/further-reading/plans/engine-series.md). Each note plays up to eight band-limited oscillators,
 * detuned apart, each drifting on its own, optionally on the notes of a chord.
 *
 * Parameters (the series plan): count, spread, moves, energy; with shift: width, chord, brightness, drift rate.
 *   count       1 .. 8 oscillators; the last fades in as the knob rises
 *   spread      their detune, spread evenly, up to 50 cents either way
 *   moves       every oscillator's wave: sine to saw to square (polyBLEP)
 *   energy      each oscillator's own movement: a slow random walk (up to 30 cents) and a wobble (up to 10)
 *   width       the oscillators across the stereo field, alternately left and right
 *   chord       unison, octaves, fifths, triad: each oscillator a note of it (a choice)
 *   brightness  a gentle low-pass, dark to open
 *   drift rate  how fast the energy's walk and wobble go
 * Eight voices, the shared voice (the expression service); the drift is per oscillator slot, shared by the voices, so the
 * state fits the synth's fast share. Control rate on Gears' absolute grid (TICK frames). No presets (prototype).
 */
#include "jim/engines/collage.h"

#include <stdbool.h>
#include <stddef.h>

#include "jim/dsp/osc_blep.h"
#include "jim/dsp/osc_sine.h"
#include "jim/dsp/voice.h"
#include "jim/gfx.h"
#include "jim/ui.h"
#include "screen.h"

#define VOICES JIM_VOICES
#define OSCS COLLAGE_OSCS
#define TICK JIM_VOICE_TICK
#define TICK_SHIFT 5
#define HALF_CYCLE 0x80000000u

enum { PARAM_COUNT, PARAM_SPREAD, PARAM_MOVES, PARAM_ENERGY, PARAM_WIDTH, PARAM_CHORD, PARAM_BRIGHT, PARAM_RATE };

static const char *const chord_names[] = { "unison", "octaves", "fifths", "triad", 0 };
/* Each oscillator's note in each chord, semitones. */
static const int8_t chords[4][OSCS] = {
    { 0, 0, 0, 0, 0, 0, 0, 0 },
    { 0, 12, -12, 24, 0, 12, -12, 24 },
    { 0, 7, 12, 19, 0, 7, 12, 19 },
    { 0, 4, 7, 12, 16, 19, 24, 0 },
};
static const uint32_t semitone[12] = { 65536, 69433, 73562, 77936, 82570, 87480, 92682, 98193, 104032, 110218,
                                       116772, 123715 };
/* 1 / sqrt(n), Q15, n 1..8: the mix's level as oscillators add. */
static const int32_t thin[9] = { 32767, 32767, 23170, 18918, 16384, 14654, 13377, 12385, 11585 };

typedef struct voice {
    jim_phase phase[OSCS];
    uint32_t inc[OSCS];
    uint16_t recip[OSCS];  /* each oscillator's polyBLEP norm (jim_blep_norm), packed: its recip less 1 (2^15..2^16) */
    uint8_t shift[OSCS];
    uint32_t normed;       /* the voice's increment the norms were made for */
    q31 level, level_step, level_target;
    bool active;
} voice;

typedef struct collage_state {
    voice voices[VOICES];
    jim_voices shared;
    jim_expression_reader style; /* the channel's expression, the core's (T2): read, E283 */
    uint32_t tick_pos;
    q15 count, spread, moves, energy, width, bright, rate;
    uint8_t chord;
    bool renorm;            /* a setting moved the oscillators' notes: make the norms afresh */
    /* Per oscillator slot, shared by the voices. */
    int16_t drift[OSCS];    /* its walk now and where it heads, 1/256 cent (at most 30 cents) */
    int16_t target[OSCS];
    uint32_t wobble[OSCS];  /* its wobble's phase */
    q15 pan_l[OSCS], pan_r[OSCS];
    uint32_t rng;
    q15 lp;                 /* the brightness's low-pass: its coefficient, and the output's state */
    q31 lp_l, lp_r;
    /* The screen's: what is heard, the dance's beat. */
    uint32_t beat; /* the dance: 1.5 .. 4.5 rad a second as the energy rises */
    int32_t heard_x;
    jim_voices_expression expression; /* E326: the notes' own bend, pressure and timbre (per-note expression) */
} collage_state;

static uint32_t mul_ratio(uint32_t a, uint32_t r) /* a x r, r Q16 up to 2^19 (32-bit products) */
{
    return (a >> 16) * r + (((a & 0xFFFFu) * (r >> 3)) >> 13);
}

static uint32_t ratio_of(int semis) /* 2^(semis / 12), Q16 */
{
    const int octave = (semis + 48) / 12 - 4, k = semis - octave * 12;
    return octave >= 0 ? semitone[k] << octave : semitone[k] >> -octave;
}

static void place(collage_state *s) /* the stereo field: alternately left and right, further out each pair */
{
    for (int i = 0; i < OSCS; i++) {
        const int out = ((i + 1) / 2) * 8192 * ((i & 1) ? 1 : -1); /* -1 .. 1 (Q15) */
        const int pos = (out * s->width) >> 15;
        const jim_phase ph = (uint32_t)(32768 + pos / 2) << 14; /* an eighth of a turn in the middle (Gears' form) */
        s->pan_l[i] = jim_sine_q15_at(ph + 0x40000000u);
        s->pan_r[i] = jim_sine_q15_at(ph);
    }
}

static void set_param(collage_state *s, uint8_t index, q15 value)
{
    const int32_t v = value < 0 ? 0 : value;
    switch (index) {
    case PARAM_COUNT: s->renorm |= s->count != (q15)v; s->count = (q15)v; break;
    case PARAM_SPREAD: s->renorm |= s->spread != (q15)v; s->spread = (q15)v; break;
    case PARAM_MOVES: s->moves = (q15)v; break;
    case PARAM_ENERGY: s->energy = (q15)v; break;
    case PARAM_WIDTH: s->width = (q15)v; place(s); break;
    case PARAM_CHORD: {
        const int32_t c = (v * 3 + 16383) / 32767;
        s->renorm |= s->chord != (uint8_t)(c > 3 ? 3 : c);
        s->chord = (uint8_t)(c > 3 ? 3 : c);
        break;
    }
    case PARAM_BRIGHT:
        s->bright = (q15)v;
        s->lp = (q15)(1638 + ((((v * v) >> 15) * 31129) >> 15));
        break;
    case PARAM_RATE: s->rate = (q15)v; break;
    default: break;
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    collage_state *s = state;
    s->rng = 0x2545F491u;
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        set_param(s, i, jim_engine_collage.params[i].initial);
    }
    for (int i = 0; i < OSCS; i++) {
        s->wobble[i] = (uint32_t)i * 0x2F2F2F2Fu;
    }
    jim_voices_init(&s->shared);
    jim_voices_expressive(&s->shared, &s->expression); /* E326 */
    jim_expression_open(&s->style, config ? config->expression : 0);
}

static uint32_t random_next(uint32_t *x)
{
    uint32_t v = *x;
    v ^= v << 13;
    v ^= v >> 17;
    v ^= v << 5;
    *x = v;
    return v;
}

/* How many oscillators sound: the whole ones, and the last one's level (fading in). */
static int sounding(const collage_state *s, q15 *last)
{
    const int32_t at = s->count * 7;
    const int whole = 1 + (at >> 15);
    *last = (q15)(at & 0x7FFF);
    return whole >= OSCS ? OSCS : whole + (*last > 0);
}

/* Each oscillator's walk: toward its target at the rate, a new target when it's there; and its wobble. */
static void wander(collage_state *s)
{
    const int32_t reach = (s->energy * (30 * 256)) >> 15;          /* 1/256 cent */
    const int32_t pace = 2 + ((s->rate * 60) >> 15);                /* 1/256 cent a tick */
    const uint32_t wob = 93454u + (uint32_t)((s->rate * 1800) >> 15) * 1000u; /* 0.03 .. 0.6 Hz a tick, roughly */
    for (int i = 0; i < OSCS; i++) {
        const int32_t d = s->target[i] - s->drift[i];
        if (d > pace) {
            s->drift[i] = (int16_t)(s->drift[i] + pace);
        } else if (d < -pace) {
            s->drift[i] = (int16_t)(s->drift[i] - pace);
        } else {
            s->drift[i] = s->target[i];
            s->target[i] = (int16_t)((((int32_t)(random_next(&s->rng) >> 16) - 32768) * reach) >> 15);
        }
        s->wobble[i] += wob * (uint32_t)(3 + i);
    }
}

/* Each sounding oscillator's two ratios (Q16), the same for every voice: the chord's note, and its detune (its place
 * in the spread, its walk and wobble). E399: made once a control tick, not once a voice (a division, a sine and a
 * table's ratio an oscillator a voice a tick were a quarter of the engine's time). */
typedef struct osc_ratios {
    uint32_t chord[OSCS], detune[OSCS];
    int n;
} osc_ratios;

static void ratios_of(const collage_state *s, osc_ratios *o)
{
    q15 last;
    const int n = sounding(s, &last);
    o->n = n;
    for (int i = 0; i < n; i++) {
        /* its place in the spread (-1 .. 1), the chord's note, its walk and wobble: cents to a ratio, 37.88 a cent */
        const int32_t pos = n > 1 ? ((2 * i - (n - 1)) * 32767) / (n - 1) : 0;
        int32_t cents256 = (((pos * s->spread) >> 15) * 50) >> 7; /* 1/256 cent: 50 cents at the ends, at most */
        cents256 += s->drift[i] + ((jim_sine_q15_at(s->wobble[i]) * ((s->energy * (10 * 256)) >> 15)) >> 15);
        o->detune[i] = (uint32_t)(65536 + ((cents256 * 38) >> 8));
        o->chord[i] = ratio_of(chords[s->chord][i]);
    }
}

static void voice_control(collage_state *s, voice *v, uint32_t frames, const osc_ratios *o)
{
    const unsigned slot = (unsigned)(v - s->voices);
    jim_voice *shared = &s->shared.voice[slot];
    const q31 amp = jim_voice_tick(&s->shared, slot);
    shared->moved = 0;
    const uint32_t base = shared->increment;
    const bool fresh = s->renorm || (base > v->normed ? base - v->normed : v->normed - base) > v->normed >> 6;
    for (int i = 0; i < o->n; i++) {
        v->inc[i] = mul_ratio(mul_ratio(base, o->chord[i]), o->detune[i]);
        if (fresh) {
            const jim_blep_norm norm = jim_blep_norm_for(v->inc[i]);
            v->recip[i] = (uint16_t)(norm.recip - 1);
            v->shift[i] = (uint8_t)norm.shift;
        }
    }
    if (fresh) {
        v->normed = base;
    }
    v->level_target = q31_mul_q15(amp, shared->velocity);
    v->level_step = frames == TICK ? (v->level_target - v->level) >> TICK_SHIFT
                                   : (v->level_target - v->level) / (int32_t)frames;
}

static void follow(collage_state *s, uint32_t mask);

static void control_tick(collage_state *s)
{
    const uint32_t started = jim_voices_tick(&s->shared);
    if (__builtin_expect(started != 0u, 0)) {
        follow(s, started); /* E349: a stolen voice's note, started after its fade */
    }
    wander(s);
    osc_ratios ratios;
    ratios.n = -1; /* made at the first voice that sounds: none at rest */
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
        if (ratios.n < 0) {
            ratios_of(s, &ratios);
        }
        voice_control(s, v, TICK, &ratios);
    }
    s->renorm = false;
}

static void start(collage_state *s, unsigned slot)
{
    voice *v = &s->voices[slot];
    for (int i = 0; i < OSCS; i++) {
        v->phase[i] = (uint32_t)(slot * 7u + (unsigned)i) * 0x1F3A5C47u; /* spread out, the same every time */
    }
    v->normed = 0;
    v->level = 0;
    v->active = true;
}

static void follow(collage_state *s, uint32_t mask)
{
    osc_ratios ratios;
    ratios.n = -1; /* made at the first voice that starts */
    for (unsigned i = 0; mask; i++, mask >>= 1) {
        if ((mask & 1u) && (jim_voice_take(&s->shared, i) & JIM_VOICE_STARTED)) {
            start(s, i);
            const bool keep = s->renorm;
            s->renorm = true; /* its norms afresh */
            if (ratios.n < 0) {
                ratios_of(s, &ratios);
            }
            voice_control(s, &s->voices[i], TICK - s->tick_pos, &ratios);
            s->renorm = keep;
        }
    }
}

/* The channel's expression (T2), as the core has it now (the expression service, jim/module.h): taken
 * when its serial moved. A call of its own, so handle_event() carries only the check. */
static __attribute__((noinline)) void restyle(collage_state *s)
{
    follow(s, JIM_EXPRESSION_FOLLOW(&s->shared, s->style.state));
}

static void handle_event(void *state, const jim_event *event)
{
    collage_state *s = state;
    if (jim_expression_changed(&s->style)) {
        restyle(s);
    }
    switch (event->type) {
    case JIM_EVENT_NOTE_ON:
        follow(s, jim_voices_note_on_id(&s->shared, event->note, event->velocity, JIM_NOTE_ID(event)));
        break;
    case JIM_EVENT_NOTE_OFF: follow(s, jim_voices_note_off_id(&s->shared, event->note, JIM_NOTE_ID(event))); break;
    case JIM_EVENT_PARAM: set_param(s, event->param, event->value); break;
    case JIM_EVENT_EXPRESSION: /* a note's own bend and pressure (E314, E326): the shared voices play both */
        jim_voices_express(&s->shared, event->velocity, event->note, event->param, event->value);
        follow(s, 0);
        break;
    case JIM_EVENT_BEND: jim_voices_bend(&s->shared, event->value); break;
    case JIM_EVENT_STOP: follow(s, jim_voices_stop(&s->shared)); break;
    default: break;
    }
}

/* q31_mul_q15(a, b) for a b that is never Q15_MIN (a pan, a mix, a level of 0 .. 32767): the same sum without its
 * one saturating case's test (tests/test_engine_collage.c holds the output's hash). */
static inline q31 scale(q31 a, int32_t b)
{
    const int32_t hi = a >> 16, lo = (int32_t)((uint32_t)a & 0xFFFFu);
    return (q31)((uint32_t)(hi * b) * 2u + (uint32_t)((lo * b + (1 << 14)) >> 15));
}

/* The wave by the moves: a sine; sine to saw; a saw (the default); saw to square (polyBLEP). */
enum { WAVE_SINE, WAVE_SINE_SAW, WAVE_SAW, WAVE_SAW_SQUARE };

/* One oscillator over a span, added into the voice's two sums at its place in the stereo field (a quarter scale, eight
 * can't overflow). E399: an oscillator at a time, its phase, increment, norm and pans in registers and its wave chosen
 * once, not once a sample; `kind` is a constant where it is called, so each wave's loop is its own. The sample is
 * 16 bits (+-1 as Q15) and each pan one 16 x 16 multiply, where it was a Q31 sample and two 32 x 16 multiplies of
 * two products each: the oscillator's own noise floor is 96 dB down (the output was 20 to 30 times the cycles for
 * bits below that). A fading oscillator's level is in its pans. The sums are plain adds. */
JIM_INLINE void render_osc(voice *v, int i, int kind, q15 morph, q15 pan_l, q15 pan_r, q31 *restrict l,
                           q31 *restrict r, uint32_t frames)
{
    const jim_blep_norm norm = { v->shift[i], (int32_t)v->recip[i] + 1 };
    const uint32_t inc = v->inc[i];
    jim_phase p = v->phase[i];
    for (uint32_t f = 0; f < frames; f++, p += inc) {
        if (kind == WAVE_SINE || kind == WAVE_SAW) { /* 16 bits: the pans by 16 x 16 */
            const int16_t x = kind == WAVE_SINE ? jim_sine_q15_at(p) : (int16_t)(jim_blep_saw(p, inc, norm) >> 16);
            l[f] += (x * pan_l) >> 2;
            r[f] += (x * pan_r) >> 2;
        } else { /* 17 bits at most (a difference of two): 32-bit products, each under 2^31 */
            const int32_t saw = jim_blep_saw(p, inc, norm) >> 16;
            int32_t x;
            if (kind == WAVE_SINE_SAW) {
                const int32_t sine = jim_sine_q15_at(p);
                x = sine + (((saw - sine) * morph) >> 15);
            } else {
                x = saw - (((jim_blep_saw(p + HALF_CYCLE, inc, norm) >> 16) * morph) >> 15);
            }
            l[f] += (x * pan_l) >> 2;
            r[f] += (x * pan_r) >> 2;
        }
    }
    v->phase[i] = p;
}

static void render_oscs(const collage_state *s, voice *v, int kind, q15 morph, int n, bool fading, q15 last,
                        q31 *restrict l, q31 *restrict r, uint32_t frames)
{
    for (int i = 0; i < n; i++) {
        q15 pan_l = s->pan_l[i], pan_r = s->pan_r[i];
        if (fading && i == n - 1) { /* the last one, fading in */
            pan_l = (q15)((pan_l * last) >> 15);
            pan_r = (q15)((pan_r * last) >> 15);
        }
        render_osc(v, i, kind, morph, pan_l, pan_r, l, r, frames);
    }
}

/* One voice: its oscillators summed (render_osc), the mix brought back by 1 / sqrt(n), its level; the brightness's
 * low-pass is on the whole output (process()). A span is a control tick at most (TICK frames). */
static void render_voice(const collage_state *s, voice *v, q31 *restrict left, q31 *restrict right, uint32_t frames)
{
    q15 last;
    const int n = sounding(s, &last);
    const bool fading = last && 1 + ((s->count * 7) >> 15) < OSCS;
    const q15 mix = (q15)thin[n], moves = s->moves;
    q31 l[TICK], r[TICK];
    for (uint32_t f = 0; f < frames; f++) {
        l[f] = 0;
        r[f] = 0;
    }
    /* a constant kind a call: the compiler makes each wave's loop (what wave() chose a sample at a time) */
    if (!moves) {
        render_oscs(s, v, WAVE_SINE, 0, n, fading, last, l, r, frames);
    } else if (moves < 16383) {
        render_oscs(s, v, WAVE_SINE_SAW, (q15)(moves * 2), n, fading, last, l, r, frames);
    } else if (moves <= 16384) {
        /* the middle: the saw alone. 16384 is the same sample as either side's formula; 16383 is what the core sends
         * for the middle step (50 of 100: E399), where the sine's share is 1 / 32768: 90 dB down, and the whole
         * sine-and-saw loop to make it */
        render_oscs(s, v, WAVE_SAW, 0, n, fading, last, l, r, frames);
    } else {
        render_oscs(s, v, WAVE_SAW_SQUARE, (q15)((moves - 16384) * 2), n, fading, last, l, r, frames);
    }
    q31 level = v->level;
    const q31 step = v->level_step;
    for (uint32_t f = 0; f < frames; f++, level += step) {
        /* back from a quarter: times 4, times the voice's 0.25 */
        left[f] = q31_add_sat(left[f], q31_mul_q31(scale(l[f], mix), level));
        right[f] = q31_add_sat(right[f], q31_mul_q31(scale(r[f], mix), level));
    }
    v->level = level;
}

static uint32_t log2_q8(uint32_t x)
{
    if (x < 2u) {
        return 0;
    }
    uint32_t e = 0;
    while (x >> (e + 1u)) {
        e++;
    }
    const uint32_t frac = e >= 8u ? (x >> (e - 8u)) & 255u : (x << (8u - e)) & 255u;
    return (e << 8) + frac;
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    (void)in_left;
    (void)in_right;
    collage_state *s = state;
    if (jim_expression_changed(&s->style)) {
        /* the settings only (a shallow call: process()'s stack is counted): what a change leaves for the voices (a
         * play mode changed lets them all go, a unison voice moved) is theirs at the next control tick, and the news
         * is still there for the next event's follow() */
        (void)JIM_EXPRESSION_FOLLOW(&s->shared, s->style.state);
    }
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = 0;
        right[n] = 0;
    }
    uint32_t done = 0;
    while (done < frames) {
        uint32_t span = TICK - s->tick_pos;
        span = span > frames - done ? frames - done : span;
        for (size_t i = 0; i < VOICES; i++) {
            if (s->voices[i].active) {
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
    q31 lp_l = s->lp_l, lp_r = s->lp_r; /* the brightness */
    for (uint32_t n = 0; n < frames; n++) {
        lp_l += q31_mul_q15(left[n] - lp_l, s->lp);
        lp_r += q31_mul_q15(right[n] - lp_r, s->lp);
        left[n] = lp_l;
        right[n] = lp_r;
    }
    s->lp_l = lp_l;
    s->lp_r = lp_r;
    if (frames) { /* what is heard, for the screen: the level, smoothed over about 0.2 s */
        uint32_t sum = 0;
        for (uint32_t n = 0; n < frames; n++) {
            const int32_t mono = (left[n] >> 1) + (right[n] >> 1);
            sum += (uint32_t)((mono < 0 ? -mono : mono) >> 16);
        }
        const int32_t level = (int32_t)(sum / frames), k = (int32_t)frames * 7;
        s->heard_x += ((((level << 8) - s->heard_x) >> 4) * k) >> 12;
        s->beat += frames * (23251u + (uint32_t)((46502 * s->energy) >> 15));
    }
}

/* ---- The screen (screen.c draws it). ---- */

static JIM_COLD void draw(const void *state, const struct jim_canvas *canvas)
{
    const collage_state *s = state;
    int32_t loud = (((int32_t)log2_q8((uint32_t)(s->heard_x >> 8)) - 1541) * 51) >> 8;
    loud = loud < 0 ? 0 : loud > 256 ? 256 : loud;
    const collage_picture p = { s->count, s->spread, s->moves, s->energy, loud, s->beat };
    collage_draw_picture(&p, canvas);
    const jim_rect a = jim_ui_safe();
    q15 last;
    const char count[2] = { (char)('0' + sounding(s, &last)), 0 };
    jim_ui_note("collage.photos", count, a.x0, a.y0, a.x1 - a.x0, 136 - a.y0);
}

static JIM_COLD int animating(const void *state)
{
    const collage_state *s = state;
    for (size_t i = 0; i < VOICES; i++) {
        if (s->voices[i].active) {
            return 1;
        }
    }
    return (s->heard_x >> 8) > 32;
}

static const char *const notes[JIM_HELP_LINES] = {
    "up to eight oscillators a note",
    "energy: each one drifts on its own",
};

const jim_module jim_engine_collage = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = "org.jimos.collage",
    .name = "collage",
    .state_size = sizeof(collage_state),
    .state_align = _Alignof(collage_state),
    .params = {
        { "count", 14043 },
        { "spread", 9830 },
        { "moves", 16384 },
        { "energy", 6554 },
        { "width", 16384 },
        { "chord", 0 },
        { "brightness", 26214 },
        { "drift rate", 9830 },
    },
    .choices = { [PARAM_CHORD] = chord_names },
    .help = { notes[0], notes[1] },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .draw = draw,
    .animating = animating,
};
