/*
 * Fabric: a wavetable synth (docs/further-reading/plans/engine-series.md). Five tables of eight frames (wavetable.c, built at init
 * into big memory); a voice reads two neighbouring frames and blends them, at a band limit for its pitch.
 *
 * Parameters (the series plan): table, position, tightness, spread; with shift: warp, drift, fold, width.
 *   table      grid, twist, zigzag, bands, braid (a choice)
 *   position   through the table's eight frames, blended between neighbours
 *   tightness  a phase bend: each cycle's first part run through faster and the rest slower (dull to bright)
 *   spread     two more oscillators a voice, detuned up to 25 cents either way, faded in
 *   warp       where the bend's knee sits in the cycle, early to late
 *   drift      the position swept up and down by itself, 0.15 times a second, this far
 *   fold       a wavefolder after the oscillators, gain 1 to 4
 *   width      the detuned oscillators spread left and right
 * Eight voices, the shared voice (the expression service). Control rate on Gears' absolute grid (TICK frames), so the
 * output doesn't depend on how blocks are split. Prototype (the owner: rapid): no presets. Its screen: screen.c.
 */
#include "jim/engines/fabric.h"

#include <stdbool.h>
#include <stddef.h>

#include "jim/dsp/osc_sine.h"
#include "jim/dsp/voice.h"
#include "jim/gfx.h"
#include "jim/ui.h"
#include "screen.h"
#include "wavetable.h"

#define VOICES JIM_VOICES
#define TICK JIM_VOICE_TICK
#define TICK_SHIFT 5
#define OSCS 3
#define VOICE_GAIN ((q15)9830) /* 0.3 a voice */
#define LIMIT 1753076000u      /* an increment times the top harmonic kept stays under this: 18 kHz */
#define DRIFT_STEP 466957u     /* 0.15 Hz a tick: 2^32 x 0.15 / 1378.125 */

enum { PARAM_TABLE, PARAM_POSITION, PARAM_TIGHT, PARAM_SPREAD, PARAM_WARP, PARAM_DRIFT, PARAM_FOLD, PARAM_WIDTH };

typedef struct voice {
    jim_phase phase[OSCS];
    uint32_t inc[OSCS];
    uint8_t level_index; /* the band limit read (fabric_level_top) */
    bool active;
    q31 level, level_step, level_target; /* the amp envelope times the velocity, ramped per sample */
    q15 pan_l, pan_r;
} voice;

typedef struct fabric_state {
    voice voices[VOICES];
    jim_voices shared;
    jim_expression_reader style; /* the channel's expression, the core's (T2): read, E283 */
    uint32_t tick_pos;
    const int16_t *tables; /* in big memory; null: none (silent) */
    uint8_t table;
    q15 position, tight, spread, warp, drift, fold, width;
    uint32_t frame_q16;    /* the frame read now, 0 .. 7 (Q16): the position, drifted */
    uint32_t drift_phase;
    uint32_t bend;         /* the knee, Q16 of a cycle */
    uint32_t k1, k2;       /* the bend's slopes before and after it, Q12 */
    q15 side_gain;         /* the detuned oscillators' level, and 1 / (1 + 2 x it) after */
    q15 norm;
    /* The screen's: what is heard (Gears' E178), and a clock for its motion. */
    uint32_t clock;
    int32_t heard_x, pitch_x;
    /* The cloth the loom on the screen weaves while it sounds: how much (Q16 pixels, wrapping), and what each of its
     * last rows was woven from (screen.h). */
    uint32_t woven;
    uint8_t row_loud[FABRIC_ROWS], row_pattern[FABRIC_ROWS];
    q31 dc_x[2], dc_y[2]; /* the output's DC blocker: the bend and the fold shift a wave's mean */
    jim_voices_expression expression; /* E326: the notes' own bend, pressure and timbre (per-note expression) */
} fabric_state;

static const char *const table_names[] = { "grid", "twist", "zigzag", "bands", "braid", 0 };

static void set_bend(fabric_state *s)
{
    /* the knee: 0.1 .. 0.9 of the cycle from warp, pulled from the middle as far as the tightness says */
    const int32_t knee = 6554 + ((s->warp * 52428) >> 15);                 /* Q16 */
    int32_t b = 32768 + (((knee - 32768) * s->tight) >> 15);
    b = b < 3277 ? 3277 : b > 62259 ? 62259 : b;
    s->bend = (uint32_t)b;
    s->k1 = (1u << 27) / (uint32_t)b;
    s->k2 = (1u << 27) / (65536u - (uint32_t)b);
}

