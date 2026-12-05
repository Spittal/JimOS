/*
 * The sampler (M5, docs/plans/m5-sampler.md; the OP-1 guide v2.2's synth sampler, pp. 13-14, and sampling, pp. 37-38).
 *
 *   memory   bulk: the recording, 16-bit mono (12 s and a guard sample), then a peak byte per 256 frames (drawing)
 *   voices   eight; a note plays the region from start to end (from end to start, reversed) at 2^((note - 60 + tune)
 *            / 12), through the shared reader (jim/dsp/sample.h); a free voice, else the oldest
 *   envelope until the Voice lane's lands: 2 ms up, held, 60 ms down from the key's release (no clicks); a region
 *            played once also fades over its last 64 output frames, so its end never clicks
 *   mix      each voice at half scale (velocity 127: 0.5), the sum through the drumsynth's soft knee (unity for one
 *            voice's ordinary levels; several together saturate smoothly)
 *   sampling the mic key or an orange click opens the sampling page; a key held there records the input (JIM_FLAG_INPUT)
 *            from when it crosses the threshold until the key is let go or the memory is full, then the page closes
 *
 * Block-size invariance: envelopes and fades step every 16 frames of a voice's age, the gain ramping in between; the
 * recorder works frame by frame.
 */
#include "jim/engines/sampler.h"

#include "jim/dsp/env.h"
#include "jim/dsp/sample.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#define VOICES 8u
#define TICK 16u
#define MIN_REGION 64      /* frames between start and end at least */
#define FADE_TICKS 4       /* a ONCE region's last 64 frames fade */
#define OVERVIEW 160u      /* columns the screen draws */
#define PEAK_BYTES ((JIM_SAMPLER_CAPACITY >> JIM_SAMPLE_PEAK_SHIFT) + 1u)
#define BULK_BYTES ((((JIM_SAMPLER_CAPACITY + 1u) * 2u + PEAK_BYTES) + 31u) & ~31u)
#define THRESHOLDS 22
#define PEAKS_PER_IDLE 8192u /* frames of a loaded sample whose peaks idle() works out each call */

/* The envelope: up in 6 ticks (2.2 ms), held, down 80 dB in 60 ms. */
static const jim_adsr_shape envelope = { Q31_MAX / 6, 0, Q31_MAX, 2031151944 };

/* The threshold's steps: off, then -60 dB to 0 dB in 3 dB steps, as 16-bit levels. */
static const int16_t thresholds[THRESHOLDS] = {
    0, 33, 46, 65, 92, 130, 184, 260, 368, 519, 734, 1036, 1464, 2067, 2920, 4125, 5827, 8231, 11626, 16422, 23197, 32767,
};

typedef struct voice {
    jim_sample_play play;
    jim_adsr env;
    q31 level; /* the velocity, half scale */
    q31 fade;  /* 1 until a ONCE region's last frames */
    uint32_t age;
    uint8_t active, note;
} voice;

typedef struct sampler {
    int16_t *data;
    uint8_t *peaks;
    uint32_t capacity; /* frames the bulk holds */
    uint32_t length;   /* frames recorded */
    int32_t start, end, loop_start;
    uint8_t loop_mode, reverse, page, rec_note;
    int8_t semis, cents;
    uint8_t gain_db, threshold;
    jim_sample_recorder rec;
    voice voices[VOICES];
    uint32_t ages[VOICES], notes;
    /* the screen: process bumps `version` when the recording changes; idle() works the peaks and overview out */
    uint32_t version, drawn_version, peaks_valid;
    int32_t meter;
    uint8_t overview[OVERVIEW];
    int (*post)(const void *self, const jim_action *action); /* ABI 7: the core's actions (the input's gain), or null */
    const jim_state *state;      /* ABI 7: the core's state (which input), or null */
    uint8_t seen_source;         /* the input as last seen (process) */
} sampler;

/* M7: the gain where it does most: the input's gain in the core's state (ABI 7: SET_INPUT_GAIN; the codec's analog
 * stage, the meter after it), recording at unity; without a host to ask (a test), applied digitally here. */
static JIM_COLD void share_gain(sampler *s)
{
    if (s->post) {
        const jim_action a = { JIM_ACTION_SET_INPUT_GAIN, 0, 0, (int32_t)s->gain_db * 2 };
        s->post(s, &a);
        s->rec.gain = jim_sample_gain_db(0);
    } else {
        s->rec.gain = jim_sample_gain_db(s->gain_db);
    }
}

