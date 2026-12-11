/*
 * Sink: a hard-sync synth.
 *
 * Per voice, a master oscillator at the note's pitch and a slave above it: every time the master starts a cycle it
 * restarts the slave, wherever the slave was. The slave's pitch (the sync) sets which of the master's harmonics ring
 * out; swept, it gives the tearing, vocal sync sound. A sweep envelope can push the slave up at each note and let it
 * fall back (the classic sync lead), and the master itself can be mixed in under it.
 *
 * Parameters:
 *   sync       the slave's pitch above the master, 0 to 36 semitones
 *   shape      the slave's wave, saw to triangle
 *   bright     a state-variable low-pass after the oscillators, half keyboard tracking
 *   sweep      how far the sweep envelope pushes the slave at a note, 0 to 36 semitones more
 *   (shift) decay      how long the sweep takes to fall back, 20 ms to 2 s
 *   (shift) master     the master oscillator (a saw) mixed in under the slave
 *   (shift) resonance  the low-pass's
 * Eight voices; the shared voice (jim/dsp/voice.h; the expression service) plays them: the amp envelope, play mode, glide,
 * unison and bend are the host's voice bank (T2).
 *
 * Band-limiting: the slave's own wrap and the restart are both steps in the wave, at a point between two samples. Each
 * is smoothed with the two-sample polyBLEP (jim/dsp/osc_blep.h): with d the time since the step in samples (0..1) and
 * H its height, the sample after the step gets -H/2 (1 - d)^2 and the one before it +H/2 d^2. The sample before has
 * already been computed when the step is found, so the slave runs one sample late: each sample's value waits a sample
 * for its correction. The step at a restart is the wave at 0 less the wave where the slave was; the restart's time
 * comes from the master's phase past its wrap, the slave's from its own, each divided by the increment with the
 * polyBLEP's reciprocal (jim_blep_norm). A slave that wraps and is restarted in the same sample gets both steps.
 *
 * Control rate as Gears: every TICK frames on an absolute grid the envelopes, pitches and filter are updated and each
 * gain ramps linearly to the next tick's, so the output doesn't depend on how the host splits blocks.
 */
#include "jim/engines/sink.h"

#include <stdbool.h>
#include <stddef.h>

#include "jim/dsp/env.h"
#include "jim/dsp/osc_blep.h"
#include "jim/dsp/osc_sine.h"
#include "jim/dsp/pitch.h"
#include "jim/dsp/svf.h"
#include "jim/dsp/voice.h"
#include "jim/gfx.h"
#include "jim/ui.h"
#include "screen.h"

#define VOICES JIM_VOICES
#define TICK JIM_VOICE_TICK
#define TICK_SHIFT 5
#define VOICE_GAIN ((q15)11469) /* 0.35 a voice, as Gears */
#define SYNC_SPAN (36 * 256)    /* the sync's and the sweep's ranges, 1/256 semitone */
#define SYNC_TOP (60 * 256)     /* the slave at most five octaves over the master */

enum { PARAM_SYNC, PARAM_SHAPE, PARAM_BRIGHT, PARAM_SWEEP, PARAM_DECAY, PARAM_MASTER, PARAM_RESONANCE };

/* The sweep's decay, 20 ms to 2 s in nine steps a factor of 100^(1/8) apart: exp(-1 / (tau * 1378.125)) * 2^31 (a
 * tick is 32 frames). */
static const int32_t decay_table[9] = { 2070966862, 2104113744, 2122986119, 2133673097, 2139706441,
                                        2143106731, 2145021228, 2146098580, 2146704657 };