static void set_param(fabric_state *s, uint8_t index, q15 value)
{
    const int32_t v = value < 0 ? 0 : value;
    switch (index) {
    case PARAM_TABLE: {
        int32_t t = (v * (FABRIC_TABLES - 1) + 16383) / 32767;
        s->table = (uint8_t)(t > FABRIC_TABLES - 1 ? FABRIC_TABLES - 1 : t);
        break;
    }
    case PARAM_POSITION: s->position = (q15)v; break;
    case PARAM_TIGHT: s->tight = (q15)v; set_bend(s); break;
    case PARAM_SPREAD:
        s->spread = (q15)v;
        s->side_gain = (q15)v;
        s->norm = (q15)((32767 * 32768) / (32768 + 2 * v));
        break;
    case PARAM_WARP: s->warp = (q15)v; set_bend(s); break;
    case PARAM_DRIFT: s->drift = (q15)v; break;
    case PARAM_FOLD: s->fold = (q15)v; break;
    case PARAM_WIDTH: s->width = (q15)v; break;
    default: break;
    }
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    fabric_state *s = state;
    jim_expression_open(&s->style, config ? config->expression : 0); /* first: `config` isn't kept past the tables */
    if (config && config->bulk && config->bulk_bytes >= FABRIC_TABLE_BYTES + FABRIC_WORK_BYTES) {
        int16_t *tables = config->bulk;
        fabric_build(tables, (int32_t *)(void *)((uint8_t *)config->bulk + FABRIC_TABLE_BYTES));
        s->tables = tables;
    }
    s->tight = 0;
    s->warp = 16384;
    for (uint8_t i = 0; i < JIM_PARAM_COUNT; i++) {
        set_param(s, i, jim_engine_fabric.params[i].initial);
    }
    jim_voices_init(&s->shared);
    jim_voices_expressive(&s->shared, &s->expression); /* E326 */
}

/* The frame read this tick: the position, swept by the drift (a triangle, up and down). */
static void move_frame(fabric_state *s)
{
    int32_t at = s->position;
    if (s->drift) {
        s->drift_phase += DRIFT_STEP;
        const int32_t tri = s->drift_phase < 0x80000000u ? (int32_t)(s->drift_phase >> 15) : (int32_t)(~s->drift_phase >> 15);
        at += ((tri - 32768) * s->drift) >> 15; /* -1 .. 1 of the drift */
        at = at < 0 ? 0 : at > Q15_MAX ? Q15_MAX : at;
    }
    s->frame_q16 = (uint32_t)at * (FABRIC_FRAMES - 1) * 2u; /* Q16 frames */
}

static void voice_control(fabric_state *s, voice *v, uint32_t frames)
{
    const unsigned slot = (unsigned)(v - s->voices);
    jim_voice *shared = &s->shared.voice[slot];
    const q31 amp = jim_voice_tick(&s->shared, slot);
    shared->moved = 0;
    const uint32_t inc = shared->increment;
    const uint32_t d = (uint32_t)((s->spread * 950) >> 15); /* 25 cents at most, Q16 */
    v->inc[0] = inc;
    v->inc[1] = inc + (inc >> 16) * d;
    v->inc[2] = inc - (inc >> 16) * d;
    /* the band limit: the bend runs part of the cycle faster, so its highest harmonic higher */
    const uint32_t k = s->k1 > s->k2 ? s->k1 : s->k2;
    const uint32_t fastest = (v->inc[1] >> 16) * k; /* the increment times k / 4096, over 16 */
    unsigned l = 0;
    while (l + 1 < FABRIC_LEVELS && fastest > (LIMIT / fabric_level_top[l]) >> 4) {
        l++;
    }
    v->level_index = (uint8_t)l;
    v->level_target = q31_mul_q15(amp, shared->velocity);
    /* every note in the centre (the owner, 2026-12-07), unison's voices in their spread (jim_voice's pan: 0 but
     * unison) */
    const jim_phase phase = (uint32_t)(shared->pan + 32768) << 14;
    v->pan_l = (q15)((jim_sine_q15_at(phase + 0x40000000u) * VOICE_GAIN) >> 15);
    v->pan_r = (q15)((jim_sine_q15_at(phase) * VOICE_GAIN) >> 15);
    v->level_step = frames == TICK ? (v->level_target - v->level) >> TICK_SHIFT
                                   : (v->level_target - v->level) / (int32_t)frames;
}