/* What save() writes (state_version 1). */
typedef struct saved {
    uint32_t length;
    int32_t start, end, loop_start;
    int8_t semis, cents;
    uint8_t reverse, gain_db, threshold, unused[3];
} saved;

/* ---- the sound ---- */

static void stop_all(sampler *s)
{
    for (unsigned v = 0; v < VOICES; v++) {
        s->voices[v].active = 0;
    }
}

static void note_on(sampler *s, uint8_t note, uint8_t velocity)
{
    if (s->length < (uint32_t)MIN_REGION) {
        return;
    }
    unsigned pick = VOICES;
    for (unsigned v = 0; v < VOICES && pick == VOICES; v++) {
        pick = s->voices[v].active ? VOICES : v;
    }
    if (pick == VOICES) { /* the oldest */
        pick = 0;
        for (unsigned v = 1; v < VOICES; v++) {
            pick = s->ages[v] < s->ages[pick] ? v : pick;
        }
    }
    voice *v = &s->voices[pick];
    s->ages[pick] = ++s->notes;
    const int32_t cents = ((int32_t)note - (int32_t)JIM_SAMPLER_ROOT + s->semis) * 100 + s->cents;
    const uint8_t mode = s->loop_mode == 0 ? JIM_SAMPLE_ONCE : s->loop_mode == 1 ? JIM_SAMPLE_LOOP : JIM_SAMPLE_PINGPONG;
    jim_sample_play_start(&v->play, s->start, s->end, s->loop_start, mode, s->reverse, cents);
    v->env.level = 0;
    v->env.stage = JIM_ADSR_IDLE;
    jim_adsr_gate_on(&v->env);
    v->level = (q31)((uint32_t)velocity << 23);
    v->fade = Q31_MAX;
    v->age = 0;
    v->note = note;
    v->active = 1;
}

static void note_off(sampler *s, uint8_t note)
{
    for (unsigned v = 0; v < VOICES; v++) {
        if (s->voices[v].active && s->voices[v].note == note) {
            jim_adsr_gate_off(&s->voices[v].env);
        }
    }
}

/* One voice through `frames` frames, added into `mix`. */
static void render(const sampler *s, voice *v, q31 *mix, uint32_t frames)
{
    uint32_t n = 0;
    while (n < frames) {
        if ((v->age & (TICK - 1u)) == 0u) {
            const q31 e = jim_adsr_tick(&v->env, &envelope);
            if (v->env.stage == JIM_ADSR_IDLE) {
                v->active = 0;
                return;
            }
            if (v->play.mode == JIM_SAMPLE_ONCE) {
                const int32_t w = v->play.head.step_whole, speed = w >= 0 ? w + 1 : -w;
                if (v->fade < Q31_MAX || jim_sample_play_left(&v->play) <= FADE_TICKS * (int32_t)TICK * speed) {
                    v->fade = v->fade > Q31_MAX / FADE_TICKS ? v->fade - Q31_MAX / FADE_TICKS : 0;
                }
            }
            const q31 target = q31_mul_q31(q31_mul_q31(e, v->level), v->fade);
            v->play.head.gain_step = (target >> 4) - (v->play.head.gain >> 4);
        }
        uint32_t run = TICK - (v->age & (TICK - 1u));
        run = run < frames - n ? run : frames - n;
        if (!jim_sample_play_run(&v->play, s->data, mix + n, run)) {
            v->active = 0;
            return;
        }
        v->age += run;
        n += run;
    }
}

/* The recording ends (the key let go, or the memory full): what was recorded becomes the sound. */
static void finish(sampler *s)
{
    const uint32_t length = jim_sample_record_end(&s->rec);
    if (length == 0u) {
        return; /* it never started: the old recording is untouched; stay on the page */
    }
    s->length = length;
    s->start = 0;
    s->end = (int32_t)length;
    s->loop_start = 0;
    s->peaks_valid = length;
    s->version++;
    s->page = JIM_SAMPLER_PAGE_SOUND;
}

static int32_t clamp(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* Turns come as events, a few a second: off the audio path's L1 (E95), like the screen (not inlined into
 * handle_event, which would bring it back). */