typedef struct voice {
    /* Audio rate. */
    jim_phase master, slave;
    uint32_t master_inc, slave_inc;
    jim_blep_norm master_norm, slave_norm;
    uint32_t master_normed, slave_normed;
    q31 held;               /* the slave's last sample, waiting for its correction (one sample late) */
    jim_svf filter;
    jim_svf_coefs coefs;
    q31 level, level_step, level_target;
    q31 gain_l, gain_r;
    /* Control rate. */
    jim_adsr sweep;         /* the sweep envelope */
    int32_t offset;         /* the slave over the master now, 1/256 semitone (the screen shows it) */
    bool active;
} voice;

typedef struct sink_state {
    voice voices[VOICES];
    jim_voices shared;
    jim_expression_reader style; /* the channel's expression, the core's (T2): read, E283 */
    uint32_t tick_pos;
    int32_t sync;           /* 1/256 semitone */
    int32_t sweep_amount;   /* 1/256 semitone at the envelope's top */
    q15 shape;              /* 0 saw .. Q15_MAX triangle */
    q15 master_level;
    int32_t bright;         /* the low-pass's pitch, 1/256 semitone */
    q31 damping;
    jim_adsr_shape sweep_shape;
    q31 dc_x[2], dc_y[2];   /* the offset taken out of the output: each side's last input and output */
    /* The screen's (screen.h). */
    q15 param[JIM_PARAM_COUNT]; /* as set, for the picture */
    sink_view *view;        /* in big memory: the state stays in the synth's fast share; null: none */
    q31 centre[TICK]; /* E200: process()'s mono sum, here and not on the stack (the audio interrupt's, 4 KB) */
    jim_voices_expression expression; /* E326: the notes' own bend, pressure and timbre (per-note expression) */
} sink_state;

/* table[0..8] at v = 0..Q15_MAX, a line between neighbours. */
static int32_t lerp9(const int32_t *table, int32_t v)
{
    const int32_t at = v * 8, i = at >> 15 >= 8 ? 7 : at >> 15, f = at - (i << 15);
    const int32_t d = table[i + 1] - table[i];
    return table[i] + (d >> 15) * f + (((d & 32767) * f) >> 15);
}

static void set_param(sink_state *s, uint8_t index, q15 value)
{
    const int32_t v = value < 0 ? 0 : value;
    if (index < JIM_PARAM_COUNT) {
        s->param[index] = (q15)v;
    }
    switch (index) {
    case PARAM_SYNC: s->sync = (v * SYNC_SPAN) >> 15; break;
    case PARAM_SHAPE: s->shape = (q15)v; break;
    case PARAM_BRIGHT: s->bright = (36 << 8) + ((v * (96 << 8)) >> 15); break; /* notes 36 .. 132 */
    case PARAM_SWEEP: s->sweep_amount = (v * SYNC_SPAN) >> 15; break;
    case PARAM_DECAY: s->sweep_shape.decay_coef = s->sweep_shape.release_coef = lerp9(decay_table, v); break;
    case PARAM_MASTER: s->master_level = (q15)v; break;
    case PARAM_RESONANCE: s->damping = jim_svf_damping((q15)((v * 7) >> 3)); break; /* short of ringing on its own */
    default: break;
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    sink_state *s = state;
    if (config && config->bulk && config->bulk_bytes >= sizeof(sink_view)) {
        s->view = config->bulk;
    }
    /* The sweep: up at once (2 ms), down over the decay to nothing; it ends where it began, so a release changes
     * nothing (the release's constant is the decay's, set with it). */
    s->sweep_shape = (jim_adsr_shape){ .attack_step = 779132390, .decay_coef = 0, .sustain = 0, .release_coef = 0 };
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        set_param(s, i, jim_engine_sink.params[i].initial);
    }
    jim_voices_init(&s->shared);
    jim_voices_expressive(&s->shared, &s->expression); /* E326 */
    jim_expression_open(&s->style, config ? config->expression : 0);
}

/* A norm kept within 1/64 of its increment (as Gears: remade only when the increment has moved more than that). */
static void renorm(uint32_t increment, uint32_t *normed, jim_blep_norm *norm)
{
    const uint32_t moved = increment > *normed ? increment - *normed : *normed - increment;
    if (moved > *normed >> 6) {
        *norm = jim_blep_norm_for(increment);
        *normed = increment;
    }
}