static void follow(fabric_state *s, uint32_t mask);

static void control_tick(fabric_state *s)
{
    const uint32_t started = jim_voices_tick(&s->shared);
    if (__builtin_expect(started != 0u, 0)) {
        follow(s, started); /* E349: a stolen voice's note, started after its fade */
    }
    move_frame(s);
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

static void start(fabric_state *s, unsigned slot)
{
    voice *v = &s->voices[slot];
    v->phase[0] = 0;
    v->phase[1] = slot << 27;
    v->phase[2] = slot << 28;
    v->level = 0;
    v->active = true;
}

static void follow(fabric_state *s, uint32_t mask)
{
    for (unsigned i = 0; mask; i++, mask >>= 1) {
        if ((mask & 1u) && (jim_voice_take(&s->shared, i) & JIM_VOICE_STARTED)) {
            start(s, i);
            voice_control(s, &s->voices[i], TICK - s->tick_pos);
        }
    }
}

/* The channel's expression (T2), as the core has it now (the expression service, jim/module.h): taken
 * when its serial moved. A call of its own, so handle_event() carries only the check. */
static __attribute__((noinline)) void restyle(fabric_state *s)
{
    follow(s, JIM_EXPRESSION_FOLLOW(&s->shared, s->style.state));
}

static void handle_event(void *state, const jim_event *event)
{
    fabric_state *s = state;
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

/* One oscillator's sample, Q15: the phase bent, then read from two frames, each between two samples, blended. */
static inline int32_t read(const int16_t *a, const int16_t *b, uint32_t ff, jim_phase p, uint32_t bend, uint32_t k1,
                           uint32_t k2, bool one)
{
    const uint32_t p16 = p >> 16;
    const uint32_t q = p16 < bend ? (p16 * k1) << 4 : 0x80000000u + (((p16 - bend) * k2) << 4);
    const uint32_t i = q >> 24, j = (i + 1u) & (FABRIC_LENGTH - 1u), fr = (q >> 8) & 0xFFFFu;
    const int32_t x = a[i] + (((a[j] - a[i]) * (int32_t)fr) >> 16);
    if (one) { /* ff is 0: the blend below gives x exactly */
        return x;
    }
    const int32_t y = b[i] + (((b[j] - b[i]) * (int32_t)fr) >> 16);
    return x + (((y - x) * (int32_t)ff) >> 16);
}

/* The fold: x times a gain of 1 .. 4 reflected back into full scale (a triangle), Q15. */
static inline int32_t fold(int32_t x, int32_t gain_q13)
{
    const uint32_t u = ((uint32_t)(((x * gain_q13) >> 13) + 32768)) & 0x1FFFFu; /* a period of four full scales */
    return u < 65536u ? (int32_t)u - 32768 : 98304 - (int32_t)u;
}

/* A voice's oscillators over a span, one at a time (its phase and step in registers, the two frames and the bend the
 * loop's only others), into the span's two sums. `one`: the position is on a frame exactly (ff is 0, as at the
 * initial position with no drift), so that frame alone is read: a constant where it is called, each its own loops. */
JIM_INLINE void render_oscs(const fabric_state *s, voice *v, const int16_t *a, const int16_t *b, uint32_t ff, bool one,
                            bool sides, int32_t *restrict l, int32_t *restrict r, uint32_t frames)
{
    const uint32_t bend = s->bend, k1 = s->k1, k2 = s->k2;
    jim_phase p = v->phase[0];
    uint32_t inc = v->inc[0];
    for (uint32_t n = 0; n < frames; n++, p += inc) {
        l[n] = read(a, b, ff, p, bend, k1, k2, one);
    }
    v->phase[0] = p;
    if (!sides) {
        return;
    }
    /* up leans left and down right as the width opens; centred, each at half its gain on both */
    const int32_t wide = (s->width * s->side_gain) >> 16; /* each side's lean, Q15 (half the width) */
    const int32_t near = ((s->side_gain >> 1) + wide) >> 1, far = ((s->side_gain >> 1) - wide) >> 1;
    const int32_t norm = s->norm;
    p = v->phase[1];
    inc = v->inc[1];
    for (uint32_t n = 0; n < frames; n++, p += inc) {
        const int32_t up = read(a, b, ff, p, bend, k1, k2, one), c = l[n] << 14;
        l[n] = c + up * near;
        r[n] = c + up * far;
    }
    v->phase[1] = p;
    p = v->phase[2];
    inc = v->inc[2];
    for (uint32_t n = 0; n < frames; n++, p += inc) {
        const int32_t down = read(a, b, ff, p, bend, k1, k2, one);
        l[n] = (((l[n] + down * far) >> 14) * norm) >> 15;
        r[n] = (((r[n] + down * near) >> 14) * norm) >> 15;
    }
    v->phase[2] = p;
}

/* E400: an oscillator at a time into the span's two sums, then the level and the output: the same arithmetic in the
 * same order as a frame at a time across the three (the hash in tests/ is unchanged), which ran 293 instructions a
 * frame with half its values kept on the stack. A span is a control tick at most (TICK frames). */
static void render_voice(const fabric_state *s, voice *v, q31 *restrict left, q31 *restrict right, uint32_t frames)
{
    uint32_t f0 = s->frame_q16 >> 16, ff = s->frame_q16 & 0xFFFFu;
    if (f0 >= FABRIC_FRAMES - 1) {
        f0 = FABRIC_FRAMES - 2;
        ff = 0xFFFFu;
    }
    const int16_t *a = fabric_frame(s->tables, s->table, (int)f0, v->level_index);
    const int16_t *b = fabric_frame(s->tables, s->table, (int)f0 + 1, v->level_index);
    const bool sides = s->spread > 0, folding = s->fold > 0;
    int32_t l[TICK], r[TICK];
    if (ff == 0) {
        render_oscs(s, v, a, b, 0, true, sides, l, r, frames);
    } else {
        render_oscs(s, v, a, b, ff, false, sides, l, r, frames);
    }
    const int32_t *restrict rr = sides ? r : l;
    if (folding) {
        const int32_t gain = 8192 + ((s->fold * 3) >> 2); /* Q13: 1 .. 4 */
        for (uint32_t n = 0; n < frames; n++) {
            const int32_t x = l[n], y = rr[n]; /* both read before either is written: rr may be l */
            l[n] = fold(x, gain);
            r[n] = fold(y, gain);
        }
        rr = r;
    }
    q31 level = v->level;
    const q31 step = v->level_step;
    const q15 gl = v->pan_l, gr = v->pan_r;
    for (uint32_t n = 0; n < frames; n++, level += step) {
        const q31 ql = q31_mul_q31((q31)(l[n] * gl) << 1, level), qr = q31_mul_q31((q31)(rr[n] * gr) << 1, level);
        left[n] = q31_add_sat(left[n], ql);
        right[n] = q31_add_sat(right[n], qr);
    }
    v->level = level;
}

/* log2 of x in Q8, x >= 1; 2^(x / 256) in Q8 for x 0..768 (Gears' two, E178). */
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

/* What is heard, for the screen (docs/drawing.md, style 8): the output's level and the voices' pitch weighted by
 * their levels, smoothed over about 0.2 s. */
static void follow_sound(fabric_state *s, const q31 *left, const q31 *right, uint32_t frames)
{
    uint32_t sum = 0;
    for (uint32_t n = 0; n < frames; n++) {
        const int32_t mono = (left[n] >> 1) + (right[n] >> 1);
        sum += (uint32_t)((mono < 0 ? -mono : mono) >> 16);
    }
    uint32_t weight = 0, weighted = 0;
    for (size_t i = 0; i < VOICES; i++) {
        if (s->voices[i].active) {
            const uint32_t w = (uint32_t)(s->voices[i].level >> 20);
            const uint32_t hz = ((s->voices[i].inc[0] >> 16) * JIM_SAMPLE_RATE) >> 16;
            weight += w;
            weighted += w * (hz > 20000u ? 20000u : hz);
        }
    }
    const int32_t level = (int32_t)(sum / frames), pitch = weight ? (int32_t)(weighted / weight) : s->pitch_x >> 8;
    const int32_t k = (int32_t)frames * 7;
    s->heard_x += ((((level << 8) - s->heard_x) >> 4) * k) >> 12;
    s->pitch_x += ((((pitch << 8) - s->pitch_x) >> 4) * k) >> 12;
    s->clock += frames;
    /* The loom weaves while it is heard, faster as it is louder (2.7 to 12 pixels a second); each new row keeps how
     * loud it was and its pattern: the table, moved along by the position and the pitch. */
    const int32_t heard = s->heard_x >> 8;
    if (heard > 64) {
        const uint32_t row = s->woven >> FABRIC_ROW_SHIFT;
        s->woven += frames * (4u + (uint32_t)(heard > 3584 ? 3584 : heard) / 256u);
        const uint32_t now = s->woven >> FABRIC_ROW_SHIFT;
        if (now != row) {
            const uint32_t loud = (uint32_t)heard >> 3;
            s->row_loud[now % FABRIC_ROWS] = (uint8_t)(loud > 255u ? 255u : loud);
            s->row_pattern[now % FABRIC_ROWS] =
                (uint8_t)(s->table | ((((s->frame_q16 >> 16) + ((uint32_t)s->pitch_x >> 14)) & 31u) << 3));
        }
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    (void)in_left;
    (void)in_right;
    fabric_state *s = state;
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
            if (s->voices[i].active && s->tables) {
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
    /* A high-pass at about 27 Hz (Gears' DC blocker, E154): y = x - x1 + y1 - y1 / 256. */
    for (int ch = 0; ch < 2; ch++) {
        q31 *out = ch ? right : left;
        q31 x1 = s->dc_x[ch], y1 = s->dc_y[ch];
        for (uint32_t n = 0; n < frames; n++) {
            const q31 x = out[n];
            y1 = q31_add_sat(q31_sub_sat(x, x1), y1 - (y1 >> 8));
            x1 = x;
            out[n] = y1;
        }
        s->dc_x[ch] = x1;
        s->dc_y[ch] = y1;
    }
    if (frames) {
        follow_sound(s, left, right, frames);
    }
}

/* ---- The screen (screen.c draws it). ---- */

static JIM_COLD void draw(const void *state, const struct jim_canvas *canvas)
{
    const fabric_state *s = state;
    int32_t heard = (int32_t)log2_q8((uint32_t)(s->heard_x >> 8));
    heard = ((heard - 1541) * 51) >> 8; /* -54 dB .. -24 dB: 0 .. 256 */
    const fabric_picture p = {
        .table = s->table,
        .frame_q16 = s->frame_q16,
        .tight = s->tight,
        .spread = s->spread,
        .warp = s->warp,
        .fold = s->fold,
        .width = s->width,
        .loud = heard < 0 ? 0 : heard > 256 ? 256 : heard,
        .pitch = s->pitch_x >> 8,
        .clock = s->clock,
        .woven = s->woven,
        .row_loud = s->row_loud,
        .row_pattern = s->row_pattern,
    };
    fabric_draw_picture(&p, canvas);
    const jim_rect a = jim_ui_safe();
    jim_ui_note("fabric.table", table_names[s->table], a.x0, a.y0, a.x1 - a.x0, 136 - a.y0);
}

static JIM_COLD int animating(const void *state)
{
    const fabric_state *s = state;
    for (size_t i = 0; i < VOICES; i++) {
        if (s->voices[i].active) {
            return 1;
        }
    }
    return (s->heard_x >> 8) > 64 || s->drift > 0; /* strings still ringing; a drifting weave creeps */
}

static const char *const notes[JIM_HELP_LINES] = {
    "five tables, eight frames each",
    "tightness bends each cycle",
};

const jim_module jim_engine_fabric = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = "org.jimos.fabric",
    .name = "fabric",
    .state_size = sizeof(fabric_state),
    .state_align = _Alignof(fabric_state),
    .bulk_size = FABRIC_TABLE_BYTES + FABRIC_WORK_BYTES,
    .params = {
        { "table", 0 },
        { "position", 0 },
        { "tightness", 6554 },
        { "spread", 6554 },
        { "warp", 16384 },
        { "drift", 0 },
        { "fold", 0 },
        { "width", 16384 },
    },
    .choices = { [PARAM_TABLE] = table_names },
    .help = { notes[0], notes[1] },
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .draw = draw,
    .animating = animating,
};