static JIM_COLD __attribute__((noinline)) void turn(sampler *s, unsigned param, int32_t detents)
{
    if (s->page == JIM_SAMPLER_PAGE_SAMPLING) {
        if (param == JIM_SAMPLER_THRESHOLD) {
            s->threshold = (uint8_t)clamp(s->threshold + detents, 0, THRESHOLDS - 1);
            s->rec.threshold = thresholds[s->threshold];
        } else if (param == JIM_SAMPLER_GAIN) {
            s->gain_db = (uint8_t)clamp(s->gain_db + detents, 0, 24);
            share_gain(s);
        }
        return;
    }
    const int32_t length = (int32_t)s->length;
    if (length < MIN_REGION && param != JIM_SAMPLER_TUNE && param != JIM_SAMPLER_CENTS && param != JIM_SAMPLER_LOOP) {
        return;
    }
    const int32_t coarse = length >> 7 > 1 ? length >> 7 : 1, fine = length >> 12 > 1 ? length >> 12 : 1;
    switch (param) {
    case JIM_SAMPLER_START:
    case JIM_SAMPLER_START_FINE:
        s->start = clamp(s->start + detents * (param == JIM_SAMPLER_START ? coarse : fine), 0, s->end - MIN_REGION);
        s->loop_start = clamp(s->loop_start, s->start, s->end - 1);
        break;
    case JIM_SAMPLER_END:
    case JIM_SAMPLER_END_FINE:
        s->end = clamp(s->end + detents * (param == JIM_SAMPLER_END ? coarse : fine), s->start + MIN_REGION, length);
        s->loop_start = clamp(s->loop_start, s->start, s->end - 1);
        break;
    case JIM_SAMPLER_LOOP_START:
        s->loop_start = clamp(s->loop_start + detents * coarse, s->start, s->end - 1);
        break;
    case JIM_SAMPLER_LOOP:
        s->loop_mode = (uint8_t)clamp(s->loop_mode + detents, 0, 2);
        break;
    case JIM_SAMPLER_TUNE:
        s->semis = (int8_t)clamp(s->semis + detents, -24, 24);
        break;
    case JIM_SAMPLER_CENTS:
        s->cents = (int8_t)clamp(s->cents + detents, -50, 50);
        break;
    default:
        break;
    }
}

static void open_page(sampler *s, unsigned page)
{
    if (page == s->page) {
        return;
    }
    if (s->rec.state != JIM_SAMPLE_REC_OFF) {
        finish(s);
    }
    s->page = (uint8_t)page;
    if (s->page == JIM_SAMPLER_PAGE_SAMPLING) {
        share_gain(s);
    }
}

/* The owner (2026-12-05): the sampling page samples the mic or the line in. With an input module as the input (the
 * library), the module's page is where a sample comes from: the input heard is asked for, and the host shows its page
 * (ADR 0012: the shell follows `monitor`); what it gives comes back as this instrument's sample. */
static int module_input(const sampler *s)
{
    return s->state && s->state->input.source > JIM_INPUT_LINE;
}

static void want_input(sampler *s)
{
    if (!module_input(s)) {
        open_page(s, JIM_SAMPLER_PAGE_SAMPLING);
    } else if (s->post) {
        const jim_action a = { JIM_ACTION_SET_MONITOR, 0, 0, 1 };
        s->post(s, &a);
    }
}

static void handle_event(void *state, const jim_event *e)
{
    sampler *s = state;
    switch (e->type) {
    case JIM_EVENT_NOTE_ON:
        if (s->page == JIM_SAMPLER_PAGE_SAMPLING) {
            if (s->rec.state == JIM_SAMPLE_REC_OFF && s->rec.data) { /* a key held: record (from the threshold) */
                stop_all(s);
                s->rec.frames = 0;
                s->rec.peak = 0;
                s->rec.state = JIM_SAMPLE_REC_WAITING;
                s->rec_note = e->note;
            }
        } else {
            note_on(s, e->note, e->velocity ? e->velocity : 1u);
        }
        break;
    case JIM_EVENT_NOTE_OFF:
        if (s->rec.state != JIM_SAMPLE_REC_OFF && e->note == s->rec_note) {
            finish(s);
        } else {
            note_off(s, e->note);
        }
        break;
    case JIM_EVENT_TURN:
        turn(s, e->param, e->value);
        break;
    case JIM_EVENT_PARAM:
        if (e->param == JIM_SAMPLER_LOOP) { /* a value set by the host (a preset's): 0, Q15_MAX / 2, Q15_MAX */
            s->loop_mode = (uint8_t)clamp((e->value * 2 + Q15_MAX / 2) / Q15_MAX, 0, 2);
        }
        break;
    case JIM_EVENT_TAP:
        if (e->param == 3u && s->page == JIM_SAMPLER_PAGE_SOUND) {
            want_input(s);
        } else if (e->param == 7u && s->page == JIM_SAMPLER_PAGE_SOUND) {
            s->reverse = !s->reverse;
        } else if (e->param == 0u && s->page == JIM_SAMPLER_PAGE_SAMPLING) {
            open_page(s, JIM_SAMPLER_PAGE_SOUND);
        }
        break;
    case JIM_EVENT_KEY:
        if (e->param == JIM_MKEY_MIC && e->velocity) { /* the mic key: the sampling page, or back */
            open_page(s, s->page == JIM_SAMPLER_PAGE_SOUND ? JIM_SAMPLER_PAGE_SAMPLING : JIM_SAMPLER_PAGE_SOUND);
        }
        break;
    case JIM_EVENT_STOP:
        stop_all(s);
        break;
    default:
        break;
    }
}