/* The two oscillators' increments: the master the shared voice's (glide, bend and unison in it), the slave the sync
 * and the sweep above it. */
static void tune(sink_state *s, voice *v, jim_voice *shared, q31 sweep)
{
    v->master_inc = shared->increment;
    int32_t offset = s->sync + (((sweep >> 16) * s->sweep_amount) >> 15);
    offset = offset > SYNC_TOP ? SYNC_TOP : offset;
    v->offset = offset;
    uint32_t slave = jim_pitch_increment(shared->at + offset);
    slave = slave < v->master_inc ? v->master_inc : slave; /* at the pitch table's top: never below the master */
    v->slave_inc = slave;
    renorm(v->master_inc, &v->master_normed, &v->master_norm);
    renorm(v->slave_inc, &v->slave_normed, &v->slave_norm);
    shared->moved = 0;
}

static void voice_control(sink_state *s, voice *v, uint32_t frames)
{
    const unsigned slot = (unsigned)(v - s->voices);
    jim_voice *shared = &s->shared.voice[slot];
    const q31 amp = jim_voice_tick(&s->shared, slot);
    const q31 sweep = jim_adsr_tick(&v->sweep, &s->sweep_shape);
    tune(s, v, shared, sweep);
    v->coefs = jim_svf_design(s->bright + ((int32_t)shared->note - 60) * 128, s->damping);
    v->level_target = q31_mul_q15(amp, shared->velocity);
    const jim_phase pan = (uint32_t)(shared->pan + 32768) << 14; /* centred but in unison */
    v->gain_l = q31_mul_q15((q31)jim_sine_q15_at(pan + 0x40000000u) << 16, VOICE_GAIN);
    v->gain_r = q31_mul_q15((q31)jim_sine_q15_at(pan) << 16, VOICE_GAIN);
    v->level_step = frames == TICK ? (v->level_target - v->level) >> TICK_SHIFT
                                   : (v->level_target - v->level) / (int32_t)frames;
}

static void follow(sink_state *s, uint32_t mask);

static void control_tick(sink_state *s)
{
    const uint32_t started = jim_voices_tick(&s->shared);
    if (__builtin_expect(started != 0u, 0)) {
        follow(s, started); /* E349: a stolen voice's note, started after its fade */
    }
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

static void start(sink_state *s, unsigned slot)
{
    voice *v = &s->voices[slot];
    v->master_normed = v->slave_normed = 0;
    v->master = 0;
    v->slave = 0;
    v->held = 0;
    v->filter = (jim_svf){ 0, 0 };
    v->sweep = (jim_adsr){ 0, JIM_ADSR_IDLE };
    v->level = 0;
    v->active = true;
}

static void follow(sink_state *s, uint32_t mask)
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
            jim_adsr_gate_on(&v->sweep);
        }
        if (news & JIM_VOICE_STARTED) {
            voice_control(s, v, TICK - s->tick_pos);
        }
    }
    for (unsigned i = 0; i < VOICES; i++) {
        if (s->voices[i].active && s->shared.voice[i].moved) {
            tune(s, &s->voices[i], &s->shared.voice[i], s->voices[i].sweep.level);
        }
    }
}

/* The channel's expression (T2), as the core has it now (the expression service, jim/module.h): taken
 * when its serial moved. A call of its own, so handle_event() carries only the check. */
static __attribute__((noinline)) void restyle(sink_state *s)
{
    follow(s, JIM_EXPRESSION_FOLLOW(&s->shared, s->style.state));
}

