/*
 * The synth channel's expression page (ADR 0020, section 3; E283; the OP-1 guide's envelope and play mode screens,
 * v2.2 p. 9). Three pages (E295), the first as the guide's:
 *
 *   envelope   attack, decay, sustain, release; with shift: play mode, glide, unison, bend range
 *   notes      voices, note priority, glide when, glide by; with shift: velocity, velocity on the times, key
 *              tracking of the level and of the times
 *   tuning     a note, its cents, the reference (A), a scale; with shift: fine cents, fine A, the scale's root
 *   per-note   a note's own bend range and what its pressure does (E314, E325: per-note expression, from an MPE
 *              controller or a keyboard with poly aftertouch); the bend glide (E352: how long every bend takes to
 *              arrive, the channel's and a note's own), free or, with white's click, synced to the tempo as the
 *              LFO's speed is; nothing with shift
 *
 * An orange click goes to the next page, a blue click back (the kit's rule for clicks); the page is the first again
 * whenever it is opened.
 *
 * The settings are the core's (the expression service, jim/module.h): this module keeps none. It draws what the
 * state says and asks for a change when an encoder turns; the instruments read the same state and play by it
 * (jim/dsp/voice.h). Everything here is off the audio path's work: no process().
 *
 * The envelope (E292). The core holds a curve (jim/dsp/curve.h), not four stages: attack, decay, sustain and release
 * are this page's own idea. Their four knobs are the expression's first four settings, which the core keeps for the
 * page and plays nothing by. The curve is always the one the four make (jim_curve_classic: a line up in the attack's
 * time, an exponential fall to the sustain level, the wait, an exponential fall to nothing): whenever the expression
 * changed (a knob turned, a sound loaded), background() makes it from the four and, if the core plays another, asks
 * for it (a shape is asked from the main loop). So a sound saved between a knob's turn and its curve, or one made
 * with another expression module, plays by this page's four values as soon as it is loaded.
 *
 * The tuning (E293) is the core's too: twelve offsets and a reference. The page keeps a copy to change (a shape is
 * asked whole, from the module's own memory), taken from the state whenever it changed there; a scale is a table
 * here, written into the twelve from its root.
 */
#include "jim/engines/playstyle.h"

#include "jim/dsp/voice.h"
#include "jim/gfx.h"
#include "jim/ui.h"

#define GRID 100 /* a continuous setting's steps, one a detent */
enum { ATTACK, DECAY, SUSTAIN, RELEASE }; /* the page's own four values (JIM_EXPRESSION_OWN) */
enum { PAGE_ENVELOPE, PAGE_NOTES, PAGE_TUNING, PAGE_PER_NOTE, PAGES };
#define NO_SETTING 0xFFu /* a control the page leaves unused */
#define ROW JIM_PARAM_COUNT /* a page's controls: four encoders, and four with shift */

/* The tuning page's controls, in the place of settings. */
enum { TUNE_NOTE, TUNE_CENTS, TUNE_A, TUNE_SCALE, TUNE_NONE, TUNE_FINE, TUNE_A_FINE, TUNE_ROOT };
#define CENTS_MAX 1000 /* tenths of a cent a note is moved here: a semitone either way */
#define A_MIN 4000     /* the reference, tenths of a hertz */
#define A_MAX 4800

/* The scales: each note's distance from equal temperament, tenths of a cent, from the root. */
enum { SCALE_EQUAL, SCALE_JUST, SCALE_PYTHAGOREAN, SCALE_MEANTONE, SCALE_WERCKMEISTER, SCALES, SCALE_CUSTOM = SCALES };
static const int16_t scales[SCALES][12] = {
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 0, 117, 39, 156, -137, -20, -98, 20, 137, -156, 176, -117 },    /* five-limit just intonation */
    { 0, 137, 39, -59, 78, -20, 117, 20, 156, 59, -39, 98 },          /* fifths of 3:2 */
    { 0, -240, -68, 103, -137, 34, -205, -34, -274, -103, 68, -171 }, /* quarter-comma meantone */
    { 0, -98, -78, -59, -98, -20, -117, -39, -78, -117, -39, -78 },   /* Werckmeister III */
};
static const char *const scale_names[SCALES + 1] = { "equal", "just", "pythagorean", "meantone", "werckmeister",
                                                     "custom" };
static const char *const note_names[12] = { "c", "c#", "d", "d#", "e", "f", "f#", "g", "g#", "a", "a#", "b" };

typedef struct page {
    const jim_expression_service *style;
    /* the last change asked for, until the state shows it (its serial moves on): a second turn before then counts
     * from this, not from the state's older value */
    uint32_t asked_at;
    uint8_t asked_setting;
    q15 asked_value;
    uint8_t shift;   /* held: the page's second row */
    uint8_t at;      /* the page shown */
    uint32_t switched_ms; /* when the page last changed (jim_ui_time) */
    uint8_t reshape; /* the expression changed: the curve of its four to make and compare (background) */
    uint8_t retune;  /* the tuning changed here: to ask for (background) */
    uint8_t note;    /* the tuning page's note, 0 (C) to 11 */
    uint8_t scale;   /* the scale the tuning is, or SCALE_CUSTOM */
    uint8_t root;    /* and its root */
    uint16_t shapes; /* the state's shapes when the tuning was last taken from it */
    q15 bend_free;   /* E352: the bend glide's last free value and synced one here, for white's click between them */
    q15 bend_synced;
    uint32_t seen;   /* the expression's serial when the curve was last compared */
    jim_curve curve; /* the curve asked for: in the page's own memory, where the core reads it */
    jim_tuning tuning; /* the tuning shown, and asked for */
} page;

static const char *const mode_names[] = { "poly", "mono", "legato", "unison", 0 };
static const char *const priority_names[] = { "last", "lowest", "highest", 0 };