static void process(void *state, const q31 *in_left, const q31 *in_right, q31 *left, q31 *right, uint32_t frames)
{
    sampler *s = state;
    if (s->state && s->state->input.source != s->seen_source) { /* the input changed: an input module isn't sampled */
        s->seen_source = s->state->input.source;
        if (module_input(s) && s->page == JIM_SAMPLER_PAGE_SAMPLING && s->rec.state == JIM_SAMPLE_REC_OFF) {
            open_page(s, JIM_SAMPLER_PAGE_SOUND);
        }
    }
    if (s->page == JIM_SAMPLER_PAGE_SAMPLING || s->rec.state != JIM_SAMPLE_REC_OFF) {
        jim_sample_record(&s->rec, in_left, in_right, frames); /* the meter, and the recording once a key is held */
        if (s->rec.state == JIM_SAMPLE_REC_FULL) {
            finish(s);
        }
    }
    for (uint32_t n = 0; n < frames; n++) {
        left[n] = 0;
    }
    unsigned sounding = 0;
    for (unsigned v = 0; v < VOICES; v++) {
        if (s->voices[v].active) {
            render(s, &s->voices[v], left, frames);
            sounding++;
        }
    }
    if (sounding == 0u) {
        for (uint32_t n = 0; n < frames; n++) {
            left[n] = right[n] = 0;
        }
        return;
    }
    /* The bus (the drumsynth's knee, E98): the half-scale sum s as u - 4/27 u^3 of 4/3 s, so 2 s for small levels. */
    for (uint32_t n = 0; n < frames; n++) {
        const q31 g = q31_mul_q31(left[n], 0x55555555);
        left[n] = right[n] = q31_soft_clip(q31_add_sat(g, g));
    }
}

/* ---- set-up, presets ---- */

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    sampler *s = state;
    s->post = config ? config->post : 0;
    s->state = config ? config->state : 0;
    s->seen_source = s->state ? s->state->input.source : 0;
    uint32_t capacity = 0;
    if (config->bulk && config->bulk_bytes >= 4096u) {
        /* frames f fit when (f + 1) x 2 + (f >> 8) + 1 <= bytes */
        capacity = (config->bulk_bytes - 3u) / 2u;
        capacity = capacity > JIM_SAMPLER_CAPACITY ? JIM_SAMPLER_CAPACITY : capacity;
        while (capacity && (capacity + 1u) * 2u + (capacity >> JIM_SAMPLE_PEAK_SHIFT) + 1u > config->bulk_bytes) {
            capacity -= 256u < capacity ? 256u : capacity;
        }
    }
    s->capacity = capacity;
    s->data = capacity ? (int16_t *)config->bulk : 0;
    s->peaks = capacity ? (uint8_t *)config->bulk + (capacity + 1u) * 2u : 0;
    s->rec.data = s->data;
    s->rec.peaks = s->peaks;
    s->rec.capacity = capacity;
    s->gain_db = 0;
    s->rec.gain = jim_sample_gain_db(0);
    s->threshold = 0;
    s->rec.threshold = 0;
    s->end = MIN_REGION;
}

static JIM_COLD uint32_t save(const void *state, void *out, uint32_t max)
{
    const sampler *s = state;
    if (s->rec.state != JIM_SAMPLE_REC_OFF || max < sizeof(saved)) {
        return 0;
    }
    saved *o = out;
    *o = (saved){ s->length, s->start, s->end, s->loop_start, s->semis, s->cents, s->reverse, s->gain_db, s->threshold,
                  { 0, 0, 0 } };
    return sizeof(saved);
}