static void handle_event(void *state, const jim_event *event)
{
    sink_state *s = state;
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

/* The slave's wave at `phase`, +-0.25: saw (rising from -0.25) to triangle (falling from +0.25 to -0.25 at half a
 * cycle and back), a line between them. Piecewise linear, so the screen can draw it exactly. */
JIM_INLINE q31 wave(jim_phase phase, q15 shape)
{
    const int32_t saw = (int32_t)(phase ^ 0x80000000u);      /* -1 .. 1 */
    const int32_t mag = saw ^ (saw >> 31);                   /* |saw|, 0 .. 1 */
    const int32_t saw_q = saw >> 2, tri_q = (mag >> 1) - (1 << 29);
    return saw_q + q31_mul_q15(tri_q - saw_q, shape);
}

/* Q15 of x / increment, for x below the increment (the polyBLEP's reciprocal). */
JIM_INLINE int32_t fraction(uint32_t x, jim_blep_norm norm)
{
    const int32_t f = (int32_t)(((x >> norm.shift) * (uint32_t)norm.recip) >> 15);
    return f > Q15_MAX ? Q15_MAX : f;
}

/* A step of height 2h (h is half the step), d Q15 samples ago: its corrections to this sample and the one before. */
JIM_INLINE void step_at(q31 h, int32_t d, q31 *now, q31 *before)
{
    const q15 after = (q15)(Q15_MAX - d);
    *now -= q31_mul_q31(h, q15_mul_q31(after, after));
    *before += q31_mul_q31(h, q15_mul_q31((q15)d, (q15)d));
}

static void render_voice(const sink_state *s, voice *v, q31 *restrict centre, q31 *restrict left, q31 *restrict right,
                         uint32_t frames)
{
    q31 buffer[TICK];
    /* Pass 1: the oscillators, one sample late. */
    {
        jim_phase pm = v->master, ps = v->slave;
        const uint32_t im = v->master_inc, is = v->slave_inc;
        const jim_blep_norm nm = v->master_norm, ns = v->slave_norm;
        const q15 shape = s->shape, master_level = s->master_level;
        /* the slave's own wrap: the saw's part drops by 0.5 (half: 0.25) */
        const q31 wrap_half = -q31_mul_q15(1 << 29, (q15)(Q15_MAX - shape));
        const q31 at_zero = wave(0, shape);
        q31 held = v->held;
        for (uint32_t n = 0; n < frames; n++) {
            q31 now_fix = 0, before_fix = 0;
            const jim_phase ps_old = ps;
            pm += im;
            if (__builtin_expect(pm < im, 0)) { /* the master wrapped: restart the slave */
                const int32_t dm = fraction(pm, nm);
                const jim_phase pre = ps_old + (is - (is >> 15) * (uint32_t)dm); /* where the slave got to */
                if (pre < ps_old) { /* it wrapped on its own first */
                    const int32_t dn = dm + fraction(pre, ns);
                    step_at(wrap_half, dn > Q15_MAX ? Q15_MAX : dn, &now_fix, &before_fix);
                }
                step_at((at_zero >> 1) - (wave(pre, shape) >> 1), dm, &now_fix, &before_fix);
                ps = (is >> 15) * (uint32_t)dm;
            } else {
                ps = ps_old + is;
                if (__builtin_expect(ps < ps_old, 0)) {
                    step_at(wrap_half, fraction(ps, ns), &now_fix, &before_fix);
                }
            }
            q31 now = wave(ps, shape) + now_fix;
            if (master_level) {
                now += q31_mul_q15(jim_blep_saw(pm, im, nm) >> 2, master_level);
            }
            buffer[n] = held + before_fix;
            held = now;
        }
        v->master = pm;
        v->slave = ps;
        v->held = held;
    }
    /* Pass 2: the level (ramped) and the low-pass, in place. */
    {
        jim_svf filter = v->filter;
        const jim_svf_coefs coefs = v->coefs;
        q31 level = v->level;
        const q31 step = v->level_step;
        for (uint32_t n = 0; n < frames; n++, level += step) {
            buffer[n] = jim_svf_lowpass(&filter, &coefs, q31_mul_q31(buffer[n], level));
        }
        v->filter = filter;
        v->level = level;
    }
    /* Pass 3: into the output. A voice in the centre (all but unison's) goes into `centre`, added to both sides once
     * for every voice there: one product a sample, not two. */
    {
        const q31 gain_l = v->gain_l, gain_r = v->gain_r;
        if (gain_l == gain_r) {
            for (uint32_t n = 0; n < frames; n++) {
                centre[n] = q31_add_sat(centre[n], q31_mul_q31(buffer[n], gain_l));
            }
        } else {
            for (uint32_t n = 0; n < frames; n++) {
                left[n] = q31_add_sat(left[n], q31_mul_q31(buffer[n], gain_l));
                right[n] = q31_add_sat(right[n], q31_mul_q31(buffer[n], gain_r));
            }
        }
    }
}

/* log2 of x in Q8 (Gears' E178). */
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

/* How loud, 0..256: -54 dB to -24 dB of the smoothed level (Gears', Toad's). */
static int32_t loudness(int32_t heard_x)
{
    const int32_t loud = (((int32_t)log2_q8((uint32_t)(heard_x >> 8)) - 1541) * 51) >> 8;
    return loud < 0 ? 0 : loud > 256 ? 256 : loud;
}

/* What is heard, for the screen (docs/drawing.md, style 8): the level smoothed over about 0.2 s, the loudest voice's
 * slave pitch over the master and its sweep, faster (about 50 ms: the sweep is quick). */
static void follow_sound(sink_state *s, const q31 *left, const q31 *right, uint32_t frames)
{
    sink_view *view = s->view;
    uint32_t sum = 0;
    for (uint32_t n = 0; n < frames; n++) {
        const int32_t mono = (left[n] >> 1) + (right[n] >> 1);
        sum += (uint32_t)((mono < 0 ? -mono : mono) >> 16);
    }
    int32_t offset = s->sync;
    q31 loudest = 0;
    for (size_t i = 0; i < VOICES; i++) {
        if (s->voices[i].active && s->voices[i].level > loudest) {
            loudest = s->voices[i].level;
            offset = s->voices[i].offset;
        }
    }
    const int32_t level = (int32_t)(sum / frames), k = (int32_t)frames * 7;
    view->heard_x += ((((level << 8) - view->heard_x) >> 4) * k) >> 12;
    view->offset_x += ((((offset << 8) - view->offset_x) >> 4) * (k << 2)) >> 12;
    view->clock += frames;
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    (void)in_left; /* a synth: no input (ADR 0007) */
    (void)in_right;
    sink_state *s = state;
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
        q31 *const centre = s->centre;
        for (uint32_t n = 0; n < span; n++) {
            centre[n] = 0;
        }
        for (size_t i = 0; i < VOICES; i++) {
            if (s->voices[i].active) {
                render_voice(s, &s->voices[i], centre, left + done, right + done, span);
            }
        }
        for (uint32_t n = 0; n < span; n++) {
            left[done + n] = q31_add_sat(left[done + n], centre[n]);
            right[done + n] = q31_add_sat(right[done + n], centre[n]);
        }
        done += span;
        s->tick_pos += span;
        if (s->tick_pos == TICK) {
            s->tick_pos = 0;
            control_tick(s);
        }
    }
    /* A synced wave cut off part way through its cycle isn't centred: the output's offset is taken out by a one-pole
     * high-pass, y = x - x1 + y1 - y1 / 2^9, its corner about 14 Hz. */
    for (int side = 0; side < 2; side++) {
        q31 *out = side ? right : left;
        q31 x1 = s->dc_x[side], y1 = s->dc_y[side];
        for (uint32_t n = 0; n < frames; n++) {
            const q31 x = out[n];
            y1 = q31_add_sat(q31_sub_sat(x, x1), y1 - (y1 >> 9));
            x1 = x;
            out[n] = y1;
        }
        s->dc_x[side] = x1;
        s->dc_y[side] = y1;
    }
    if (s->view && frames) {
        follow_sound(s, left, right, frames);
    }
}

