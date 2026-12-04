/*
 * The drum sampler (M5, docs/plans/m5-sampler.md; the OP-1 guide v2.2: the drum sampler, pp. 13-14; shift's fine in
 * and out points and orange's two meanings, p.46; sampling, pp. 37-38).
 *
 *   memory   bulk: the recording, 16-bit mono (24 s and a guard sample), then a peak byte per 256 frames (drawing, and
 *            finding the hits)
 *   kit      24 parts, one a key: in and out points, pitch, direction, play mode, level; the encoders edit the key
 *            played last, as the guide's layout (p.14)
 *   voices   eight; a key played again takes its own voice back (a drum machine's habit), else a free one, else the
 *            oldest; through the shared reader (jim/dsp/sample.h)
 *   modes    to the end (a hit rings out whatever the key does), gate (10 ms down when let go), loop (the part over and
 *            over while held, then 10 ms down); a part played to its end fades over its last 64 output frames
 *   mix      each voice at half scale, the sum through the drumsynth's soft knee (as the sampler's)
 *   sampling as the sampler's; a new recording is cut into 24 equal parts, each key keeping its pitch, direction, mode
 *            and level; "cut at hits" (idle(), from the peaks) puts a part at each hit instead
 *   one key  rec held and a key (the owner, 2026-12-03, as the OP-1 field does): sampled into that key alone, from
 *            either of its pages, the sampling page showing the input's level while the key is held. It records after
 *            every other key's part (from the next peak block past the last of their ends, so a part replaced again and again
 *            reuses its room), and that key's part becomes the new recording; the other keys keep theirs
 */
#include "jim/engines/drumsampler.h"

#include "jim/dsp/env.h"
#include "jim/dsp/sample.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#define KEYS JIM_DRUMSAMPLER_KEYS
#define VOICES 8u
#define TICK 16u
#define MIN_PART 32 /* frames between in and out at least */
#define FADE_TICKS 4
#define OVERVIEW 160u
#define PEAK_BYTES ((JIM_DRUMSAMPLER_CAPACITY >> JIM_SAMPLE_PEAK_SHIFT) + 1u)
#define BULK_BYTES ((((JIM_DRUMSAMPLER_CAPACITY + 1u) * 2u + PEAK_BYTES) + 31u) & ~31u)
#define THRESHOLDS 22
#define PEAKS_PER_IDLE 8192u

/* The envelope: up in 2 ticks (0.7 ms: a drum's attack kept), held, down 80 dB in 10 ms when a gate or loop ends. */
static const jim_adsr_shape envelope = { Q31_MAX / 2, 0, Q31_MAX, 1537464685 };

static const int16_t thresholds[THRESHOLDS] = {
    0, 33, 46, 65, 92, 130, 184, 260, 368, 519, 734, 1036, 1464, 2067, 2920, 4125, 5827, 8231, 11626, 16422, 23197, 32767,
};

typedef struct voice {
    jim_sample_play play;
    jim_adsr env;
    q31 level;
    q31 fade;
    uint32_t age;
    uint8_t active, key, mode;
} voice;

typedef struct drumsampler {
    int16_t *data;
    uint8_t *peaks;
    uint32_t capacity, length;
    jim_drumsampler_part parts[KEYS];
    uint8_t current, page, rec_note, gain_db, threshold, cut_request;
    uint8_t rec_held; /* the rec key is down */
    uint8_t rec_key;  /* the key a recording goes to; KEYS: all of them, cut in 24 */
    uint8_t rec_back; /* a recording rec + a key started: the page to go back to if nothing came, plus 1; 0: none */
    uint8_t refused;  /* rec + a key with no room left: shown while the key is held */
    uint32_t rec_start; /* where the recording goes in the memory */
    jim_sample_recorder rec;
    voice voices[VOICES];
    uint32_t ages[VOICES], hits;
    uint32_t version, drawn_version, peaks_valid;
    int32_t meter;
    uint8_t overview[OVERVIEW];
    jim_input_gain *input_gain; /* M7: the host's input gain (config.input_gain), or null */
} drumsampler;

/* M7: the gain where it does most: the host's input gain (the codec's analog stage, the meter after it), recording
 * at unity; a host without one (before the ABI 6 amendment): applied digitally here, as before. */
static JIM_COLD void share_gain(drumsampler *s)
{
    if (s->input_gain) {
        s->input_gain->half_db = (int16_t)(s->gain_db * 2);
        s->rec.gain = jim_sample_gain_db(0);
    } else {
        s->rec.gain = jim_sample_gain_db(s->gain_db);
    }
}

typedef struct saved {
    uint32_t length;
    jim_drumsampler_part parts[KEYS];
    uint8_t gain_db, threshold, unused[2];
} saved;