static JIM_COLD int load(void *state, const void *in, uint32_t bytes, uint16_t version)
{
    sampler *s = state;
    if (!in) { /* a sample on its own (the library's): `bytes` of it in bulk, played whole; a proposal to the host */
        s->length = bytes / 2u > s->capacity ? s->capacity : bytes / 2u;
        s->length = s->length < (uint32_t)MIN_REGION ? 0u : s->length;
        s->start = 0;
        s->end = s->length ? (int32_t)s->length : MIN_REGION;
        s->loop_start = 0;
        if (s->data) {
            s->data[s->length] = s->length ? s->data[s->length - 1u] : 0;
        }
        s->peaks_valid = 0;
        s->version++;
        return 0;
    }
    if (version != 1u || bytes != sizeof(saved)) {
        return -1;
    }
    const saved *i = in;
    s->length = i->length > s->capacity ? s->capacity : i->length;
    const int32_t length = (int32_t)s->length;
    if (length < MIN_REGION) {
        s->length = 0;
        s->start = 0;
        s->end = MIN_REGION;
    } else {
        s->end = clamp(i->end, MIN_REGION, length);
        s->start = clamp(i->start, 0, s->end - MIN_REGION);
    }
    s->loop_start = clamp(i->loop_start, s->start, s->end - 1);
    s->semis = (int8_t)clamp(i->semis, -24, 24);
    s->cents = (int8_t)clamp(i->cents, -50, 50);
    s->reverse = i->reverse ? 1u : 0u;
    s->gain_db = (uint8_t)clamp(i->gain_db, 0, 24);
    share_gain(s);
    s->threshold = (uint8_t)clamp(i->threshold, 0, THRESHOLDS - 1);
    s->rec.threshold = thresholds[s->threshold];
    if (s->data) {
        s->data[s->length] = s->length ? s->data[s->length - 1u] : 0; /* the guard */
    }
    s->peaks_valid = 0; /* the host filled bulk: idle() works the peaks out */
    s->version++;
    return 0;
}

static JIM_COLD uint32_t bulk_used(const void *state)
{
    return ((const sampler *)state)->length * 2u;
}

/* ---- the screen ---- */

/* Main loop: the peaks of a loaded recording (a stretch a call), and the overview the screen draws. */
static JIM_COLD void idle(void *state)
{
    sampler *s = state;
    s->meter = s->rec.meter;
    s->rec.meter = 0;
    const int recording = s->rec.state == JIM_SAMPLE_REC_ON || s->rec.state == JIM_SAMPLE_REC_FULL;
    if (!recording && s->rec.state == JIM_SAMPLE_REC_OFF && s->peaks_valid < s->length && s->data) {
        uint32_t from = s->peaks_valid, to = from + PEAKS_PER_IDLE;
        to = to > s->length ? s->length : to;
        for (uint32_t b = from >> JIM_SAMPLE_PEAK_SHIFT; (b << JIM_SAMPLE_PEAK_SHIFT) < to; b++) {
            const uint32_t b0 = b << JIM_SAMPLE_PEAK_SHIFT, b1 = b0 + JIM_SAMPLE_PEAK_FRAMES;
            int32_t most = 0;
            for (uint32_t f = b0; f < b1 && f < s->length; f++) {
                const int32_t a = s->data[f] < 0 ? -s->data[f] : s->data[f];
                most = a > most ? a : most;
            }
            s->peaks[b] = (uint8_t)((most >> 7) > 255 ? 255 : most >> 7);
        }
        s->peaks_valid = to;
        s->drawn_version = s->version - 1u; /* draw again */
    }
    if (!recording && s->drawn_version == s->version) {
        return;
    }
    const uint32_t length = recording ? s->rec.frames : s->length;
    const uint32_t blocks = (length + JIM_SAMPLE_PEAK_FRAMES - 1u) >> JIM_SAMPLE_PEAK_SHIFT;
    for (uint32_t c = 0; c < OVERVIEW; c++) {
        uint32_t b0 = c * blocks / OVERVIEW, b1 = (c + 1u) * blocks / OVERVIEW;
        b1 = b1 > b0 ? b1 : b0 + 1u;
        uint8_t most = 0;
        for (uint32_t b = b0; b < b1 && b < blocks; b++) {
            most = s->peaks[b] > most ? s->peaks[b] : most;
        }
        s->overview[c] = most;
    }
    s->drawn_version = s->version;
}

static JIM_COLD int animating(const void *state)
{
    const sampler *s = state;
    /* while a loaded recording's peaks are still being worked out (idle(), a stretch a frame), frames keep coming */
    return s->page == JIM_SAMPLER_PAGE_SAMPLING || s->peaks_valid < s->length || jim_sampler_voices_sounding(state) != 0u;
}