/* A page's controls as the expression's settings (the tuning page's: its own). */
static const uint8_t setting_of[PAGES][ROW] = {
    { ATTACK, DECAY, SUSTAIN, RELEASE, JIM_VOICE_MODE, JIM_VOICE_GLIDE, JIM_VOICE_DETUNE, JIM_VOICE_BEND_RANGE },
    { JIM_VOICE_COUNT, JIM_VOICE_PRIORITY, JIM_VOICE_GLIDE_WHEN, JIM_VOICE_GLIDE_KIND, JIM_VOICE_VELOCITY,
      JIM_VOICE_VELOCITY_TIME, JIM_VOICE_KEY_LEVEL, JIM_VOICE_KEY_TIME },
    { TUNE_NOTE, TUNE_CENTS, TUNE_A, TUNE_SCALE, TUNE_NONE, TUNE_FINE, TUNE_A_FINE, TUNE_ROOT },
    { JIM_VOICE_NOTE_BEND_RANGE, JIM_VOICE_PRESSURE, JIM_VOICE_BEND_GLIDE, NO_SETTING, NO_SETTING, NO_SETTING,
      NO_SETTING, NO_SETTING },
};

static const jim_param_info page_params[PAGES][JIM_PARAM_COUNT] = {
    { { "attack", 0 }, { "decay", 0 }, { "sustain", 0 }, { "release", 0 },
      { "play mode", 0 }, { "glide", 0 }, { "unison", 0 }, { "bend range", 0 } },
    { { "voices", 0 }, { "priority", 0 }, { "glide on", 0 }, { "glide by", 0 },
      { "velocity", 0 }, { "vel times", 0 }, { "key level", 0 }, { "key times", 0 } },
    { { "note", 0 }, { "cents", 0 }, { "a", 0 }, { "scale", 0 },
      { 0, 0 }, { "fine cents", 0 }, { "fine a", 0 }, { "root", 0 } },
    { { "note bend", 0 }, { "pressure", 0 }, { "bend glide", 0 } }, /* the rest unused (ADR 0020, section 4) */
};
static const char *const page_taps[PAGES][JIM_TAP_COUNT] = {
    { 0, 0, 0, "notes", 0, 0, 0, 0 },
    { "envelope", 0, 0, "tuning", 0, 0, 0, 0 },
    { "notes", 0, 0, "per-note", 0, 0, 0, 0 },
    { "tuning", 0, "tempo sync", 0, 0, 0, 0, 0 },
};
#define TAP_SYNC 2u /* white's click on the per-note page: the bend glide free or synced (E352) */
static const char *const page_help[JIM_HELP_LINES] = { "shift + left, right: bend", 0, 0, 0 };
static const jim_controls page_controls[PAGES] = {
    { page_params[PAGE_ENVELOPE], page_taps[PAGE_ENVELOPE], 0xFFu, page_help, 0 },
    { page_params[PAGE_NOTES], page_taps[PAGE_NOTES], 0xFFu, page_help, 0 },
    { page_params[PAGE_TUNING], page_taps[PAGE_TUNING], 0xFFu, page_help, 0 },
    { page_params[PAGE_PER_NOTE], page_taps[PAGE_PER_NOTE], 0xFFu, page_help, 0 },
};

static JIM_COLD const jim_controls *controls(const void *state)
{
    const page *p = state;
    return &page_controls[p->at < PAGES ? p->at : 0];
}

static JIM_COLD void init(void *state, const jim_module_config *config)
{
    page *p = state;
    p->style = config ? config->expression : 0;
    p->asked_at = 0;
    p->shift = 0;
    p->at = PAGE_ENVELOPE;
    p->reshape = 1;
    p->retune = 0;
    p->note = 9; /* A */
    p->scale = SCALE_EQUAL;
    p->root = 0;
    p->shapes = 0;
    p->seen = 0;
    p->tuning = (jim_tuning){ { 0 }, 0, 0 };
    p->bend_free = JIM_VOICE_INITIAL_BEND_GLIDE;
    p->bend_synced = JIM_VOICE_BEND_SYNCED(1); /* 1/16 */
}

/* E352: the bend glide turned `delta` detents: free, a step of the grid of 101 over its half; synced, a division. */
static JIM_COLD q15 turned_bend(q15 now, int delta)
{
    if (now >= JIM_VOICE_BEND_SYNC) {
        const int last = (int)JIM_VOICE_BEND_DIVISIONS - 1;
        int i = (int)(((now - JIM_VOICE_BEND_SYNC) * last + 8191) / 16383) + delta;
        i = i < 0 ? 0 : i > last ? last : i;
        return JIM_VOICE_BEND_SYNCED(i);
    }
    int i = (int)(((now < 0 ? 0 : now) * 100 + 8191) / 16383) + delta;
    i = i < 0 ? 0 : i > 100 ? 100 : i;
    return JIM_VOICE_BEND_FREE(i);
}

/* How many steps a setting's travel has: a choice's, or the grid's. */
static JIM_COLD int steps_of(unsigned setting)
{
    switch (setting) {
    case JIM_VOICE_MODE: return (int)JIM_VOICE_MODES - 1;
    case JIM_VOICE_PRIORITY: return (int)JIM_VOICE_PRIORITIES - 1;
    case JIM_VOICE_GLIDE_WHEN:
    case JIM_VOICE_GLIDE_KIND: return 1;
    case JIM_VOICE_COUNT: return (int)JIM_VOICES - 1;
    case JIM_VOICE_PRESSURE: return (int)JIM_VOICE_PRESSURES - 1;
    case JIM_VOICE_NOTE_BEND_RANGE: return 96; /* a semitone a detent */
    default: return GRID;
    }
}

/* A setting turned `delta` detents from `now`: a choice one a detent, the others one step of the grid. */
static JIM_COLD q15 turned(unsigned setting, q15 now, int delta)
{
    if (setting == JIM_VOICE_BEND_GLIDE) {
        return turned_bend(now, delta);
    }
    const int32_t v = now < 0 ? 0 : now;
    const int steps = steps_of(setting);
    int i = (int)((v * steps + Q15_MAX / 2) / Q15_MAX) + delta;
    i = i < 0 ? 0 : i > steps ? steps : i;
    return (q15)(i * Q15_MAX / steps);
}