/* ---- The screen (screen.c draws it). ---- */

static JIM_COLD void draw(const void *state, const struct jim_canvas *canvas)
{
    const sink_state *s = state;
    const sink_view *view = s->view;
    const int32_t loud = view ? loudness(view->heard_x) : 0;
    const sink_picture p = {
        .offset = view && loud > 0 ? view->offset_x >> 8 : s->sync, /* silent: the knob's */
        .shape = s->param[PARAM_SHAPE],
        .bright = s->param[PARAM_BRIGHT],
        .sweep = s->param[PARAM_SWEEP],
        .loud = loud,
        .scroll = view ? view->scroll : 0,
        .swirl = view ? view->swirl : 0,
        .clock = view ? view->clock : 0,
    };
    sink_draw_picture(&p, canvas);
    const jim_rect a = jim_ui_safe();
    jim_ui_note("sink.flowing", loud > 0 ? "yes" : "no", a.x0, a.y0, a.x1 - a.x0, SINK_ART_ROWS - a.y0);
}

/* Redrawn while it sounds, and while the sound dies away (the stream thins out). */
static JIM_COLD int animating(const void *state)
{
    const sink_state *s = state;
    for (size_t i = 0; i < VOICES; i++) {
        if (s->voices[i].active) {
            return 1;
        }
    }
    return s->view && (s->view->heard_x >> 8) > 32;
}