/* "1.23 s" from frames. */
static JIM_COLD void seconds(char *out, int max, uint32_t frames)
{
    const uint32_t centis = frames / 441u;
    char n[12];
    jim_decimal(n, (int32_t)(centis / 100u));
    jim_str_copy(out, max, n);
    jim_str_append(out, max, centis % 100u < 10u ? ".0" : ".");
    jim_decimal(n, (int32_t)(centis % 100u));
    jim_str_append(out, max, n);
    jim_str_append(out, max, " s");
}

static JIM_COLD void signed_text(char *out, int max, int32_t v, const char *unit)
{
    char n[12];
    jim_str_copy(out, max, v > 0 ? "+" : "");
    jim_decimal(n, v);
    jim_str_append(out, max, n);
    jim_str_append(out, max, unit);
}

/* A value under its name, in a quarter of the width: the encoders' row. */
static JIM_COLD void cell(const jim_canvas *c, int x, int y, jim_encoder enc, const char *name, const char *value,
                          const char *record)
{
    jim_text(c, x, y, 1, name, jim_ui_encoder_colour(enc));
    jim_text(c, x, y + JIM_GLYPH_H + 3, 1, value, JIM_UI_TEXT);
    jim_ui_note(record, value, x, y, jim_text_width(1, name) > jim_text_width(1, value) ? jim_text_width(1, name)
                                                                                         : jim_text_width(1, value),
                2 * JIM_GLYPH_H + 3);
}

static JIM_COLD int frame_x(int32_t frame, uint32_t length, int x0, int w)
{
    return length ? x0 + (int)((uint32_t)frame / ((length + (uint32_t)w - 1u) / (uint32_t)w)) : x0;
}

static JIM_COLD void draw_sampling(const sampler *s, const jim_canvas *c, jim_rect a)
{
    const int x0 = a.x0 + JIM_UI_MARGIN, x1 = a.x1 - JIM_UI_MARGIN, w = x1 - x0;
    const int bottom = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR;
    char text[32];
    const char *status = s->rec.state == JIM_SAMPLE_REC_WAITING ? "waiting for sound"
                         : s->rec.state == JIM_SAMPLE_REC_OFF  ? "hold a key to sample"
                                                               : "recording";
    jim_text(c, x0, a.y0 + 6, 2, status, s->rec.state == JIM_SAMPLE_REC_OFF ? JIM_UI_TEXT : JIM_UI_ACCENT);
    jim_ui_note("sampler.status", status, x0, a.y0 + 6, jim_text_width(2, status), 2 * JIM_GLYPH_H);
    if (s->rec.state == JIM_SAMPLE_REC_OFF) { /* the owner (2026-12-04): which input it samples is shift + mic's */
        static const char change[] = "shift + mic: change input";
        jim_text(c, x0, a.y0 + 6 + 2 * JIM_GLYPH_H + 3, 1, change, JIM_UI_DIM);
        jim_ui_note("sampler.input_hint", change, x0, a.y0 + 6 + 2 * JIM_GLYPH_H + 3, jim_text_width(1, change), JIM_GLYPH_H);
    }

    /* the input's level, the threshold a white mark on it */
    const int my = a.y0 + 34, mh = 10;
    jim_frame(c, x0, my, x1, my + mh, JIM_UI_LINE);
    const int32_t meter = s->meter > s->rec.meter ? s->meter : s->rec.meter;
    jim_fill(c, x0 + 1, my + 1, x0 + 1 + (w - 2) * meter / 32767, my + mh - 1, JIM_UI_TEXT);
    if (s->threshold) {
        const int tx = x0 + 1 + (w - 2) * s->threshold / (THRESHOLDS - 1);
        jim_fill(c, tx, my - 3, tx + 2, my + mh + 3, jim_ui_encoder_colour(JIM_ENCODER_3));
    }
    jim_ui_note("sampler.meter", "", x0, my, w, mh);

    /* the time used */
    const int ty = my + mh + 8;
    const uint32_t used = s->rec.state == JIM_SAMPLE_REC_OFF || s->rec.state == JIM_SAMPLE_REC_WAITING ? 0 : s->rec.frames;
    jim_fill(c, x0, ty, x1, ty + 3, JIM_UI_LINE);
    if (s->capacity) {
        jim_fill(c, x0, ty, x0 + (int)((uint32_t)w * (used / 441u) / (s->capacity / 441u)), ty + 3, JIM_UI_ACCENT);
    }
    seconds(text, sizeof text, used);
    jim_str_append(text, sizeof text, " / ");
    char most[12];
    seconds(most, sizeof most, s->capacity);
    jim_str_append(text, sizeof text, most);
    jim_text(c, x0, ty + 7, 1, text, JIM_UI_DIM);
    jim_ui_note("sampler.time", text, x0, ty + 7, jim_text_width(1, text), JIM_GLYPH_H);

    const int row = bottom - 2 * JIM_GLYPH_H - 3, quarter = w / 4;
    if (s->threshold) {
        signed_text(text, sizeof text, (int32_t)s->threshold * 3 - 63, " db");
    } else {
        jim_str_copy(text, sizeof text, "off");
    }
    cell(c, x0 + 2 * quarter, row, JIM_ENCODER_3, "threshold", text, "sampler.threshold");
    signed_text(text, sizeof text, s->gain_db, " db");
    cell(c, x0 + 3 * quarter, row, JIM_ENCODER_4, "gain", text, "sampler.gain");
    if (!s->capacity) {
        jim_text(c, x0, row, 1, "no memory", JIM_UI_ACCENT);
        jim_ui_note("sampler.memory", "none", x0, row, w, JIM_GLYPH_H);
    }
}