/* ---- the tuning ---- */

/* The reference as A's frequency, tenths of a hertz: 4400 x 2^(reference / 12000). */
static JIM_COLD int32_t a_of(int32_t reference)
{
    const uint32_t octaves = (uint32_t)((reference * 65536) / 12000 + (8 << 16)); /* Q16, 8 added to stay positive */
    return (int32_t)((4400u * (jim_curve_exp2_q16(octaves) >> 8) + 32768u) >> 16);
}

/* The first reference whose A is `tenths_hz` or more (a_of rises with it: halved until found). */
static JIM_COLD int32_t first_at(int32_t tenths_hz)
{
    int32_t lo = -2000, hi = 2000; /* A from 392 to 494 Hz */
    while (lo < hi) {
        const int32_t mid = lo + (hi - lo) / 2;
        if (a_of(mid) < tenths_hz) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

/* The reference for an A of `tenths_hz`: the middle of those that show it (a tenth of a hertz is about four of the
 * reference's steps), so 440.0 is 0 exactly. */
static JIM_COLD int32_t reference_of(int32_t tenths_hz)
{
    const int32_t first = first_at(tenths_hz), last = first_at(tenths_hz + 1) - 1;
    const int32_t sum = first + last;
    return (sum < 0 ? sum - 1 : sum) / 2; /* halved towards the lower: the same either side of 0 */
}

/* The scale and root the twelve offsets are, if any. */
static JIM_COLD void find_scale(page *p)
{
    for (unsigned s = 0; s < SCALES; s++) {
        for (unsigned root = 0; root < (s == SCALE_EQUAL ? 1u : 12u); root++) {
            unsigned same = 0;
            for (unsigned i = 0; i < 12u; i++) {
                same += p->tuning.offset[(root + i) % 12u] == scales[s][i];
            }
            if (same == 12u) {
                p->scale = (uint8_t)s;
                p->root = (uint8_t)(s == SCALE_EQUAL ? p->root : root);
                return;
            }
        }
    }
    p->scale = SCALE_CUSTOM;
}

static JIM_COLD void write_scale(page *p)
{
    if (p->scale < SCALES) {
        for (unsigned i = 0; i < 12u; i++) {
            p->tuning.offset[(p->root + i) % 12u] = scales[p->scale][i];
        }
    }
}

static JIM_COLD int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static JIM_COLD void turn_tuning(page *p, unsigned control, int delta)
{
    jim_tuning *t = &p->tuning;
    const jim_tuning before = *t;
    switch (control) {
    case TUNE_NOTE: p->note = (uint8_t)clamp(p->note + delta, 0, 11); break;
    case TUNE_CENTS:
    case TUNE_FINE:
        t->offset[p->note] = (int16_t)clamp(t->offset[p->note] + delta * (control == TUNE_CENTS ? 10 : 1),
                                            -CENTS_MAX, CENTS_MAX);
        break;
    case TUNE_A: { /* a hertz a detent, on whole hertz */
        const int32_t now = a_of(t->reference);
        t->reference = (int16_t)reference_of(clamp((now + 5) / 10 * 10 + delta * 10, A_MIN, A_MAX));
        break;
    }
    case TUNE_A_FINE: t->reference = (int16_t)reference_of(clamp(a_of(t->reference) + delta, A_MIN, A_MAX)); break;
    case TUNE_SCALE:
        p->scale = (uint8_t)clamp((p->scale >= SCALES ? (delta < 0 ? (int)SCALES : -1) : (int)p->scale) + delta, 0,
                                  (int)SCALES - 1);
        write_scale(p);
        break;
    case TUNE_ROOT:
        p->root = (uint8_t)clamp(p->root + delta, 0, 11);
        write_scale(p);
        break;
    default: break;
    }
    for (unsigned i = 0; i < 12u; i++) {
        p->retune |= t->offset[i] != before.offset[i];
    }
    p->retune |= t->reference != before.reference;
    if (control == TUNE_CENTS || control == TUNE_FINE) {
        find_scale(p);
    }
}

/* A setting asked for, counted from the last ask until the state shows it. */
static JIM_COLD void ask(page *p, unsigned setting, q15 from, q15 to, uint32_t serial)
{
    if (to != from && jim_expression_set(p->style, setting, to) == 0) {
        p->asked_at = serial;
        p->asked_setting = (uint8_t)setting;
        p->asked_value = to;
        p->reshape |= setting < JIM_EXPRESSION_OWN;
    }
}

/* The setting now: the one asked for until the state shows it, else the state's. */
static JIM_COLD q15 now_of(const page *p, unsigned setting, uint32_t serial)
{
    return p->asked_at == serial && p->asked_setting == setting ? p->asked_value : p->style->state->setting[setting];
}

/* E352: the bend glide's value remembered in its half (white's click goes back to it). */
static JIM_COLD void remember_bend(page *p, q15 v)
{
    if (v >= JIM_VOICE_BEND_SYNC) {
        p->bend_synced = v;
    } else {
        p->bend_free = v;
    }
}

static JIM_COLD void handle_event(void *state, const jim_event *event)
{
    page *p = state;
    if (event->type == JIM_EVENT_KEY && event->param == JIM_MKEY_SHIFT) {
        p->shift = event->velocity != 0;
    } else if (event->type == JIM_EVENT_SHOWN) {
        p->at = PAGE_ENVELOPE; /* opened or left: the first page, as the guide's T2 */
        p->switched_ms = jim_ui_time() - 0x10000u; /* opened: no name shown, only on a switch */
    } else if (event->type == JIM_EVENT_TAP) {
        if (event->param == 3u && p->at + 1u < PAGES) { /* an orange click: the next page */
            p->at++;
            p->switched_ms = jim_ui_time(); /* its name shows a moment (jim_ui_pages) */
        } else if (event->param == 0u && p->at > 0u) { /* a blue click: back */
            p->at--;
            p->switched_ms = jim_ui_time();
        } else if (event->param == TAP_SYNC && p->at == PAGE_PER_NOTE && p->style &&
                   JIM_VOICE_BEND_GLIDE < p->style->state->count) { /* white's click: free or synced, as the LFO's */
            const uint32_t serial = p->style->state->serial;
            const q15 from = now_of(p, JIM_VOICE_BEND_GLIDE, serial);
            remember_bend(p, from);
            ask(p, JIM_VOICE_BEND_GLIDE, from, from >= JIM_VOICE_BEND_SYNC ? p->bend_free : p->bend_synced, serial);
        }
    } else if (event->type == JIM_EVENT_TURN && p->style && event->param < ROW && p->at < PAGES) {
        const unsigned setting = setting_of[p->at][event->param];
        if (p->at == PAGE_TUNING) {
            turn_tuning(p, setting, event->value);
            return;
        }
        const jim_expression_status *s = p->style->state;
        if (setting >= s->count) {
            return;
        }
        const uint32_t serial = s->serial;
        const q15 from = now_of(p, setting, serial);
        const q15 to = turned(setting, from, event->value);
        if (setting == JIM_VOICE_BEND_GLIDE) {
            remember_bend(p, to);
        }
        ask(p, setting, from, to, serial);
    }
}

/* The tuning: asked for when it changed here, else taken from the state when it changed there. */
static JIM_COLD void follow_tuning(page *p, const jim_expression_status *s)
{
    if (p->retune) {
        if (jim_expression_set_tuning(p->style, &p->tuning) == 0) {
            p->retune = 0;
        }
        return;
    }
    const uint16_t shapes = s->shapes;
    if (shapes != p->shapes && s->tuning) {
        const jim_tuning t = *s->tuning;
        if (s->shapes == shapes && jim_tuning_ok(&t)) { /* read whole */
            p->tuning = t;
            p->shapes = shapes;
            find_scale(p);
        }
    }
}

/* Every main-loop pass, the page shown or not: after the expression changed, the curve its four values make is
 * compared with the one the core plays, and asked for if they differ. The four as the state has them, the one just
 * asked for as it was asked. Nothing changed: a few loads and compares. */
static JIM_COLD void background(void *state)
{
    page *p = state;
    if (!p->style) {
        return;
    }
    const jim_expression_status *s = p->style->state;
    const uint32_t serial = s->serial;
    follow_tuning(p, s);
    if (!p->reshape && serial == p->seen) {
        return;
    }
    q15 v[JIM_EXPRESSION_OWN];
    for (unsigned i = 0; i < JIM_EXPRESSION_OWN; i++) {
        v[i] = p->asked_at == serial && p->asked_setting == i ? p->asked_value : s->setting[i];
    }
    jim_curve_classic(&p->curve, v[ATTACK], v[DECAY], v[SUSTAIN], v[RELEASE]);
    const int same = s->curve && jim_curve_same(s->curve, &p->curve);
    if (s->serial != serial) {
        return; /* it changed under the reading: the next pass reads it whole */
    }
    if (same || jim_expression_set_curve(p->style, &p->curve) == 0) {
        p->reshape = 0;
        p->seen = serial; /* asked: the curve's arrival moves the serial on, and it is compared once more */
    }
}

/* ---- words ---- */

/* "4.8 ms", "120 ms", "2.3 s", "10 s" from microseconds. */
static JIM_COLD void format_time(uint32_t us, char *out, int max)
{
    char n[12];
    if (us < 10000u) { /* under 10 ms: a tenth */
        const uint32_t tenths = (us + 50u) / 100u;
        jim_decimal(n, (int32_t)(tenths / 10u));
        jim_str_copy(out, max, n);
        jim_str_append(out, max, ".");
        jim_decimal(n, (int32_t)(tenths % 10u));
        jim_str_append(out, max, n);
        jim_str_append(out, max, " ms");
    } else if (us < 1000000u) {
        jim_decimal(n, (int32_t)((us + 500u) / 1000u));
        jim_str_copy(out, max, n);
        jim_str_append(out, max, " ms");
    } else {
        const uint32_t tenths = (us + 50000u) / 100000u;
        jim_decimal(n, (int32_t)(tenths / 10u));
        jim_str_copy(out, max, n);
        if (tenths < 100u) {
            jim_str_append(out, max, ".");
            jim_decimal(n, (int32_t)(tenths % 10u));
            jim_str_append(out, max, n);
        }
        jim_str_append(out, max, " s");
    }
}

/* "+3.9", "-13.7", "0.0" from tenths; `unit` after it. */
static JIM_COLD void format_tenths(int32_t tenths, int sign, const char *unit, char *out, int max)
{
    char n[12];
    const int32_t m = tenths < 0 ? -tenths : tenths;
    jim_str_copy(out, max, tenths < 0 ? "-" : sign && tenths > 0 ? "+" : "");
    jim_decimal(n, m / 10);
    jim_str_append(out, max, n);
    jim_str_append(out, max, ".");
    jim_decimal(n, m % 10);
    jim_str_append(out, max, n);
    jim_str_append(out, max, unit);
}

/* A setting's value as the page shows it: "4.8 ms", "2.3 s", "70%", "mono", "off", "15 cents", "2 st", "lowest",
 * "always", "+40%". */
static JIM_COLD void format(unsigned setting, q15 value, char *out, int max)
{
    const uint32_t shown = setting == ATTACK ? jim_curve_line_knob_us(value)
                           : setting == DECAY || setting == RELEASE ? jim_curve_fall_knob_us(value)
                           : setting == SUSTAIN ? ((uint32_t)(value < 0 ? 0 : value) * 1000u + Q15_MAX / 2) / Q15_MAX
                           : jim_voice_shown(setting, value);
    char n[12];
    switch (setting) {
    case ATTACK:
    case DECAY:
    case RELEASE: format_time(shown, out, max); break;
    case JIM_VOICE_GLIDE:
        if (shown) {
            format_time(shown, out, max);
        } else {
            jim_str_copy(out, max, "off");
        }
        break;
    case SUSTAIN:
    case JIM_VOICE_VELOCITY:
        jim_decimal(n, (int32_t)((shown + 5u) / 10u));
        jim_str_copy(out, max, n);
        jim_str_append(out, max, "%");
        break;
    case JIM_VOICE_MODE: jim_str_copy(out, max, mode_names[shown < JIM_VOICE_MODES ? shown : 0]); break;
    case JIM_VOICE_DETUNE:
        jim_decimal(n, (int32_t)((shown + 5u) / 10u));
        jim_str_copy(out, max, n);
        jim_str_append(out, max, " cents");
        break;
    case JIM_VOICE_BEND_RANGE:
    case JIM_VOICE_NOTE_BEND_RANGE:
        jim_decimal(n, (int32_t)shown);
        jim_str_copy(out, max, n);
        jim_str_append(out, max, " st");
        break;
    case JIM_VOICE_COUNT:
        jim_decimal(n, (int32_t)shown);
        jim_str_copy(out, max, n);
        break;
    case JIM_VOICE_PRIORITY: jim_str_copy(out, max, priority_names[shown < JIM_VOICE_PRIORITIES ? shown : 0]); break;
    case JIM_VOICE_GLIDE_WHEN: jim_str_copy(out, max, shown ? "legato" : "always"); break;
    case JIM_VOICE_GLIDE_KIND: jim_str_copy(out, max, shown ? "rate" : "time"); break;
    case JIM_VOICE_PRESSURE: jim_str_copy(out, max, shown ? "level" : "off"); break;
    case JIM_VOICE_BEND_GLIDE: /* E352: "off" (at once), "11 ms", "1/16", "1 bar" */
        if (shown & JIM_VOICE_SHOWN_SYNCED) {
            static const char *const divisions[JIM_VOICE_BEND_DIVISIONS] = { "1/32", "1/16", "1/8", "1/4", "1/2",
                                                                              "1 bar" };
            const uint32_t d = shown & ~JIM_VOICE_SHOWN_SYNCED;
            jim_str_copy(out, max, divisions[d < JIM_VOICE_BEND_DIVISIONS ? d : 0]);
        } else if (shown) {
            format_time(shown, out, max);
        } else {
            jim_str_copy(out, max, "off");
        }
        break;
    case JIM_VOICE_VELOCITY_TIME:
    case JIM_VOICE_KEY_LEVEL:
    case JIM_VOICE_KEY_TIME: { /* centred: 1000 is none */
        const int32_t percent = ((int32_t)shown - 1000 + ((int32_t)shown < 1000 ? -5 : 5)) / 10;
        if (percent == 0) {
            jim_str_copy(out, max, "off");
        } else {
            jim_decimal(n, percent < 0 ? -percent : percent);
            jim_str_copy(out, max, percent < 0 ? "-" : "+");
            jim_str_append(out, max, n);
            jim_str_append(out, max, "%");
        }
        break;
    }
    default: jim_str_copy(out, max, ""); break;
    }
}

/* One of the tuning page's values: "a", "-13.7", "440.0 hz", "just", "d". */
static JIM_COLD void format_tuning(const page *p, unsigned control, char *out, int max)
{
    switch (control) {
    case TUNE_NOTE: jim_str_copy(out, max, note_names[p->note % 12u]); break;
    case TUNE_CENTS:
    case TUNE_FINE: format_tenths(p->tuning.offset[p->note % 12u], 1, "", out, max); break;
    case TUNE_A:
    case TUNE_A_FINE: format_tenths(a_of(p->tuning.reference), 0, " hz", out, max); break;
    case TUNE_SCALE: jim_str_copy(out, max, scale_names[p->scale <= SCALES ? p->scale : SCALES]); break;
    case TUNE_ROOT: jim_str_copy(out, max, note_names[p->root % 12u]); break;
    default: jim_str_copy(out, max, ""); break;
    }
}

/* ---- pictures ---- */

/* (1 - t)^3 for t = i / w, Q15: the drawn shape of an exponential fall (decay, release). */
static JIM_COLD int32_t fall(int i, int w)
{
    const int32_t u = ((w - i) * 32768) / (w > 0 ? w : 1);
    return (((u * u) >> 15) * u) >> 15;
}

/* One step of the curve: a 2-pixel dot at level `level` (Q15) in column x, joined to the last one's row. */
static JIM_COLD void plot(const jim_canvas *c, int x, int level, int y_top, int y_bottom, int *last_y,
                          jim_rgb565 colour)
{
    const int y = y_bottom - (int)(((int32_t)level * (y_bottom - y_top)) >> 15);
    const int from = *last_y < 0 ? y : *last_y;
    const int lo = from < y ? from : y, hi = from < y ? y : from;
    jim_fill(c, x, lo, x + 2, hi + 2, colour);
    *last_y = y;
}

/* The envelope as the guide draws it (p. 9): a rise, a fall to the sustain level, the level held, a fall to nothing,
 * each part in its encoder's colour, its width following its knob. */
static JIM_COLD void draw_curve(const jim_canvas *c, const q15 *v, int x0, int x1, int y0, int y1)
{
    const int w = x1 - x0, quarter = w / 4;
    int widths[3];
    const int knobs[3] = { v[ATTACK], v[DECAY], v[RELEASE] };
    for (int i = 0; i < 3; i++) {
        const int k = knobs[i] < 0 ? 0 : knobs[i];
        widths[i] = 4 + (int)(((int32_t)k * (quarter - 4)) >> 15);
    }
    const int sustain = v[SUSTAIN] < 0 ? 0 : v[SUSTAIN];
    const int hold = w - widths[0] - widths[1] - widths[2] - 2;
    jim_fill(c, x0, y1 + 2, x1, y1 + 3, JIM_UI_LINE);
    int x = x0, last = -1;
    for (int i = 0; i < widths[0]; i++) {
        plot(c, x++, (i * 32767) / widths[0], y0, y1, &last, jim_ui_encoder_colour(JIM_ENCODER_1));
    }
    for (int i = 0; i <= widths[1]; i++) {
        plot(c, x++, sustain + (int)(((32767 - sustain) * fall(i, widths[1])) >> 15), y0, y1, &last,
             jim_ui_encoder_colour(JIM_ENCODER_2));
    }
    for (int i = 0; i < hold; i++) {
        plot(c, x++, sustain, y0, y1, &last, jim_ui_encoder_colour(JIM_ENCODER_3));
    }
    for (int i = 0; i <= widths[2] && x < x1 - 1; i++) {
        plot(c, x++, (int)((sustain * fall(i, widths[2])) >> 15), y0, y1, &last,
             jim_ui_encoder_colour(JIM_ENCODER_4));
    }
}

/* A box's outline, a pixel wide. */
static JIM_COLD void outline(const jim_canvas *c, int x0, int y0, int x1, int y1, jim_rgb565 colour)
{
    jim_fill(c, x0, y0, x1, y0 + 1, colour);
    jim_fill(c, x0, y1 - 1, x1, y1, colour);
    jim_fill(c, x0, y0, x0 + 1, y1, colour);
    jim_fill(c, x1 - 1, y0, x1, y1, colour);
}

/* The notes page: over each encoder what it sets. The voices as eight boxes, those in use lit; the priority as
 * three held notes (low, high, then one between), the one that sounds lit; when a note glides as two notes, apart
 * (always) or overlapping (legato); how it glides as the pitch's path, bent (a time) or straight (a rate). */
static JIM_COLD void draw_notes(const jim_canvas *c, const q15 *v, int x0, int cell, int y0, int y1)
{
    const jim_rgb565 blue = jim_ui_encoder_colour(JIM_ENCODER_1), green = jim_ui_encoder_colour(JIM_ENCODER_2);
    const jim_rgb565 white = jim_ui_encoder_colour(JIM_ENCODER_3), orange = jim_ui_encoder_colour(JIM_ENCODER_4);
    const int mid = (y0 + y1) / 2;
    /* voices */
    const int count = (int)jim_voice_shown(JIM_VOICE_COUNT, v[JIM_VOICE_COUNT]);
    for (int i = 0; i < (int)JIM_VOICES; i++) {
        const int bx = x0 + (cell - 4 * 14) / 2 + (i % 4) * 14, by = mid - 14 + (i / 4) * 14;
        if (i < count) {
            jim_fill(c, bx, by, bx + 11, by + 11, blue);
        } else {
            outline(c, bx, by, bx + 11, by + 11, JIM_UI_LINE);
        }
    }
    /* priority: three notes in the order played */
    const int priority = (int)jim_voice_shown(JIM_VOICE_PRIORITY, v[JIM_VOICE_PRIORITY]);
    static const int8_t heights[3] = { 12, -14, -1 };          /* low, high, between */
    static const uint8_t heard[JIM_VOICE_PRIORITIES] = { 2, 0, 1 }; /* last, lowest, highest */
    for (int i = 0; i < 3; i++) {
        const int nx = x0 + cell + (cell - 3 * 18) / 2 + i * 18, ny = mid + heights[i];
        if (i == heard[priority < (int)JIM_VOICE_PRIORITIES ? priority : 0]) {
            jim_fill(c, nx, ny, nx + 14, ny + 5, green);
        } else {
            outline(c, nx, ny, nx + 14, ny + 5, JIM_UI_DIM);
        }
    }
    /* glide when: two notes, apart or overlapping */
    const int legato = (int)jim_voice_shown(JIM_VOICE_GLIDE_WHEN, v[JIM_VOICE_GLIDE_WHEN]);
    const int gx = x0 + 2 * cell + (cell - 52) / 2;
    jim_fill(c, gx, mid + 6, gx + (legato ? 32 : 22), mid + 10, white);
    jim_fill(c, gx + 26, mid - 8, gx + 52, mid - 4, white);
    /* glide by: the pitch's path between them */
    const int rate = (int)jim_voice_shown(JIM_VOICE_GLIDE_KIND, v[JIM_VOICE_GLIDE_KIND]);
    const int px = x0 + 3 * cell + (cell - 52) / 2;
    int last = -1;
    for (int i = 0; i < 12; i++) {
        plot(c, px + i, 0, mid - 10, mid + 10, &last, orange);
    }
    for (int i = 0; i <= 28; i++) {
        const int level = rate ? (i * 32767) / 28 : 32767 - (int)fall(i, 28);
        plot(c, px + 12 + i, level, mid - 10, mid + 10, &last, orange);
    }
    for (int i = 0; i < 10; i++) {
        plot(c, px + 41 + i, 32767, mid - 10, mid + 10, &last, orange);
    }
}

/* A line across a small graph from `left` to `right` (Q15 heights). */
static JIM_COLD void graph(const jim_canvas *c, int x, int w, int y0, int y1, int left, int right, jim_rgb565 colour)
{
    jim_fill(c, x, y1 + 2, x + w, y1 + 3, JIM_UI_LINE);
    int last = -1;
    for (int i = 0; i < w - 1; i++) {
        int level = left + (int)(((int32_t)(right - left) * i) / (w - 2));
        level = level < 0 ? 0 : level > 32767 ? 32767 : level;
        plot(c, x + i, level, y0, y1, &last, colour);
    }
}

/* The notes page with shift: four small graphs, each over its encoder. A note's level against its velocity (soft at
 * the left); the curve's speed against velocity (level: as written); the level and the speed against the key (low
 * at the left, middle C in the middle). */
static JIM_COLD void draw_touch(const jim_canvas *c, const q15 *v, int x0, int cell, int y0, int y1)
{
    const int w = 56, pad = (cell - w) / 2;
    const int amount = v[JIM_VOICE_VELOCITY] < 0 ? 0 : v[JIM_VOICE_VELOCITY];
    graph(c, x0 + pad, w, y0, y1, 32767 - amount, 32767, jim_ui_encoder_colour(JIM_ENCODER_1));
    for (int e = 1; e < JIM_ENCODER_COUNT; e++) {
        const unsigned s = (unsigned)(JIM_VOICE_VELOCITY + e);
        const int tilt = ((v[s] < 0 ? 0 : v[s]) - JIM_VOICE_CENTRE); /* -16383..16384: the line's lean */
        /* velocity on the times: the soft end slower (lower) with the setting up, 127 as written; the key's: about
         * the middle */
        const int left = 16384 - tilt, right = e == 1 ? 16384 : 16384 + tilt;
        graph(c, x0 + e * cell + pad, w, y0, y1, left, right, jim_ui_encoder_colour((jim_encoder)e));
    }
}

/* The tuning page: the twelve notes along a line, each one's distance from equal temperament a bar up or down from
 * it (50 cents the whole height), the note chosen marked in blue and its bar green. */
static JIM_COLD void draw_tuning(const jim_canvas *c, const page *p, int x0, int x1, int y0, int y1)
{
    const int mid = (y0 + y1) / 2, half = (y1 - y0) / 2, step = (x1 - x0) / 12;
    jim_fill(c, x0, mid, x0 + 12 * step, mid + 1, JIM_UI_LINE);
    for (int i = 0; i < 12; i++) {
        const int x = x0 + i * step + step / 2;
        int h = (p->tuning.offset[i] * half) / 500;
        h = h < -half ? -half : h > half ? half : h;
        const jim_rgb565 colour = i == p->note ? jim_ui_encoder_colour(JIM_ENCODER_2) : JIM_UI_DIM;
        if (h >= 0) {
            jim_fill(c, x - 2, mid - h - 1, x + 2, mid + 1, colour);
        } else {
            jim_fill(c, x - 2, mid, x + 2, mid - h + 1, colour);
        }
        if (i == p->note) {
            jim_fill(c, x - 5, y1 + 3, x + 5, y1 + 5, jim_ui_encoder_colour(JIM_ENCODER_1));
        }
    }
}

/* E352: over white, the bend glide: a bend stepped up (dim) and the pitch following it (white), slower the longer the
 * time; at once a step. Synced, the division marked along the line (dim), the time constant one mark. */
static JIM_COLD void draw_bend_glide(const jim_canvas *c, q15 value, int x, int w, int y0, int y1)
{
    const jim_rgb565 white = jim_ui_encoder_colour(JIM_ENCODER_3);
    const uint32_t shown = jim_voice_shown(JIM_VOICE_BEND_GLIDE, value);
    const int synced = (shown & JIM_VOICE_SHOWN_SYNCED) != 0;
    const int start = 8; /* the bend's moment */
    int tau;            /* the time constant in pixels */
    if (synced) {
        tau = 4 + (int)(shown & ~JIM_VOICE_SHOWN_SYNCED) * 4; /* 1/32 .. a bar */
        for (int m = x + start + tau; m < x + w - 1; m += tau) {
            jim_fill(c, m, y0 + 4, m + 1, y1 + 2, JIM_UI_LINE); /* behind the path, as the LFO's beats */
        }
    } else {
        tau = shown ? 1 + (int)(((int32_t)(value < 0 ? 0 : value) * 30) / 16383) : 0;
    }
    jim_fill(c, x, y1 + 2, x + w, y1 + 3, JIM_UI_LINE);
    jim_fill(c, x + start, y0, x + w, y0 + 1, JIM_UI_DIM); /* where the bend goes */
    int last = -1, level = 0;
    for (int i = 0; i < w - 1; i++) {
        if (i >= start) {
            level = tau ? 32767 - ((32767 - level) * (tau - 1)) / tau : 32767;
        }
        plot(c, x + i, level, y0, y1, &last, white);
    }
}

/* The per-note page: over blue a note's own bend, a held note's pitch bent up and down as far as the range goes
 * (the whole height: 96 semitones; the dim marks are each octave), and over green its pressure, the level from no
 * pressure (left) to full (right): a quarter of it rising to all of it, or flat with pressure off; over white the
 * bend glide. */
static JIM_COLD void draw_per_note(const jim_canvas *c, const q15 *v, int x0, int cell, int y0, int y1)
{
    const int mid = (y0 + y1) / 2, half = (y1 - y0) / 2;
    const int range = (int)jim_voice_shown(JIM_VOICE_NOTE_BEND_RANGE, v[JIM_VOICE_NOTE_BEND_RANGE]);
    const int bx = x0 + cell / 2, reach = (range * half) / 96;
    for (int o = 12; o <= 96; o += 12) { /* the octaves */
        const int dy = (o * half) / 96;
        jim_fill(c, bx - 3, mid - dy, bx + 4, mid - dy + 1, JIM_UI_LINE);
        jim_fill(c, bx - 3, mid + dy, bx + 4, mid + dy + 1, JIM_UI_LINE);
    }
    jim_fill(c, bx - 14, mid - 1, bx + 15, mid + 2, JIM_UI_DIM); /* the note */
    jim_fill(c, bx - 1, mid - reach, bx + 2, mid + reach + 1, jim_ui_encoder_colour(JIM_ENCODER_1));
    const int level = jim_voice_shown(JIM_VOICE_PRESSURE, v[JIM_VOICE_PRESSURE]) ? JIM_VOICE_TOUCH_FLOOR : 32767;
    const int w = 56;
    graph(c, x0 + cell + (cell - w) / 2, w, y0 + 8, y1 - 8, level, 32767, jim_ui_encoder_colour(JIM_ENCODER_2));
    draw_bend_glide(c, v[JIM_VOICE_BEND_GLIDE], x0 + 2 * cell + (cell - w) / 2, w, y0 + 8, y1 - 8);
}

/* The settings as the state has them, each one 16-bit load: always a whole value. */
static JIM_COLD void read_values(const page *p, q15 *values)
{
    for (unsigned s = 0; s < JIM_VOICE_SETTINGS; s++) {
        values[s] = p->style && s < p->style->state->count ? p->style->state->setting[s] : 0;
    }
}

/* A control's gauge, 0-1000: where its setting stands in its travel (a centred one's middle is none). */
static JIM_COLD int gauge_of(const page *p, unsigned setting, q15 value)
{
    if (p->at == PAGE_TUNING) {
        switch (setting) {
        case TUNE_NOTE: return (int)p->note * 1000 / 11;
        case TUNE_CENTS:
        case TUNE_FINE: return (p->tuning.offset[p->note % 12u] + CENTS_MAX) * 1000 / (2 * CENTS_MAX);
        case TUNE_A:
        case TUNE_A_FINE: return (int)((a_of(p->tuning.reference) - A_MIN) * 1000 / (A_MAX - A_MIN));
        case TUNE_SCALE: return p->scale < SCALES ? (int)p->scale * 1000 / (SCALES - 1) : -1;
        case TUNE_ROOT: return (int)p->root * 1000 / 11;
        default: return -1;
        }
    }
    const int32_t v = value < 0 ? 0 : value;
    if (setting == JIM_VOICE_BEND_GLIDE) { /* E352: each half its own travel */
        return v >= JIM_VOICE_BEND_SYNC ? (int)((v - JIM_VOICE_BEND_SYNC) * 1000 / 16383) : (int)(v * 1000 / 16383);
    }
    return (int)(v * 1000 / Q15_MAX);
}

/* A block's words and gauge (the core's standard page: docs/further-reading/plans/ui-kit.md, "Blocks"): "4.8 ms", "70%", "mono",
 * "lowest", "440.0 hz". The parameters are the page shown's (`controls`). */
static JIM_COLD int show(const void *state, uint32_t param, char *text, uint32_t max)
{
    const page *p = state;
    const unsigned at = p->at < PAGES ? p->at : 0;
    if (param >= ROW || !p->style || !page_params[at][param].name) {
        return -2;
    }
    const unsigned s = setting_of[at][param];
    if (at == PAGE_TUNING) {
        format_tuning(p, s, text, (int)max);
        return gauge_of(p, s, 0);
    }
    if (s >= p->style->state->count) {
        return -2;
    }
    const q15 v = p->style->state->setting[s];
    format(s, v, text, (int)max);
    return gauge_of(p, s, v);
}

/* The page's picture, over the blocks (the kit's page: the encoders' blocks below it): the envelope's curve, the
 * notes' (with shift: the touch's graphs, each over its encoder), the tuning's twelve notes, a note's own bend and
 * its pressure. Records "voice.page", "voice.layer" (the row the encoders reach) and "voice.<name>" for each of the
 * row's values ("voice.attack": "4.8 ms"; a space in the name as "_"). */
static JIM_COLD void visual(const void *state, const jim_canvas *c, int x0, int y0, int x1, int y1)
{
    const page *p = state;
    q15 values[JIM_VOICE_SETTINGS];
    read_values(p, values);
    static const char *const layers[PAGES][2] = { { "envelope", "play mode" }, { "notes", "touch" },
                                                  { "tuning", "tuning fine" }, { "per-note", "per-note" } };
    static const char *const page_names[PAGES] = { "envelope", "notes", "tuning", "per-note" };
    const unsigned at = p->at < PAGES ? p->at : 0;
    const int shift = p->shift;
    const int cell = (x1 - x0) / JIM_ENCODER_COUNT, top = y0 + 6, bottom = y1 - 8;
    jim_ui_note("voice.layer", layers[at][shift ? 1 : 0], x0, y0, x1 - x0, y1 - y0);
    jim_ui_note("voice.page", page_names[at], x0, y0, x1 - x0, y1 - y0);
    jim_ui_pages(c, x1 - 2, y0 + 1, PAGES, (int)at, page_names[at], p->switched_ms);
    if (at == PAGE_ENVELOPE) {
        draw_curve(c, values, x0 + 12, x1 - 12, top, bottom);
    } else if (at == PAGE_NOTES && shift) {
        draw_touch(c, values, x0, cell, top + 4, bottom - 2);
    } else if (at == PAGE_NOTES) {
        draw_notes(c, values, x0, cell, top, bottom);
    } else if (at == PAGE_TUNING) {
        draw_tuning(c, p, x0 + 12, x1 - 12, top, bottom - 4);
    } else {
        draw_per_note(c, values, x0, cell, top, bottom);
    }
    const int layer = shift ? (int)JIM_PARAM_SHIFT : 0;
    for (int e = 0; e < JIM_ENCODER_COUNT; e++) {
        const char *label = page_params[at][layer + e].name;
        if (!label) {
            continue;
        }
        char value[16], name[JIM_UI_NAME_MAX];
        if (show(p, (uint32_t)(layer + e), value, sizeof value) == -2) {
            continue;
        }
        jim_str_copy(name, JIM_UI_NAME_MAX, "voice.");
        jim_str_append(name, JIM_UI_NAME_MAX, label);
        for (char *at_char = name; *at_char; at_char++) { /* a name a session can ask for: "voice.key_level" */
            if (*at_char == ' ') {
                *at_char = '_';
            }
        }
        jim_ui_note(name, value, x0 + e * cell, y1, cell, JIM_GLYPH_H);
    }
}

const jim_module jim_engine_playstyle = {
    .abi_version = JIM_MODULE_ABI_VERSION,
    .kind = JIM_MODULE_SYNTH_EXPRESSION,
    .id = "org.jimos.playstyle",
    .name = "voice",
    .state_size = sizeof(page),
    .state_align = _Alignof(page),
    .keys = JIM_MKEY_BIT(JIM_MKEY_SHIFT), /* to show the second row while shift is held */
    .endless = 0xFFu, /* every setting is the core's: a turn asks for a change, no value is kept here */
    .params = {
        { "attack", 0 }, { "decay", 0 }, { "sustain", 0 }, { "release", 0 },
        { "play mode", 0 }, { "glide", 0 }, { "unison", 0 }, { "bend range", 0 },
    },
    .taps = { 0, 0, 0, "notes", 0, 0, 0, 0 },
    .help = { "shift + left, right: bend" },
    .init = init,
    .handle_event = handle_event,
    .background = background,
    .visual = visual,
    .show = show,
    .controls = controls,
};