static int32_t clamp(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* ---- the sound ---- */

static void stop_all(drumsampler *s)
{
    for (unsigned v = 0; v < VOICES; v++) {
        s->voices[v].active = 0;
    }
}

static void hit(drumsampler *s, unsigned key, uint8_t velocity)
{
    const jim_drumsampler_part p = s->parts[key];
    if (s->length < (uint32_t)MIN_PART || p.end - p.start < MIN_PART || p.end > (int32_t)s->length || p.level == 0u) {
        return;
    }
    unsigned pick = VOICES;
    for (unsigned v = 0; v < VOICES && pick == VOICES; v++) {
        pick = s->voices[v].active && s->voices[v].key == key ? v : VOICES;
    }
    for (unsigned v = 0; v < VOICES && pick == VOICES; v++) {
        pick = s->voices[v].active ? VOICES : v;
    }
    if (pick == VOICES) {
        pick = 0;
        for (unsigned v = 1; v < VOICES; v++) {
            pick = s->ages[v] < s->ages[pick] ? v : pick;
        }
    }
    voice *v = &s->voices[pick];
    s->ages[pick] = ++s->hits;
    jim_sample_play_start(&v->play, p.start, p.end, p.start, p.mode == JIM_DRUMSAMPLER_LOOP ? JIM_SAMPLE_LOOP
                                                                                            : JIM_SAMPLE_ONCE,
                          p.reverse, (int32_t)p.pitch * 100);
    v->env.level = 0; /* a key played again starts over, as a drum machine's does */
    v->env.stage = JIM_ADSR_IDLE;
    jim_adsr_gate_on(&v->env);
    v->level = q31_mul_q31((q31)((uint32_t)velocity << 23), (q31)(p.level * 21474836u)); /* level / 100 */
    v->fade = Q31_MAX;
    v->age = 0;
    v->key = (uint8_t)key;
    v->mode = p.mode;
    v->active = 1;
}

static void release(drumsampler *s, unsigned key)
{
    for (unsigned v = 0; v < VOICES; v++) {
        voice *o = &s->voices[v];
        if (o->active && o->key == key && o->mode != JIM_DRUMSAMPLER_TO_END) {
            jim_adsr_gate_off(&o->env);
        }
    }
}

static void render(const drumsampler *s, voice *v, q31 *mix, uint32_t frames)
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

/* 24 equal parts of the recording, one a key; each key keeps its pitch, direction, mode and level. */
static void cut_evenly(drumsampler *s)
{
    for (unsigned k = 0; k < KEYS; k++) {
        s->parts[k].start = (int32_t)(s->length / KEYS * k);
        s->parts[k].end = k + 1u == KEYS ? (int32_t)s->length : (int32_t)(s->length / KEYS * (k + 1u));
    }
}

static void finish(drumsampler *s)
{
    const uint32_t got = jim_sample_record_end(&s->rec);
    const uint8_t back = s->rec_back;
    s->rec_back = 0;
    s->rec.data = s->data; /* the whole memory again */
    s->rec.peaks = s->peaks;
    s->rec.capacity = s->capacity;
    if (got == 0u) { /* it never started: nothing changes; stay on the page (rec + a key: back) */
        s->page = back ? (uint8_t)(back - 1u) : s->page;
        return;
    }
    if (s->rec_key < KEYS) { /* one key's: it ends the memory used (every other part ends before it) */
        s->length = s->rec_start + got;
        s->parts[s->rec_key].start = (int32_t)s->rec_start;
        s->parts[s->rec_key].end = (int32_t)s->length;
        s->current = s->rec_key;
        s->peaks_valid = s->peaks_valid >= s->rec_start ? s->length : s->peaks_valid; /* else idle() catches up */
    } else {
        s->length = got;
        cut_evenly(s);
        s->peaks_valid = got;
    }
    s->version++;
    s->page = JIM_DRUMSAMPLER_PAGE_KIT;
}

/* A key held: record from the threshold until it is let go, into `key` alone (rec + a key) or the whole kit (KEYS). */
static void begin(drumsampler *s, uint8_t note, unsigned key)
{
    uint32_t start = 0;
    if (key < KEYS) {
        for (unsigned k = 0; k < KEYS; k++) {
            const uint32_t end = (uint32_t)s->parts[k].end;
            start = k != key && s->parts[k].end > s->parts[k].start && end + 1u > start ? end + 1u : start;
        }
        start = (start + JIM_SAMPLE_PEAK_FRAMES - 1u) & ~(JIM_SAMPLE_PEAK_FRAMES - 1u); /* a peak block's start */
        if (start + JIM_SAMPLE_PEAK_FRAMES > s->capacity) {
            s->refused = 1;
            s->rec_note = note;
            return;
        }
        for (uint32_t f = s->length + 1u; f < start; f++) { /* between the old end (its guard kept) and this: quiet */
            s->data[f] = 0;
        }
        for (uint32_t b = (s->length + JIM_SAMPLE_PEAK_FRAMES - 1u) >> JIM_SAMPLE_PEAK_SHIFT;
             b < start >> JIM_SAMPLE_PEAK_SHIFT; b++) {
            s->peaks[b] = 0;
        }
    }
    stop_all(s);
    s->rec.data = s->data + start;
    s->rec.peaks = s->peaks + (start >> JIM_SAMPLE_PEAK_SHIFT);
    s->rec.capacity = s->capacity - start;
    s->rec.frames = 0;
    s->rec.peak = 0;
    s->rec.state = JIM_SAMPLE_REC_WAITING;
    s->rec_note = note;
    s->rec_key = (uint8_t)key;
    s->rec_start = start;
}

static void open_page(drumsampler *s, unsigned page)
{
    if (page == s->page) {
        return;
    }
    if (s->rec.state != JIM_SAMPLE_REC_OFF) {
        finish(s);
    }
    s->page = (uint8_t)page;
    if (s->page == JIM_DRUMSAMPLER_PAGE_SAMPLING) {
        share_gain(s);
    }
}

/* Turns come as events, a few a second: off the audio path's L1 (E95), like the screen (not inlined into
 * handle_event, which would bring it back). */
static JIM_COLD __attribute__((noinline)) void turn(drumsampler *s, unsigned param, int32_t d)
{
    if (s->page == JIM_DRUMSAMPLER_PAGE_SAMPLING) {
        if (param == JIM_DRUMSAMPLER_THRESHOLD) {
            s->threshold = (uint8_t)clamp(s->threshold + d, 0, THRESHOLDS - 1);
            s->rec.threshold = thresholds[s->threshold];
        } else if (param == JIM_DRUMSAMPLER_GAIN) {
            s->gain_db = (uint8_t)clamp(s->gain_db + d, 0, 24);
            share_gain(s);
        }
        return;
    }
    jim_drumsampler_part *p = &s->parts[s->current];
    const int32_t length = (int32_t)s->length;
    const int32_t coarse = length >> 8 > 1 ? length >> 8 : 1, fine = length >> 13 > 1 ? length >> 13 : 1;
    switch (param) {
    case JIM_DRUMSAMPLER_PITCH:
        p->pitch = (int8_t)clamp(p->pitch + d, -12, 12);
        break;
    case JIM_DRUMSAMPLER_DIRECTION:
        p->reverse = d > 0 ? 1u : d < 0 ? 0u : p->reverse;
        break;
    case JIM_DRUMSAMPLER_IN:
    case JIM_DRUMSAMPLER_IN_FINE:
        if (length >= MIN_PART) {
            p->start = clamp(p->start + d * (param == JIM_DRUMSAMPLER_IN ? coarse : fine), 0, p->end - MIN_PART);
        }
        break;
    case JIM_DRUMSAMPLER_OUT:
    case JIM_DRUMSAMPLER_OUT_FINE:
        if (length >= MIN_PART) {
            p->end = clamp(p->end + d * (param == JIM_DRUMSAMPLER_OUT ? coarse : fine), p->start + MIN_PART, length);
        }
        break;
    case JIM_DRUMSAMPLER_MODE:
        p->mode = (uint8_t)clamp(p->mode + d, JIM_DRUMSAMPLER_TO_END, JIM_DRUMSAMPLER_LOOP);
        break;
    case JIM_DRUMSAMPLER_LEVEL:
        p->level = (uint8_t)clamp(p->level + 2 * d, 0, 100);
        break;
    default:
        break;
    }
}

static unsigned key_of(uint8_t note)
{
    return note >= JIM_DRUMSAMPLER_NOTE_BASE && note < JIM_DRUMSAMPLER_NOTE_BASE + KEYS
               ? note - JIM_DRUMSAMPLER_NOTE_BASE
               : note % KEYS;
}

static void handle_event(void *state, const jim_event *e)
{
    drumsampler *s = state;
    switch (e->type) {
    case JIM_EVENT_NOTE_ON:
        if (s->rec_held && s->rec.state == JIM_SAMPLE_REC_OFF && !s->refused && s->rec.data) { /* rec + a key */
            s->rec_back = s->page == JIM_DRUMSAMPLER_PAGE_SAMPLING ? 0u : (uint8_t)(s->page + 1u);
            s->page = JIM_DRUMSAMPLER_PAGE_SAMPLING; /* the input's level while it records */
            share_gain(s);
            begin(s, e->note, key_of(e->note));
        } else if (s->page == JIM_DRUMSAMPLER_PAGE_SAMPLING) {
            if (s->rec.state == JIM_SAMPLE_REC_OFF && !s->refused && s->rec.data) {
                begin(s, e->note, KEYS);
            }
        } else {
            s->current = (uint8_t)key_of(e->note);
            hit(s, s->current, e->velocity ? e->velocity : 1u);
        }
        break;
    case JIM_EVENT_NOTE_OFF:
        if (s->refused && e->note == s->rec_note) { /* no room: back to where it was */
            s->refused = 0;
            s->page = s->rec_back ? (uint8_t)(s->rec_back - 1u) : s->page;
            s->rec_back = 0;
        } else if (s->rec.state != JIM_SAMPLE_REC_OFF && e->note == s->rec_note) {
            finish(s);
        } else {
            release(s, key_of(e->note));
        }
        break;
    case JIM_EVENT_TURN:
        turn(s, e->param, e->value);
        break;
    case JIM_EVENT_TAP:
        if (e->param == 3u && s->page == JIM_DRUMSAMPLER_PAGE_KIT) {
            open_page(s, JIM_DRUMSAMPLER_PAGE_SAMPLING);
        } else if (e->param == 7u && s->page == JIM_DRUMSAMPLER_PAGE_KIT) {
            s->cut_request = 1; /* idle() does it, from the peaks */
        } else if (e->param == 0u && s->page == JIM_DRUMSAMPLER_PAGE_SAMPLING) {
            open_page(s, JIM_DRUMSAMPLER_PAGE_KIT);
        }
        break;
    case JIM_EVENT_KEY:
        if (e->param == JIM_MKEY_MIC && e->velocity) {
            open_page(s, s->page == JIM_DRUMSAMPLER_PAGE_KIT ? JIM_DRUMSAMPLER_PAGE_SAMPLING : JIM_DRUMSAMPLER_PAGE_KIT);
        } else if (e->param == JIM_MKEY_REC) { /* held, a key samples into itself (the tape hears it too: rec + play) */
            s->rec_held = e->velocity ? 1u : 0u;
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
    drumsampler *s = state;
    if (s->page == JIM_DRUMSAMPLER_PAGE_SAMPLING || s->rec.state != JIM_SAMPLE_REC_OFF) {
        jim_sample_record(&s->rec, in_left, in_right, frames);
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
    for (uint32_t n = 0; n < frames; n++) { /* the drumsynth's knee (E98) */
        const q31 g = q31_mul_q31(left[n], 0x55555555);
        left[n] = right[n] = q31_soft_clip(q31_add_sat(g, g));
    }
}

/* ---- set-up, presets ---- */

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    drumsampler *s = state;
    s->input_gain = config ? config->input_gain : 0;
    uint32_t capacity = 0;
    if (config->bulk && config->bulk_bytes >= 4096u) {
        capacity = (config->bulk_bytes - 3u) / 2u;
        capacity = capacity > JIM_DRUMSAMPLER_CAPACITY ? JIM_DRUMSAMPLER_CAPACITY : capacity;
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
    s->rec.gain = jim_sample_gain_db(0);
    for (unsigned k = 0; k < KEYS; k++) {
        s->parts[k] = (jim_drumsampler_part){ 0, 0, 0, 0, JIM_DRUMSAMPLER_TO_END, 100 };
    }
}

static JIM_COLD uint32_t save(const void *state, void *out, uint32_t max)
{
    const drumsampler *s = state;
    if (s->rec.state != JIM_SAMPLE_REC_OFF || max < sizeof(saved)) {
        return 0;
    }
    saved *o = out;
    o->length = s->length;
    for (unsigned k = 0; k < KEYS; k++) {
        o->parts[k] = s->parts[k];
    }
    o->gain_db = s->gain_db;
    o->threshold = s->threshold;
    o->unused[0] = o->unused[1] = 0;
    return sizeof(saved);
}

static JIM_COLD int load(void *state, const void *in, uint32_t bytes, uint16_t version)
{
    drumsampler *s = state;
    if (!in) { /* a sample on its own (the library's): `bytes` of it in bulk, cut in 24; a proposal to the host */
        s->length = bytes / 2u > s->capacity ? s->capacity : bytes / 2u;
        cut_evenly(s);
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
    for (unsigned k = 0; k < KEYS; k++) {
        jim_drumsampler_part p = i->parts[k];
        p.end = clamp(p.end, 0, length);
        p.start = clamp(p.start, 0, p.end);
        p.pitch = (int8_t)clamp(p.pitch, -12, 12);
        p.reverse = p.reverse ? 1u : 0u;
        p.mode = (uint8_t)clamp(p.mode, JIM_DRUMSAMPLER_TO_END, JIM_DRUMSAMPLER_LOOP);
        p.level = (uint8_t)clamp(p.level, 0, 100);
        s->parts[k] = p;
    }
    s->gain_db = (uint8_t)clamp(i->gain_db, 0, 24);
    share_gain(s);
    s->threshold = (uint8_t)clamp(i->threshold, 0, THRESHOLDS - 1);
    s->rec.threshold = thresholds[s->threshold];
    if (s->data) {
        s->data[s->length] = s->length ? s->data[s->length - 1u] : 0;
    }
    s->peaks_valid = 0;
    s->version++;
    return 0;
}

static JIM_COLD uint32_t bulk_used(const void *state)
{
    return ((const drumsampler *)state)->length * 2u;
}

/* ---- the main loop: peaks, hits, the overview ---- */

/*
 * Cut at hits: a hit is a peak block at least twice the louder of the two before it (+6 dB in under 12 ms), and above
 * an eighth of the loudest block (-18 dB). Each hit starts a part (a block early, for its attack) that ends where the
 * next begins; with fewer than 24 hits, the keys after them take the hits again in order.
 */
static JIM_COLD void cut_at_hits(drumsampler *s)
{
    const uint32_t blocks = (s->length + JIM_SAMPLE_PEAK_FRAMES - 1u) >> JIM_SAMPLE_PEAK_SHIFT;
    uint8_t loudest = 0;
    for (uint32_t b = 0; b < blocks; b++) {
        loudest = s->peaks[b] > loudest ? s->peaks[b] : loudest;
    }
    int32_t starts[KEYS];
    unsigned count = 0;
    for (uint32_t b = 0; b < blocks && count < KEYS; b++) {
        const uint8_t before = b == 0u ? 0 : b == 1u ? s->peaks[0] : s->peaks[b - 1u] > s->peaks[b - 2u]
                                                                          ? s->peaks[b - 1u]
                                                                          : s->peaks[b - 2u];
        if (s->peaks[b] >= 2u * before + 1u && s->peaks[b] >= loudest / 8u && loudest) {
            starts[count++] = (int32_t)((b ? b - 1u : 0u) << JIM_SAMPLE_PEAK_SHIFT);
        }
    }
    if (count == 0u) {
        return;
    }
    for (unsigned k = 0, h = 0; k < KEYS; k++, h = h + 1u < count ? h + 1u : 0u) { /* the hits again, in order */
        s->parts[k].start = starts[h];
        s->parts[k].end = h + 1u < count ? starts[h + 1u] : (int32_t)s->length;
    }
}

static JIM_COLD void idle(void *state)
{
    drumsampler *s = state;
    s->meter = s->rec.meter;
    s->rec.meter = 0;
    const int recording = s->rec.state == JIM_SAMPLE_REC_ON || s->rec.state == JIM_SAMPLE_REC_FULL;
    if (!recording && s->rec.state == JIM_SAMPLE_REC_OFF && s->peaks_valid < s->length && s->data) {
        uint32_t to = s->peaks_valid + PEAKS_PER_IDLE;
        to = to > s->length ? s->length : to;
        for (uint32_t b = s->peaks_valid >> JIM_SAMPLE_PEAK_SHIFT; (b << JIM_SAMPLE_PEAK_SHIFT) < to; b++) {
            const uint32_t b0 = b << JIM_SAMPLE_PEAK_SHIFT, b1 = b0 + JIM_SAMPLE_PEAK_FRAMES;
            int32_t most = 0;
            for (uint32_t f = b0; f < b1 && f < s->length; f++) {
                const int32_t a = s->data[f] < 0 ? -s->data[f] : s->data[f];
                most = a > most ? a : most;
            }
            s->peaks[b] = (uint8_t)((most >> 7) > 255 ? 255 : most >> 7);
        }
        s->peaks_valid = to;
        s->drawn_version = s->version - 1u;
    }
    if (s->cut_request && !recording && s->peaks_valid >= s->length) {
        s->cut_request = 0;
        cut_at_hits(s);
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
    const drumsampler *s = state;
    /* while a loaded recording's peaks are still being worked out (idle(), a stretch a frame), frames keep coming */
    return s->page == JIM_DRUMSAMPLER_PAGE_SAMPLING || s->peaks_valid < s->length || jim_drumsampler_voices_sounding(state) != 0u;
}

/* ---- the screen ---- */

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

/* A control's name (in its encoder's colour, dim for shift's), its value under it. */
static JIM_COLD void cell(const jim_canvas *c, int x, int y, jim_encoder enc, int shifted, const char *name,
                          const char *value, const char *record)
{
    jim_text(c, x, y, 1, name, shifted ? JIM_UI_DIM : jim_ui_encoder_colour(enc));
    jim_text(c, x, y + JIM_GLYPH_H + 2, 1, value, JIM_UI_TEXT);
    const int w = jim_text_width(1, name) > jim_text_width(1, value) ? jim_text_width(1, name) : jim_text_width(1, value);
    jim_ui_note(record, value, x, y, w, 2 * JIM_GLYPH_H + 2);
}

static JIM_COLD int frame_x(int32_t frame, uint32_t length, int x0, int w)
{
    return length ? x0 + (int)((uint32_t)frame / ((length + (uint32_t)w - 1u) / (uint32_t)w)) : x0;
}

static JIM_COLD void draw_sampling(const drumsampler *s, const jim_canvas *c, jim_rect a)
{
    const int x0 = a.x0 + JIM_UI_MARGIN, x1 = a.x1 - JIM_UI_MARGIN, w = x1 - x0;
    const int bottom = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR;
    char text[32];
    const char *status = s->refused                              ? "memory full"
                         : s->rec.state == JIM_SAMPLE_REC_WAITING ? "waiting for sound"
                         : s->rec.state == JIM_SAMPLE_REC_OFF     ? "hold a key to sample"
                                                                  : "recording";
    jim_text(c, x0, a.y0 + 6, 2, status, s->rec.state == JIM_SAMPLE_REC_OFF ? JIM_UI_TEXT : JIM_UI_ACCENT);
    jim_ui_note("drumsampler.status", status, x0, a.y0 + 6, jim_text_width(2, status), 2 * JIM_GLYPH_H);
    /* where it goes: one key (rec + a key), or the whole kit */
    if (s->rec.state != JIM_SAMPLE_REC_OFF || s->refused) {
        if (s->rec_key < KEYS && !s->refused) {
            jim_str_copy(text, sizeof text, "into key ");
            char n[4];
            jim_decimal(n, (int32_t)s->rec_key + 1);
            jim_str_append(text, sizeof text, n);
        } else {
            jim_str_copy(text, sizeof text, s->refused ? "mic, then a key: the whole kit" : "the whole kit, in 24");
        }
        const int tw = jim_text_width(1, text), tx = x1 - tw, ty = a.y0 + 6 + 2 * JIM_GLYPH_H + 2;
        jim_text(c, tx, ty, 1, text, JIM_UI_DIM);
        jim_ui_note("drumsampler.target", text, tx, ty, tw, JIM_GLYPH_H);
    }
    const int my = a.y0 + 34, mh = 10;
    jim_frame(c, x0, my, x1, my + mh, JIM_UI_LINE);
    const int32_t meter = s->meter > s->rec.meter ? s->meter : s->rec.meter;
    jim_fill(c, x0 + 1, my + 1, x0 + 1 + (w - 2) * meter / 32767, my + mh - 1, JIM_UI_TEXT);
    if (s->threshold) {
        const int tx = x0 + 1 + (w - 2) * s->threshold / (THRESHOLDS - 1);
        jim_fill(c, tx, my - 3, tx + 2, my + mh + 3, jim_ui_encoder_colour(JIM_ENCODER_3));
    }
    jim_ui_note("drumsampler.meter", "", x0, my, w, mh);
    const int ty = my + mh + 8;
    const uint32_t used = s->rec.state == JIM_SAMPLE_REC_OFF || s->rec.state == JIM_SAMPLE_REC_WAITING ? 0 : s->rec.frames;
    jim_fill(c, x0, ty, x1, ty + 3, JIM_UI_LINE);
    const uint32_t room = s->rec.capacity; /* one key's: what's left after the others' */
    if (room >= 441u) {
        jim_fill(c, x0, ty, x0 + (int)((uint32_t)w * (used / 441u) / (room / 441u)), ty + 3, JIM_UI_ACCENT);
    }
    seconds(text, sizeof text, used);
    jim_str_append(text, sizeof text, " / ");
    char most[12];
    seconds(most, sizeof most, room);
    jim_str_append(text, sizeof text, most);
    jim_text(c, x0, ty + 7, 1, text, JIM_UI_DIM);
    jim_ui_note("drumsampler.time", text, x0, ty + 7, jim_text_width(1, text), JIM_GLYPH_H);
    const int row = bottom - 2 * JIM_GLYPH_H - 2, quarter = w / 4;
    if (s->threshold) {
        signed_text(text, sizeof text, (int32_t)s->threshold * 3 - 63, " db");
    } else {
        jim_str_copy(text, sizeof text, "off");
    }
    cell(c, x0 + 2 * quarter, row, JIM_ENCODER_3, 0, "threshold", text, "drumsampler.threshold");
    signed_text(text, sizeof text, s->gain_db, " db");
    cell(c, x0 + 3 * quarter, row, JIM_ENCODER_4, 0, "gain", text, "drumsampler.gain");
    if (!s->capacity) {
        jim_text(c, x0, row, 1, "no memory", JIM_UI_ACCENT);
        jim_ui_note("drumsampler.memory", "none", x0, row, w, JIM_GLYPH_H);
    }
}

static JIM_COLD void draw(const void *state, const struct jim_canvas *canvas)
{
    const drumsampler *s = state;
    const jim_canvas *c = canvas;
    const jim_rect a = jim_ui_safe();
    jim_ui_note("drumsampler.page", s->page == JIM_DRUMSAMPLER_PAGE_SAMPLING ? "sampling" : "kit", a.x0, a.y0, 1, 1);
    if (s->page == JIM_DRUMSAMPLER_PAGE_SAMPLING) {
        draw_sampling(s, c, a);
        return;
    }
    if (s->length == 0u) {
        static const jim_ui_hint hints[] = { { 0, -1, 0, JIM_UI_KEY_MIC, "sample", 0 } };
        jim_ui_empty(c, "no sample", hints, 1);
        return;
    }
    const int x0 = a.x0 + JIM_UI_MARGIN, x1 = a.x1 - JIM_UI_MARGIN, w = x1 - x0;
    const int bottom = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR;
    const int top = a.y0 + 6, height = 44, mid = top + height / 2;
    const jim_drumsampler_part *p = &s->parts[s->current];
    char text[32];

    /* the recording, the key's part bright, its in point green and out point white */
    const int sx = frame_x(p->start, s->length, x0, w), ex = frame_x(p->end, s->length, x0, w);
    for (int x = x0; x < x1 && jim_canvas_rows(c, top, top + height + 1); x++) { /* only where this strip shows */
        const unsigned col = (unsigned)(x - x0) * OVERVIEW / (unsigned)w;
        const int h = s->overview[col] * (height / 2) / 255;
        jim_fill(c, x, mid - h, x + 1, mid + h + 1, x >= sx && x < ex ? JIM_UI_TEXT : JIM_UI_LINE);
    }
    jim_fill(c, sx, top - 3, sx + 1, top + height + 3, jim_ui_encoder_colour(JIM_ENCODER_2));
    jim_fill(c, ex - 1, top - 3, ex, top + height + 3, jim_ui_encoder_colour(JIM_ENCODER_3));
    for (unsigned v = 0; v < VOICES; v++) {
        if (s->voices[v].active) {
            const int px = frame_x(s->voices[v].play.head.index, s->length, x0, w);
            jim_fill(c, px, top, px + 1, top + height, JIM_UI_ACCENT);
        }
    }
    seconds(text, sizeof text, s->length);
    jim_ui_note("drumsampler.length", text, x0, top, w, height);

    /* the 24 keys: each a tick under its part's place in the recording, the edited key's yellow, sounding keys lit */
    unsigned sounding = 0;
    for (unsigned v = 0; v < VOICES; v++) {
        sounding |= s->voices[v].active ? 1u << s->voices[v].key : 0u;
    }
    const int kw = w / 12, ky = top + height + 7, kh = 7;
    for (unsigned k = 0; k < KEYS; k++) {
        const int kx = x0 + (int)(k % 12u) * kw, y = ky + (int)(k / 12u) * (kh + 2);
        const jim_rgb565 colour = k == s->current ? JIM_UI_ACCENT : (sounding >> k) & 1u ? JIM_UI_TEXT : JIM_UI_LINE;
        jim_fill(c, kx + 1, y, kx + kw - 1, y + kh, colour);
    }
    jim_decimal(text, (int32_t)s->current + 1);
    jim_ui_note("drumsampler.key", text, x0, ky, w, 2 * kh + 2);

    /* the key's controls: the encoders' row, shift's under it (dim names), as the guide's orange arrow or number */
    const int row = bottom - 4 * JIM_GLYPH_H - 6, row2 = row + 2 * JIM_GLYPH_H + 5, quarter = w / 4;
    signed_text(text, sizeof text, p->pitch, " st");
    cell(c, x0, row, JIM_ENCODER_1, 0, "pitch", text, "drumsampler.pitch");
    seconds(text, sizeof text, (uint32_t)p->start);
    cell(c, x0 + quarter, row, JIM_ENCODER_2, 0, "in", text, "drumsampler.in");
    seconds(text, sizeof text, (uint32_t)p->end);
    cell(c, x0 + 2 * quarter, row, JIM_ENCODER_3, 0, "out", text, "drumsampler.out");
    static const char *const modes[3] = { "to end", "gate", "loop" };
    cell(c, x0 + 3 * quarter, row, JIM_ENCODER_4, 0, "play", modes[p->mode], "drumsampler.mode");
    cell(c, x0, row2, JIM_ENCODER_1, 1, "direction", p->reverse ? "<- back" : "-> fwd", "drumsampler.direction");
    jim_decimal(text, p->level);
    jim_str_append(text, sizeof text, "%");
    cell(c, x0 + 3 * quarter, row2, JIM_ENCODER_4, 1, "level", text, "drumsampler.level");
}

/* ---- the pages' controls ---- */

static const jim_key_help kit_keys[] = { { JIM_MKEY_MIC, "sample", 0 }, { JIM_MKEY_REC, "held + a key: sample it", 0 },
                                         { 0, 0, 0 } };
static const jim_key_help sampling_keys[] = { { JIM_MKEY_MIC, "back", 0 },
                                              { JIM_MKEY_REC, "held + a key: sample it", 0 }, { 0, 0, 0 } };
static const jim_param_info kit_params[JIM_PARAM_COUNT] = {
    { "pitch", 0 }, { "in", 0 }, { "out", 0 }, { "play mode", 0 },
    { "direction", 0 }, { "in fine", 0 }, { "out fine", 0 }, { "level", 0 },
};
static const char *const kit_taps[JIM_TAP_COUNT] = { 0, 0, 0, "sample", 0, 0, 0, "cut at hits" };
static const char *const kit_help[JIM_HELP_LINES] = { "a key plays its part, knobs edit it", "a new sample is cut in 24",
                                                      0, 0 };
static const jim_param_info sampling_params[JIM_PARAM_COUNT] = {
    { 0, 0 }, { 0, 0 }, { "threshold", 0 }, { "gain", 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 },
};
static const char *const sampling_taps[JIM_TAP_COUNT] = { "back", 0, 0, 0, 0, 0, 0, 0 };
static const char *const sampling_help[JIM_HELP_LINES] = { "hold a key: record while held", "a key here: the whole kit",
                                                           "shift + mic: mic or line", 0 };
static const jim_controls pages[2] = {
    { kit_params, kit_taps, 0xFFu, kit_help, kit_keys },
    { sampling_params, sampling_taps, 0xFFu, sampling_help, sampling_keys },
};

static JIM_COLD const jim_controls *controls(const void *state)
{
    return &pages[((const drumsampler *)state)->page ? 1 : 0];
}

/* ---- for tests and tools ---- */

JIM_COLD uint32_t jim_drumsampler_length(const void *state)
{
    return ((const drumsampler *)state)->length;
}

JIM_COLD unsigned jim_drumsampler_page(const void *state)
{
    return ((const drumsampler *)state)->page;
}

JIM_COLD unsigned jim_drumsampler_recording(const void *state)
{
    return ((const drumsampler *)state)->rec.state;
}

JIM_COLD unsigned jim_drumsampler_current_key(const void *state)
{
    return ((const drumsampler *)state)->current;
}

JIM_COLD unsigned jim_drumsampler_voices_sounding(const void *state)
{
    const drumsampler *s = state;
    unsigned n = 0;
    for (unsigned v = 0; v < VOICES; v++) {
        n += s->voices[v].active;
    }
    return n;
}

JIM_COLD jim_drumsampler_part jim_drumsampler_part_of(const void *state, unsigned key)
{
    return ((const drumsampler *)state)->parts[key % KEYS];
}

const jim_module jim_engine_drumsampler = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH,
    .id = "org.jimos.drumsampler",
    .name = "drumsampler",
    .state_size = sizeof(drumsampler),
    .state_align = _Alignof(drumsampler),
    .bulk_size = BULK_BYTES,
    .keys = JIM_MKEY_BIT(JIM_MKEY_MIC) | JIM_MKEY_BIT(JIM_MKEY_REC),
    .endless = 0xFFu, /* all eight: they edit the key played last */
    .params = {
        { "pitch", 0 }, { "in", 0 }, { "out", 0 }, { "play mode", 0 },
        { "direction", 0 }, { "in fine", 0 }, { "out fine", 0 }, { "level", 0 },
    },
    .taps = { 0, 0, 0, "sample", 0, 0, 0, "cut at hits" },
    .help = { "a key plays its part, knobs edit it", "a new sample is cut in 24" },
    .key_help = kit_keys,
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