#define FALL_PERIOD 30 /* the master's period on screen, pixels (screen.c) */

/* Before each frame: the water falls and the swirl turns by the time heard since the last (docs/drawing.md, speed 7:
 * time, not frames), as fast as it is loud; the fall no faster than eight of the stream's ripples a second, so they
 * don't strobe (speed 9). */
static JIM_COLD void idle(void *state)
{
    sink_state *s = state;
    sink_view *view = s->view;
    if (!view) {
        return;
    }
    uint32_t dt = view->clock - view->seen;
    view->seen = view->clock;
    dt = dt > 4410u ? 4410u : dt;
    const int32_t loud = loudness(view->heard_x);
    if (!loud) {
        return;
    }
    const uint32_t ratio = sink_ratio_q16(view->offset_x >> 8);
    uint32_t speed = 2048u + (uint32_t)loud * 32u;                     /* pixels a second, Q8: 8 .. 40 */
    const uint32_t cap = (uint32_t)((8u * FALL_PERIOD * 256u * 65536u) / (ratio > 65536u ? ratio : 65536u));
    speed = speed > cap ? cap : speed;
    view->scroll += (dt * speed) / (JIM_SAMPLE_RATE * FALL_PERIOD / 256u); /* Q16 periods */
    /* the swirl: up to half a turn a second, with the sweep and the loudness */
    view->swirl += dt * (uint32_t)((((int32_t)s->param[PARAM_SWEEP] >> 7) * loud) >> 4) * 12u;
}

static const char *const notes[JIM_HELP_LINES] = {
    "the master restarts the slave",
    "sweep sync for the tearing sound",
};

const jim_module jim_engine_sink = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = "org.jimos.sink",
    .name = "sink",
    .state_size = sizeof(sink_state),
    .state_align = _Alignof(sink_state),
    .bulk_size = sizeof(sink_view), /* the screen's view: the state stays at the synth's share */
    .params = {
        { "sync", 12000 },
        { "shape", 0 },
        { "bright", 22000 },
        { "sweep", 9000 },
        { "decay", 14000 },
        { "master", 0 },
        { "resonance", 8000 },
        { 0, 0 },
    },
    .help = { notes[0], notes[1] },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .draw = draw,
    .animating = animating,
    .idle = idle,
};