static JIM_COLD void draw(const void *state, const struct jim_canvas *canvas)
{
    const sampler *s = state;
    const jim_canvas *c = canvas;
    const jim_rect a = jim_ui_safe();
    jim_ui_note("sampler.page", s->page == JIM_SAMPLER_PAGE_SAMPLING ? "sampling" : "sound", a.x0, a.y0, 1, 1);
    if (s->page == JIM_SAMPLER_PAGE_SAMPLING) {
        draw_sampling(s, c, a);
        return;
    }
    if (s->length == 0u) {
        static const jim_ui_hint hints[] = {
            { 0, -1, 0, JIM_UI_KEY_MIC, "sample", 0 },
            { 1, -1, 0, JIM_UI_KEY_MIC, "change input", 0 }, /* the owner (2026-12-04): what it samples */
        };
        jim_ui_empty(c, "no sample", hints, 2);
        return;
    }
    const int x0 = a.x0 + JIM_UI_MARGIN, x1 = a.x1 - JIM_UI_MARGIN, w = x1 - x0;
    const int bottom = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR;
    const int top = a.y0 + 8, height = 64, mid = top + height / 2;
    char text[32];

    /* the recording: the region bright, the rest dim; its ends blue and green, the loop's start white */
    const int sx = frame_x(s->start, s->length, x0, w), ex = frame_x(s->end, s->length, x0, w);
    for (int x = x0; x < x1 && jim_canvas_rows(c, top, top + height + 1); x++) { /* only where this strip shows */
        const unsigned col = (unsigned)(x - x0) * OVERVIEW / (unsigned)w;
        const int h = s->overview[col] * (height / 2) / 255;
        jim_fill(c, x, mid - h, x + 1, mid + h + 1, x >= sx && x < ex ? JIM_UI_TEXT : JIM_UI_LINE);
    }
    jim_fill(c, sx, top - 4, sx + 1, top + height + 4, jim_ui_encoder_colour(JIM_ENCODER_1));
    jim_fill(c, ex - 1, top - 4, ex, top + height + 4, jim_ui_encoder_colour(JIM_ENCODER_2));
    if (s->loop_mode) {
        const int lx = frame_x(s->loop_start, s->length, x0, w);
        jim_fill(c, lx, top + height + 2, ex, top + height + 4, jim_ui_encoder_colour(JIM_ENCODER_3));
    }
    for (unsigned v = 0; v < VOICES; v++) { /* the playheads */
        if (s->voices[v].active) {
            const int px = frame_x(s->voices[v].play.head.index, s->length, x0, w);
            jim_fill(c, px, top, px + 1, top + height, JIM_UI_ACCENT);
        }
    }
    seconds(text, sizeof text, s->length);
    jim_ui_note("sampler.length", text, x0, top, w, height);

    /* the encoders' row */
    const int row = bottom - 2 * JIM_GLYPH_H - 3, quarter = w / 4;
    seconds(text, sizeof text, (uint32_t)s->start);
    cell(c, x0, row, JIM_ENCODER_1, "start", text, "sampler.start");
    seconds(text, sizeof text, (uint32_t)s->end);
    cell(c, x0 + quarter, row, JIM_ENCODER_2, "end", text, "sampler.end");
    static const char *const loops[3] = { "off", "loop", "ping-pong" };
    jim_str_copy(text, sizeof text, loops[s->loop_mode]);
    cell(c, x0 + 2 * quarter, row, JIM_ENCODER_3, s->reverse ? "loop, rev" : "loop", text, "sampler.loop");
    signed_text(text, sizeof text, s->semis, "");
    if (s->cents) {
        char ct[12];
        signed_text(ct, sizeof ct, s->cents, " ct");
        jim_str_append(text, sizeof text, " ");
        jim_str_append(text, sizeof text, ct);
    }
    cell(c, x0 + 3 * quarter, row, JIM_ENCODER_4, "tune", text, "sampler.tune");
    jim_ui_note("sampler.reverse", s->reverse ? "on" : "off", x0 + 2 * quarter, row, 1, 1);
}

/* ---- the pages' controls ---- */

static const jim_key_help sound_keys[] = { { JIM_MKEY_MIC, "sample", 0 }, { 0, 0, 0 } };
static const jim_key_help sampling_keys[] = { { JIM_MKEY_MIC, "back", 0 }, { 0, 0, 0 } };

static const jim_param_info sound_params[JIM_PARAM_COUNT] = {
    { "start", 0 }, { "end", 0 }, { "loop", 0 }, { "tune", 0 },
    { "start fine", 0 }, { "end fine", 0 }, { "loop start", 0 }, { "fine tune", 0 },
};
static const char *const sound_taps[JIM_TAP_COUNT] = { 0, 0, 0, "sample", 0, 0, 0, "reverse" };
static const char *const sound_help[JIM_HELP_LINES] = { "a key plays the sample", "c4 plays it as recorded", 0, 0 };

static const jim_param_info sampling_params[JIM_PARAM_COUNT] = {
    { 0, 0 }, { 0, 0 }, { "threshold", 0 }, { "gain", 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 },
};
static const char *const sampling_taps[JIM_TAP_COUNT] = { "back", 0, 0, 0, 0, 0, 0, 0 };
static const char *const sampling_help[JIM_HELP_LINES] = { "hold a key: record while held", "shift + mic: the input",
                                                           0, 0 };

static const jim_controls pages[2] = {
    { sound_params, sound_taps, 0xFFu, sound_help, sound_keys },
    { sampling_params, sampling_taps, 0xFFu, sampling_help, sampling_keys },
};

static JIM_COLD const jim_controls *controls(const void *state)
{
    return &pages[((const sampler *)state)->page ? 1 : 0];
}

/* ---- for tests and tools ---- */

JIM_COLD uint32_t jim_sampler_length(const void *state)
{
    return ((const sampler *)state)->length;
}

JIM_COLD unsigned jim_sampler_page(const void *state)
{
    return ((const sampler *)state)->page;
}

JIM_COLD unsigned jim_sampler_recording(const void *state)
{
    return ((const sampler *)state)->rec.state;
}

JIM_COLD unsigned jim_sampler_voices_sounding(const void *state)
{
    const sampler *s = state;
    unsigned n = 0;
    for (unsigned v = 0; v < VOICES; v++) {
        n += s->voices[v].active;
    }
    return n;
}

JIM_COLD void jim_sampler_region(const void *state, int32_t *start, int32_t *end, int32_t *loop_start)
{
    const sampler *s = state;
    *start = s->start;
    *end = s->end;
    *loop_start = s->loop_start;
}

const jim_module jim_engine_sampler = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = "org.jimos.sampler",
    .name = "sampler",
    .state_size = sizeof(sampler),
    .state_align = _Alignof(sampler),
    .bulk_size = BULK_BYTES,
    .keys = JIM_MKEY_BIT(JIM_MKEY_MIC),
    .endless = 0xFFu, /* all eight: the module keeps them (the loop too, a step a detent), so both pages agree */
    .params = {
        { "start", 0 }, { "end", 0 }, { "loop", 0 }, { "tune", 0 },
        { "start fine", 0 }, { "end fine", 0 }, { "loop start", 0 }, { "fine tune", 0 },
    },
    .taps = { 0, 0, 0, "sample", 0, 0, 0, "reverse" },
    .help = { "a key plays the sample", "c4 plays it as recorded" }, /* notes only (ui-kit.md) */
    .key_help = sound_keys,
    .flags = JIM_FLAG_INPUT,
    .state_version = 1,
    .init = init,
    .handle_event = handle_event,
    .process = process,
    .draw = draw,
    .animating = animating,
    .idle = idle,
    .save = save,
    .load = load,
    .bulk_used = bulk_used,
    .controls = controls,
};
