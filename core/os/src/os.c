/*
 * The JimOS shell (developer-experience.md): the mode keys choose a mode and show its module (the synth, the drum,
 * the tape, the master's effects), the four encoders turn its parameters, holding help shows what the controls do;
 * the effects lists, settings, the screensaver, the crash and battery pages. Drawn only with the UI kit.
 */
#include "jim/hal.h"
#include "jim/os.h"
#include "jim/ui.h"
#include "audio.h"
#include "browser.h" /* Presets hook: Platform to take or redo */
#include "safe_finder.h"
#include "jim/store.h"
#include "voice_page.h"

enum { MODE_SYNTH, MODE_DRUM, MODE_MULTITRACK, MODE_MASTER, MODE_COUNT };

static const char *const mode_names[MODE_COUNT] = { "synth", "drum", "multitrack", "master" };

#define VALUE_MAX JIM_OS_VALUE_MAX

/* The screensaver (E47, E68): the panel is an OLED, and a still picture held for hours burns in. After the screen timeout (a setting, 10 min at start)
 * without input the screen goes black but for the JimOS logo, drifting diagonally and bouncing off the edges of
 * the safe area, changing colour at each bounce (the old DVD players' way). Nothing stays lit in one place. The
 * first input wakes it and does nothing else. */
/* The screensaver's wait is a setting now (the owner, 2026-12-01): these, 10 min at start (2026-12-02); 0 never. */
static const uint32_t timeouts_ms[] = { 10000u, 30000u, 60000u, 120000u, 300000u, 600000u, 0u };
static const char *const timeout_names[] = { "10 s", "30 s", "1 min", "2 min", "5 min", "10 min", "never" };
#define TIMEOUTS ((int)(sizeof timeouts_ms / sizeof timeouts_ms[0]))
#define TIMEOUT_START 5 /* 10 min (the owner, 2026-12-02) */
static void send_param(jim_unit unit, unsigned place, int e);
static void to_module(jim_unit unit, unsigned place, const jim_event *ev);
static void switch_mode(int mode);
#define SAVER_MS 40u    /* a step: 25 a second */
/* The frame clock (M3.13, E78): at most one present every FRAME_MS; changes in between wait for it and are drawn
 * together, so a fast encoder turn costs one redraw a frame, not one an event. */
#define FRAME_MS 33u
/* E89: frames slow down when drawing gets expensive, so it never takes more than a quarter of the main loop (which
 * also reads the keys) and audio, whose interrupt preempts drawing, makes a present take longer: under a heavy
 * audio load the screen gets choppier first. Never slower than FRAME_MS_MAX. */
#define FRAME_SHARE 4u
#define FRAME_MS_MAX 100u
static const char saver_logo[] = "JimOS"; /* what the record says it shows: the logo (jim_ui_logo) */

#define SETTINGS 3 /* rows on the settings page */
#define ROW_FINDER 2 /* the safe-area finder: an orange click on it opens it (the owner, 2026-12-01) */

static struct {
    int width, height;
    int mode;
    uint8_t blank[JIM_PARAM_COUNT]; /* the bars of a mode with no module */
    int page[MODE_COUNT];           /* PAGE_SOURCE (T1) or PAGE_EFFECTS (T3) (ADR 0008) */
    int view;                       /* E100: VIEW_PAGE, or the effects list, the effects to add, the delete pop-up */
    unsigned selected[JIM_UNITS];   /* the effect T3 shows: the last one shown (1..length) */
    unsigned row[JIM_UNITS];        /* the effects list's highlighted row: 1..length, length + 1 "add new effect" */
    unsigned browse;                /* the highlighted row of the effects to add */
    int help;   /* the help key is held */
    int help_scroll; /* E104: the first line of help shown (orange scrolls a help that doesn't fit) */
    int animated;    /* E104: the last frame drew icons, which move: keep drawing frames */
    char notice[JIM_UI_VALUE_MAX]; /* a word in the bottom bar for a few seconds (the guard: "over budget: eq off") */
    uint32_t notice_until;         /* ms */
    int shift;  /* the shift key is held */
    int finder; /* the safe-area finder is open (E42; from settings, an orange click on its row) */
    int settings;        /* the settings page is open (shift + help; the owner, 2026-12-01) */
    int setting;         /* the selected row */
    int timeout;         /* index into timeouts_ms */
    int force_simple;    /* synths get the standard screen even if they draw their own */
    int monitor;         /* the mic key: the external input is heard, and so recorded (tape.md T8) */
    int line_in;         /* shift + mic: the line input rather than the mic */
    int source;          /* ADR 0009: 0 mic, 1 line, 2... the input modules (shift + mic steps through them) */
    int octave;                /* -3..3: left and right (the owner, 2026-12-03) */
    uint8_t held[24];          /* the MIDI note each keyboard key started, 0 if up */
    uint8_t held_slot[24];     /* and the slot it went to (E98) */
    uint8_t drums;             /* E98: the keyboard plays the drum slot (drum mode chosen last, and a drum is loaded) */
    uint8_t held_note[24];     /* ADR 0009: the key went to the channel's note effect, not its source */
    uint8_t midi_slot[128];    /* M7: where each note MIDI started went: slot + 1 (0: not on), | 0x80 its note effect */
    uint8_t midi_out[32][3];   /* M7: the keyboard's notes for outside (jim_os_midi_out), a ring */
    uint8_t midi_out_head, midi_out_tail;
    int over;                  /* ADR 0009: a page over the mode's (OVER_*): the voice, a sequencer, tempo, input, album */
    unsigned note_row;         /* the note effects list's highlighted row */
    uint8_t seq_drum;          /* the sequencer visited last is the drum's (the sequencer key from tape or mixer) */
    unsigned tape_row;         /* the multitracks list's highlighted row */
    uint8_t voice[2][JIM_PARAM_COUNT]; /* the synth's and the drum's voice banks (T2), 0..VALUE_MAX */
    const void *voice_sent[2];         /* the source state the bank was last sent to */
    int bend;                          /* shift + left or right held: -1, +1; 0 none */
    uint32_t octave_until;             /* ms: the octave shown big in the middle until then (the stock's) */
    const jim_module *shown_module;    /* the module whose page is on screen (JIM_EVENT_SHOWN), its unit and place */
    jim_unit shown_unit;
    unsigned shown_place;
    unsigned mod_row;                  /* the modulators list's highlighted row (the add list's, while adding) */
    int mod_adding;                    /* the list shows the modulators to add */
    unsigned mod_shown[JIM_UNITS];     /* the modulator T4 shows: 0..JIM_MODS_MAX-1 */
    struct { uint8_t unit, place; int8_t param; } target[JIM_UNITS][JIM_MODS_MAX]; /* each modulator's target (T4) */
    uint32_t last_input; /* ms */
    int asleep;
    uint32_t next_step;  /* ms */
    int logo_x, logo_y;  /* the logo's top left */
    int dx, dy;          /* +1 or -1 a step */
    int colour;          /* which encoder's colour */
    char crash[JIM_OS_CRASH_LINES][JIM_UI_VALUE_MAX]; /* the crash page's lines (E69) */
    int crash_lines;     /* 0: no crash page */
    int standby;         /* the power switch is off (E74), or the battery ran low (E83) */
    uint32_t low_since;  /* E83: when the battery-low page went up; 0: not shown */
    int dirty;           /* the whole scene changed */
    int partly;          /* only `changed` did (E68: the screensaver's logo) */
    jim_rect changed;
    uint32_t frames;
    uint32_t last_present; /* ms */
    uint32_t now_ms;       /* the time jim_os_tick was last given */
    uint32_t frame_ms;     /* E89: the frame clock's period now */
    int awaiting;          /* E90: an event for a module is queued: redraw once the audio path has handled it */
    uint32_t await_mark;
    int battery, charging; /* as drawn (E70): redrawn when the platform's change */
    uint32_t next_battery; /* ms */
} os;

enum { PAGE_SOURCE, PAGE_EFFECTS };
enum { VIEW_PAGE, VIEW_LIST, VIEW_ADD, VIEW_CONFIRM };
/* ADR 0009: pages over a mode's: T2's voice bank; the sequencer key's note effect, and shift + it the list of them; the
 * tempo key's clock; the mic key's input module (the library); the COM key's recorder (album). A mode key leaves. */
enum { OVER_NONE, OVER_VOICE, OVER_NOTE, OVER_NOTE_LIST, OVER_TEMPO, OVER_INPUT, OVER_ALBUM, OVER_MOD, OVER_MOD_LIST,
       OVER_TAPE_LIST };
static const char *const over_names[] = { "", "voice", "sequencer", "sequencers", "tempo", "input", "album",
                                          "modulator", "modulators", "multitracks" };

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* The channel a mode plays (ADR 0008): synth, drum, the tape, the master (the mixer key). */
static jim_unit mode_channel(int mode)
{
    return mode == MODE_SYNTH ? JIM_UNIT_SYNTH : mode == MODE_DRUM ? JIM_UNIT_DRUM
           : mode == MODE_MULTITRACK ? JIM_UNIT_TAPE : JIM_UNIT_MASTER;
}

/* The unit a mode shows: its channel; a page over it its own unit (ADR 0009); the mixer key's T1 the mixer. */
static jim_unit mode_unit(int mode)
{
    static const uint8_t over_units[] = { 0, 0, 0, 0, JIM_UNIT_CLOCK, JIM_UNIT_INPUT, JIM_UNIT_RECORDER };
    if (mode == os.mode && os.over >= OVER_TEMPO && os.over <= OVER_ALBUM) {
        return (jim_unit)over_units[os.over];
    }
    if (mode == MODE_MASTER && os.view == VIEW_PAGE && os.page[mode] != PAGE_EFFECTS &&
        jim_os_slot_module(JIM_UNIT_MIXER, 0)) {
        return JIM_UNIT_MIXER;
    }
    return mode_channel(mode);
}


/* A mode with effects (ADR 0008, E100): synth, drum, and the master (the mixer key). */
static int has_effects(int mode)
{
    return !os.over && (mode == MODE_SYNTH || mode == MODE_DRUM || mode == MODE_MASTER);
}

/* 1 if the mode shows an effect's page now (or "no effects"): synth or drum after T3, the master always. */
static int on_effects(int mode)
{
    if (os.over || os.view != VIEW_PAGE) {
        return 0;
    }
    if (mode == MODE_MASTER) { /* the mixer key: T1 the mixer, if there is one (ADR 0009); T3 the master's effects */
        return os.page[mode] == PAGE_EFFECTS || !jim_os_slot_module(JIM_UNIT_MIXER, 0);
    }
    return (mode == MODE_SYNTH || mode == MODE_DRUM) && os.page[mode] == PAGE_EFFECTS;
}

/* The effect T3 shows: the last shown, or the first; 0 when the chain is empty. */
static unsigned shown_effect(jim_unit unit)
{
    const unsigned length = jim_os_chain_length(unit);
    return !length ? 0u : os.selected[unit] < 1u ? 1u : os.selected[unit] > length ? length : os.selected[unit];
}

/* The place the mode shows: 0 (its source, or the tape), or the effect shown. */
static unsigned mode_place(int mode)
{
    if (mode == os.mode && os.over == OVER_NOTE) {
        return JIM_NOTE_PLACE;
    }
    if (mode == os.mode && os.over == OVER_MOD) {
        return JIM_MOD_PLACE + os.mod_shown[mode_channel(mode)];
    }
    return on_effects(mode) ? shown_effect(mode_unit(mode)) : 0u;
}

/* The module on screen: none on the list views, nor on an effects page with no effects. */
static const jim_module *mode_module(int mode)
{
    if (mode == os.mode && (os.over == OVER_VOICE || os.over == OVER_NOTE_LIST || os.over == OVER_MOD_LIST ||
                            os.over == OVER_TAPE_LIST ||
                            (os.over == OVER_NOTE && !jim_os_note_is_on(mode_channel(mode))))) {
        return 0; /* the core's own pages (the sequencer off: an empty state) */
    }
    if (has_effects(mode) && os.view != VIEW_PAGE) {
        return 0;
    }
    if (on_effects(mode) && !shown_effect(mode_unit(mode))) {
        return 0;
    }
    return jim_os_slot_module(mode_unit(mode), mode_place(mode));
}

/* The values the mode's bars show: its module's, or the blank bars of a mode with none. */
static uint8_t *mode_values(int mode)
{
    uint8_t *v = mode_module(mode) ? jim_audio_values(mode_unit(mode), mode_place(mode)) : 0;
    return v ? v : os.blank;
}

static const void *mode_state(int mode)
{
    return jim_audio_slot_state(mode_unit(mode), mode_place(mode));
}

/* The key a module may ask for, for a jim_key, or JIM_MKEY_COUNT. */
static jim_module_key module_key(jim_key key)
{
    switch (key) {
    case JIM_KEY_REC: return JIM_MKEY_REC;
    case JIM_KEY_PLAY: return JIM_MKEY_PLAY;
    case JIM_KEY_STOP: return JIM_MKEY_STOP;
    case JIM_KEY_LEFT: return JIM_MKEY_LEFT;
    case JIM_KEY_RIGHT: return JIM_MKEY_RIGHT;
    case JIM_KEY_LIFT: return JIM_MKEY_LIFT;
    case JIM_KEY_DROP: return JIM_MKEY_DROP;
    case JIM_KEY_SPLIT: return JIM_MKEY_SPLIT;
    case JIM_KEY_MIC: return JIM_MKEY_MIC;
    case JIM_KEY_SEQ: return JIM_MKEY_SEQ;
    default: break;
    }
    if (key >= JIM_KEY_T1 && key <= JIM_KEY_T4) {
        return (jim_module_key)(JIM_MKEY_T1 + (key - JIM_KEY_T1));
    }
    if (key >= JIM_KEY_S1 && key <= JIM_KEY_S8) {
        return (jim_module_key)(JIM_MKEY_S1 + (key - JIM_KEY_S1));
    }
    return JIM_MKEY_COUNT;
}

/* The mode's module, and the layer of its controls the encoders reach now: 0, or JIM_PARAM_SHIFT while shift is
 * held and the module has any shift parameter (the module ABI's layers). */
/* ABI 6: the controls of the page a module shows now (its controls()), or its descriptor's. */
static jim_controls controls_of(const jim_module *m, const void *state)
{
    const jim_controls *c = m && m->controls && state ? m->controls(state) : 0;
    if (c) {
        return *c;
    }
    const jim_controls d = { m ? m->params : 0, m ? m->taps : 0, m ? m->endless : 0u, m ? m->help : 0,
                             m ? m->key_help : 0 };
    return d;
}

static int layer(const jim_controls *k)
{
    if (!k->params || !os.shift) {
        return 0;
    }
    for (unsigned e = 0; e < JIM_ENCODERS; e++) {
        if (k->params[JIM_PARAM_SHIFT + e].name) {
            return (int)JIM_PARAM_SHIFT;
        }
    }
    return 0;
}

/* E100: the effects list, the effects to add, and the delete pop-up (the owner's design). A row per effect in its
 * chain's order, with a small bar per listed control in its encoder's colour (ABI 5: blue, green, white) and the arrow (an orange click opens
 * it), then "add new effect"; or the platform's effects. Help explains the row the cursor is on. */
/* A module's help (the conventions, docs/plans/ui-kit.md): from what it declares, the encoders left to right, each
 * one's turn (its shift parameter on the same line) then its click (its shift tap alongside); then its `help` lines,
 * which are notes on what isn't an encoder. At most `max` lines. */
static jim_ui_hint enc_hint(jim_encoder e, int press, const char *text, const char *shifted)
{
    return (jim_ui_hint){ 0, (int8_t)e, (uint8_t)press, JIM_UI_KEY_NONE, text, shifted };
}

static jim_ui_hint key_hint(jim_ui_key key, const char *text, const char *shifted)
{
    return (jim_ui_hint){ 0, -1, 0, (uint8_t)key, text, shifted };
}

static jim_ui_hint note_hint(const char *text)
{
    return (jim_ui_hint){ 0, -1, 0, JIM_UI_KEY_NONE, text, 0 };
}

/* E104: a module's key, as help draws it: the T keys' numbers, the number keys' marks (in, out, loop, the tape
 * tricks), the mode key as the mode's own. */
static jim_ui_key ui_key(unsigned mkey)
{
    static const uint8_t keys[JIM_MKEY_COUNT] = {
        [JIM_MKEY_REC] = JIM_UI_KEY_REC, [JIM_MKEY_PLAY] = JIM_UI_KEY_PLAY, [JIM_MKEY_STOP] = JIM_UI_KEY_STOP,
        [JIM_MKEY_LEFT] = JIM_UI_KEY_LEFT, [JIM_MKEY_RIGHT] = JIM_UI_KEY_RIGHT,
        [JIM_MKEY_T1] = JIM_UI_KEY_T1, [JIM_MKEY_T2] = JIM_UI_KEY_T2, [JIM_MKEY_T3] = JIM_UI_KEY_T3,
        [JIM_MKEY_T4] = JIM_UI_KEY_T4,
        [JIM_MKEY_LIFT] = JIM_UI_KEY_LIFT, [JIM_MKEY_DROP] = JIM_UI_KEY_DROP, [JIM_MKEY_SPLIT] = JIM_UI_KEY_SPLIT,
        [JIM_MKEY_S1] = JIM_UI_KEY_IN, [JIM_MKEY_S2] = JIM_UI_KEY_OUT, [JIM_MKEY_S3] = JIM_UI_KEY_LOOP,
        [JIM_MKEY_S4] = JIM_UI_KEY_TRICK_TAPE, [JIM_MKEY_S5] = JIM_UI_KEY_TRICK_REVERSE,
        [JIM_MKEY_S6] = JIM_UI_KEY_TRICK_DOTS, [JIM_MKEY_S7] = JIM_UI_KEY_M1, [JIM_MKEY_S8] = JIM_UI_KEY_M2,
        [JIM_MKEY_MIC] = JIM_UI_KEY_MIC, [JIM_MKEY_SEQ] = JIM_UI_KEY_SEQ,
    };
    if (mkey == JIM_MKEY_MODE) {
        return (jim_ui_key)(JIM_UI_KEY_SYNTH + os.mode);
    }
    return mkey < JIM_MKEY_COUNT ? (jim_ui_key)keys[mkey] : JIM_UI_KEY_NONE;
}

/* A module's help (the conventions, docs/plans/ui-kit.md): from what it declares, the encoders left to right, each
 * one's turn (its shift parameter on the same line) then its click (its shift tap alongside); then its keys (ABI 5),
 * then its `help` lines, notes on anything else. At most `max` lines. */
static int module_hints(const jim_controls *m, jim_ui_hint *h, int max)
{
    int n = 0;
    for (unsigned e = 0; m->params && e < JIM_ENCODERS && n < max; e++) {
        const char *turn = m->params[e].name, *shift_turn = m->params[JIM_PARAM_SHIFT + e].name;
        if ((turn || shift_turn) && n < max) {
            h[n++] = enc_hint((jim_encoder)e, 0, turn, shift_turn);
        }
        const char *tap = m->taps ? m->taps[e] : 0, *shift_tap = m->taps ? m->taps[JIM_PARAM_SHIFT + e] : 0;
        if ((tap || shift_tap) && n < max) {
            h[n++] = enc_hint((jim_encoder)e, 1, tap, shift_tap);
        }
    }
    int tape_key = 0;
    for (const jim_key_help *k = m->key_help; k && (k->text || k->shifted) && n < max; k++) {
        /* shift + the tape key is the shell's (the multitracks), whatever the tape module says of it */
        const int shell_shift = os.mode == MODE_MULTITRACK && !os.over && k->key == JIM_MKEY_MODE;
        tape_key |= shell_shift;
        h[n++] = key_hint(ui_key(k->key), k->text, shell_shift ? "multitracks" : k->shifted);
    }
    if (os.mode == MODE_MULTITRACK && !os.over && !tape_key && n < max) {
        h[n++] = key_hint(JIM_UI_KEY_TAPE, 0, "multitracks");
    }
    for (unsigned i = 0; m->help && i < JIM_HELP_LINES && n < max; i++) {
        if (m->help[i]) {
            h[n++] = note_hint(m->help[i]);
        }
    }
    return n;
}

/* The shell's own T keys in a mode with effects (ADR 0008, E100): 1 the sound, 3 the effects, shift + 3 the list. */
static int shell_t_hints(jim_ui_hint *h, int n, int max)
{
    if (os.mode != MODE_MASTER && n < max) {
        h[n++] = key_hint(JIM_UI_KEY_T1, "sound", 0);
        const jim_module *src = jim_os_slot_module(mode_channel(os.mode), 0);
        if (n < max && src && (src->flags & JIM_FLAG_VOICE)) {
            h[n++] = key_hint(JIM_UI_KEY_T2, "voice", 0);
        }
    } else if (jim_os_slot_module(JIM_UNIT_MIXER, 0) && n < max) {
        h[n++] = key_hint(JIM_UI_KEY_T1, "mixer", 0);
        if (n < max) {
            h[n++] = key_hint(JIM_UI_KEY_T2, "eq", 0);
        }
    }
    if (n < max) {
        h[n++] = key_hint(JIM_UI_KEY_T3, "effects", "list");
    }
    if (n < max) {
        h[n++] = key_hint(JIM_UI_KEY_T4, "mods", "list");
    }
    return n;
}

/* The parameter an effect lists for green (0), white (1) or orange (2), or -1. */
static int listed_param(const jim_module *m, unsigned k)
{
    const unsigned p = m && k < 3u ? m->listed[k] : 0u;
    return p >= 1u && p <= JIM_PARAM_COUNT && m->params[p - 1u].name && !(m->endless & (1u << (p - 1u)))
               ? (int)p - 1 : -1;
}

/* A value turned `delta` detents: a choice one choice a detent (ADR 0009), else one step of VALUE_MAX. */
static int step(int v, int delta, const char *const *choices)
{
    int n = 0;
    while (choices && choices[n]) {
        n++;
    }
    if (n < 2) {
        return clamp(v + delta, 0, VALUE_MAX);
    }
    const int i = clamp((v * (n - 1) + VALUE_MAX / 2) / VALUE_MAX + delta, 0, n - 1);
    return (i * VALUE_MAX + (n - 1) / 2) / (n - 1);
}

/* The channel the keyboard plays (E98): the drum's after drum mode, if one is loaded. */
static jim_unit keyboard_channel(void)
{
    return os.drums && jim_audio_module(JIM_SLOT_DRUM) ? JIM_UNIT_DRUM : JIM_UNIT_SYNTH;
}

/* ADR 0009, the voice bank (T2): a setting sent to the channel's source as JIM_EVENT_VOICE. */
static void send_voice(jim_unit u, int p)
{
    const jim_event ev = { 0, JIM_EVENT_VOICE, 0, 0, (uint8_t)p,
                           jim_audio_value_q15(jim_voice_bank.choices[p], os.voice[u == JIM_UNIT_DRUM][p]) };
    to_module(u, 0, &ev);
}

/* The note effects the catalogue holds (the sequencer key's list). */
static unsigned note_effects(const jim_module **list)
{
    return jim_audio_catalogue_of(JIM_MODULE_NOTE, list, 16u);
}

static void over_help(const jim_canvas *c, const char *what, const jim_ui_hint *hints, int n);

/* ADR 0009, T4: the places a unit's modulator may move: a channel's own (its source, its effects); the master's, any
 * channel's and its own effects. Up to `max` (unit, place) pairs; how many. */
static unsigned mod_targets(jim_unit unit, uint8_t (*out)[2], unsigned max)
{
    unsigned n = 0;
    for (unsigned u = 0; u < JIM_UNITS && n < max; u++) {
        const int mine = u == (unsigned)unit;
        if (!mine && (unit != JIM_UNIT_MASTER || u > JIM_UNIT_INPUT)) {
            continue;
        }
        for (unsigned p = u == JIM_UNIT_MASTER ? 1u : 0u; p <= jim_os_chain_length((jim_unit)u) && n < max; p++) {
            if (jim_os_slot_module((jim_unit)u, p)) {
                out[n][0] = (uint8_t)u;
                out[n][1] = (uint8_t)p;
                n++;
            }
        }
    }
    return n;
}

/* Whether a module's parameter can be moved: named, and not endless (ADR 0009). */
static int movable(const jim_module *m, int p)
{
    return m && p >= 0 && p < (int)JIM_PARAM_COUNT && m->params[p].name && !(m->endless & (1u << p));
}

/* White picks the target's place, orange its parameter (the host's half of a modulator's page); the route follows. */
static void mod_target_turn(const jim_input *event)
{
    const jim_unit u = mode_channel(os.mode);
    const unsigned k = os.mod_shown[u];
    uint8_t list[24][2];
    const unsigned n = mod_targets(u, list, 24);
    if (!n) {
        return;
    }
    unsigned at = 0;
    for (unsigned i = 0; i < n; i++) {
        at = list[i][0] == os.target[u][k].unit && list[i][1] == os.target[u][k].place ? i : at;
    }
    const jim_module *m = jim_os_slot_module((jim_unit)os.target[u][k].unit, os.target[u][k].place);
    if (event->id == JIM_ENCODER_3 || os.target[u][k].param < 0 || !movable(m, os.target[u][k].param)) {
        at = event->id == JIM_ENCODER_3 ? (unsigned)clamp((int)at + event->delta, 0, (int)n - 1) : at;
        os.target[u][k].unit = list[at][0];
        os.target[u][k].place = list[at][1];
        m = jim_os_slot_module((jim_unit)list[at][0], list[at][1]);
        os.target[u][k].param = -1;
        for (int p = 0; p < (int)JIM_PARAM_COUNT && os.target[u][k].param < 0; p++) {
            os.target[u][k].param = (int8_t)(movable(m, p) ? p : -1);
        }
    } else {
        int p = os.target[u][k].param;
        for (int d = event->delta; d != 0; d += d > 0 ? -1 : 1) { /* the next movable one, either way */
            int q = p + (d > 0 ? 1 : -1);
            while (q >= 0 && q < (int)JIM_PARAM_COUNT && !movable(m, q)) {
                q += d > 0 ? 1 : -1;
            }
            p = q >= 0 && q < (int)JIM_PARAM_COUNT ? q : p;
        }
        os.target[u][k].param = (int8_t)p;
    }
    jim_os_route(u, k, (jim_unit)os.target[u][k].unit, os.target[u][k].place, os.target[u][k].param);
}

/* The modulators the catalogue holds (T4's list). */
static unsigned modulators(const jim_module **list)
{
    return jim_audio_catalogue_of(JIM_MODULE_MODULATOR, list, 16u);
}

/* The modulators a unit holds: their indexes (0..JIM_MODS_MAX-1), in order. */
static unsigned mods_held(jim_unit u, unsigned *out)
{
    unsigned n = 0;
    for (unsigned k = 0; k < JIM_MODS_MAX; k++) {
        if (jim_os_slot_module(u, JIM_MOD_PLACE + k)) {
            out[n++] = k;
        }
    }
    return n;
}

/* T4's list (the owner: modulators stack, as effects do): a row per modulator with its listed controls' bars (ABI 5:
 * blue, green and white turn them), then "add new modulator"; orange scrolls, an orange click opens the row (or the
 * modulators to add), shift + an orange click removes it, a blue click goes back. */
static void draw_mod_list(const jim_canvas *c)
{
    const jim_unit u = mode_channel(os.mode);
    jim_ui_row rows[16];
    int count = 0;
    if (os.mod_adding) {
        const jim_module *list[16];
        const unsigned n = modulators(list);
        for (unsigned i = 0; i < n; i++) {
            rows[count++] = (jim_ui_row){ list[i]->name, "", { 0, 0, 0 } };
        }
    } else {
        unsigned held[JIM_MODS_MAX];
        const unsigned n = mods_held(u, held);
        for (unsigned i = 0; i < n; i++) {
            const jim_module *m = jim_os_slot_module(u, JIM_MOD_PLACE + held[i]);
            const uint8_t *v = jim_audio_values(u, JIM_MOD_PLACE + held[i]);
            const jim_module *t = jim_os_slot_module((jim_unit)os.target[u][held[i]].unit,
                                                     os.target[u][held[i]].place);
            const int aimed = t && movable(t, os.target[u][held[i]].param);
            rows[count] = (jim_ui_row){ m->name, aimed ? t->params[os.target[u][held[i]].param].name : "no target",
                                        { 0, 0, 0 } };
            for (unsigned k = 0; k < 3u; k++) {
                const int lp = listed_param(m, k);
                rows[count].bars[k] = lp >= 0 && v ? (uint8_t)(v[lp] + 1u) : 0u;
            }
            count++;
        }
        if (n < JIM_MODS_MAX) {
            rows[count++] = (jim_ui_row){ "add new modulator", "", { 0, 0, 0 } };
        }
    }
    if (count) {
        jim_ui_list(c, rows, count, (int)os.mod_row);
    } else {
        jim_ui_empty(c, "no modulators", 0, 0);
    }
    jim_ui_bar(c, mode_names[os.mode], os.mod_adding ? "add modulator" : "modulators", os.battery, os.charging, 1, 0);
    if (os.help) {
        jim_ui_hint hints[6];
        int n = 0;
        hints[n++] = enc_hint(JIM_ENCODER_1, 1, "back", 0);
        if (!os.mod_adding) {
            hints[n++] = note_hint("blue, green, white: its listed controls");
        }
        hints[n++] = enc_hint(JIM_ENCODER_4, 0, "scroll list", 0);
        hints[n++] = enc_hint(JIM_ENCODER_4, 1, os.mod_adding ? "add it" : "open it", os.mod_adding ? 0 : "remove it");
        hints[n++] = key_hint(JIM_UI_KEY_T4, "modulator", "this list");
        over_help(c, os.mod_adding ? "add modulator" : "modulators", hints, n);
    }
}

/* Turns on the core's own pages over a mode: the voice bank (shift: its second layer); the sequencers list (orange). */
static void over_turn(const jim_input *event)
{
    if (os.over == OVER_VOICE) {
        const jim_unit u = mode_channel(os.mode);
        const int p = (os.shift ? (int)JIM_PARAM_SHIFT : 0) + event->id;
        uint8_t *v = &os.voice[u == JIM_UNIT_DRUM][p];
        *v = (uint8_t)step(*v, event->delta, jim_voice_bank.choices[p]);
        send_voice(u, p);
    } else if (os.over == OVER_MOD_LIST) {
        const jim_unit u = mode_channel(os.mode);
        unsigned held[JIM_MODS_MAX];
        const unsigned n = mods_held(u, held);
        const jim_module *list[16];
        const unsigned rows = os.mod_adding ? modulators(list) : n + (n < JIM_MODS_MAX);
        if (event->id == JIM_ENCODER_4) {
            os.mod_row = (unsigned)clamp((int)os.mod_row + event->delta, 0, rows ? (int)rows - 1 : 0);
        } else if (!os.mod_adding && os.mod_row < n && event->id <= JIM_ENCODER_3) { /* the row's listed controls */
            const unsigned place = JIM_MOD_PLACE + held[os.mod_row];
            const jim_module *m = jim_os_slot_module(u, place);
            uint8_t *values = jim_audio_values(u, place);
            const int lp = listed_param(m, (unsigned)(event->id - JIM_ENCODER_1));
            if (values && lp >= 0) {
                values[lp] = (uint8_t)step(values[lp], event->delta, m->choices[lp]);
                send_param(u, place, lp);
            }
        }
    } else if (event->id == JIM_ENCODER_4) {
        const jim_module *list[16];
        const unsigned n = note_effects(list);
        os.note_row = (unsigned)clamp((int)os.note_row + event->delta, 0, n ? (int)n - 1 : 0);
    }
    os.dirty = 1;
}

static void over_help(const jim_canvas *c, const char *what, const jim_ui_hint *hints, int n)
{
    static char title[JIM_UI_VALUE_MAX];
    jim_str_copy(title, sizeof title, mode_names[os.mode]);
    jim_str_append(title, sizeof title, " / ");
    jim_str_append(title, sizeof title, what);
    jim_ui_hints(c, title, hints, n, os.help_scroll);
}

/* T2's page (the Voice lane's drawing, voice_page.c): the channel's voice bank. */
static void draw_voice(const jim_canvas *c)
{
    const int i = os.mode == MODE_DRUM;
    q15 values[JIM_VOICE_SETTINGS];
    for (unsigned p = 0; p < JIM_VOICE_SETTINGS; p++) {
        values[p] = jim_audio_value_q15(jim_voice_bank.choices[p], os.voice[i][p]);
    }
    if (!os.help) {
        jim_voice_page_draw(c, values, os.shift);
    }
    jim_ui_bar(c, mode_names[os.mode], "voice", os.battery, os.charging, 0, 0);
    if (os.help) {
        jim_ui_hint hints[16];
        over_help(c, "voice", hints, jim_voice_page_hints(hints, 16));
    }
}

/* Shift + the sequencer key: the note effects (ADR 0009, the JimOS way): orange scrolls, an orange click chooses and
 * turns it on, a blue click goes back. */
static void draw_note_list(const jim_canvas *c)
{
    const jim_module *list[16];
    const unsigned n = note_effects(list);
    const jim_module *current = jim_os_slot_module(mode_channel(os.mode), JIM_NOTE_PLACE);
    const int on = jim_os_note_is_on(mode_channel(os.mode));
    jim_ui_row rows[16];
    for (unsigned i = 0; i < n; i++) {
        rows[i] = (jim_ui_row){ list[i]->name, list[i] == current ? (on ? "on" : "off") : "", { 0, 0, 0 } };
    }
    if (n) {
        jim_ui_list(c, rows, (int)n, (int)os.note_row);
    } else {
        jim_ui_empty(c, "no sequencers", 0, 0);
    }
    jim_ui_bar(c, mode_names[os.mode], "sequencers", os.battery, os.charging, 1, 0);
    if (os.help) {
        const jim_ui_hint hints[] = { enc_hint(JIM_ENCODER_1, 1, "back", 0), enc_hint(JIM_ENCODER_4, 0, "scroll list", 0),
                                      enc_hint(JIM_ENCODER_4, 1, "play it", 0),
                                      key_hint(JIM_UI_KEY_SEQ, "on, off", "this list") };
        over_help(c, "sequencers", hints, 4);
    }
}

/* The multitracks the catalogue holds (shift + the tape key). */
static unsigned multitracks(const jim_module **list)
{
    return jim_audio_catalogue_of(JIM_MODULE_TAPE, list, 16u);
}

/* The multitracks list's last row: "erase a track", when the tape in use takes its mode key (shift + tape was its erase,
 * the guide 8.13; the list has that key now, so the erase moved here). */
static int tape_erase_row(void)
{
    const jim_module *m = jim_os_slot_module(JIM_UNIT_TAPE, 0);
    return m && (m->keys & JIM_MKEY_BIT(JIM_MKEY_MODE));
}

/* Shift + the tape key, from any mode (the owner, 2026-12-03; shift + T1 is the tape's track 5): the multitracks, then
 * "erase a track"; orange scrolls, an orange click puts the multitrack in its slot (or arms the tape's erase: a T key
 * then says which track), a blue click goes back. */
static void draw_tape_list(const jim_canvas *c)
{
    const jim_module *list[16];
    const unsigned n = multitracks(list);
    const jim_module *current = jim_os_slot_module(JIM_UNIT_TAPE, 0);
    jim_ui_row rows[17];
    for (unsigned i = 0; i < n; i++) {
        rows[i] = (jim_ui_row){ list[i]->name, list[i] == current ? "in use" : "", { 0, 0, 0 } };
    }
    const int count = (int)n + tape_erase_row();
    rows[n] = (jim_ui_row){ "erase a track", "", { 0, 0, 0 } };
    if (count) {
        jim_ui_list(c, rows, count, (int)os.tape_row);
    } else {
        jim_ui_empty(c, "no multitracks", 0, 0);
    }
    jim_ui_bar(c, mode_names[os.mode], "multitracks", os.battery, os.charging, 1, 0);
    if (os.help) {
        const jim_ui_hint hints[] = { enc_hint(JIM_ENCODER_1, 1, "back", 0), enc_hint(JIM_ENCODER_4, 0, "scroll list", 0),
                                      enc_hint(JIM_ENCODER_4, 1, os.tape_row < n ? "use it" : "then 1-4: erase", 0),
                                      key_hint(JIM_UI_KEY_TAPE, "the tape", "this list") };
        over_help(c, "multitracks", hints, 4);
    }
}

static void draw_effects_list(const jim_canvas *c, jim_unit unit)
{
    jim_ui_row rows[JIM_CHAIN_MAX + 1u > 16u ? JIM_CHAIN_MAX + 1u : 16u];
    int count = 0, selected = 0;
    const unsigned length = jim_os_chain_length(unit);
    if (os.view == VIEW_ADD) {
        const jim_module *const *list;
        const unsigned n = jim_audio_catalogue(&list);
        for (unsigned i = 0; i < n && i < 16u; i++) {
            rows[count] = (jim_ui_row){ list[i]->name, "", { 0, 0, 0 } };
            count++;
        }
        selected = (int)os.browse;
    } else {
        for (unsigned p = 1; p <= length; p++) {
            const jim_module *m = jim_os_slot_module(unit, p);
            const uint8_t *v = jim_audio_values(unit, p);
            rows[count] = (jim_ui_row){ m->name, jim_os_bypassed(unit, p) ? "bypassed" : "", { 0, 0, 0 } };
            for (unsigned k = 0; k < 3u; k++) {
                const int lp = listed_param(m, k);
                rows[count].bars[k] = lp >= 0 && v ? (uint8_t)(v[lp] + 1u) : 0u;
            }
            count++;
        }
        rows[count] = (jim_ui_row){ "add new effect", "", { 0, 0, 0 } };
        count++;
        selected = (int)os.row[unit] - 1;
    }
    if (count) {
        jim_ui_list(c, rows, count, selected);
    }
    /* Help, and the pop-up, with icons (the owner, E100): the controls left to right, blue first, each encoder's turn
     * before its click; titled with where the cursor is ("effects / drive"). */
    jim_ui_hint hints[8];
    int n = 0;
    static char title[JIM_UI_VALUE_MAX];
    if (os.view == VIEW_CONFIRM) { /* the owner: a pop-up, as the crash page */
        const jim_module *m = jim_os_slot_module(unit, os.row[unit]);
        jim_str_copy(title, sizeof title, "delete ");
        jim_str_append(title, sizeof title, m ? m->name : "");
        jim_str_append(title, sizeof title, "?");
        hints[n++] = enc_hint(JIM_ENCODER_1, 1, "keep it", 0);
        hints[n++] = enc_hint(JIM_ENCODER_4, 1, "delete it", 0);
        hints[n++] = note_hint("any other key: keep it");
        jim_ui_hints(c, title, hints, n, 0);
        jim_ui_note("confirm", title, 0, 0, 0, 0);
        return;
    }
    if (!os.help) {
        return;
    }
    if (os.view == VIEW_ADD) {
        const jim_module *const *list;
        const unsigned count_add = jim_audio_catalogue(&list);
        jim_str_copy(title, sizeof title, "add effect");
        if (os.browse < count_add) {
            jim_str_append(title, sizeof title, " / ");
            jim_str_append(title, sizeof title, list[os.browse]->name);
        }
        hints[n++] = enc_hint(JIM_ENCODER_1, 1, "back to the effects", 0);
        hints[n++] = enc_hint(JIM_ENCODER_4, 0, "scroll list", 0);
        hints[n++] = enc_hint(JIM_ENCODER_4, 1, "add it", 0);
    } else if (os.row[unit] > length) {
        jim_str_copy(title, sizeof title, "effects / add new effect");
        hints[n++] = enc_hint(JIM_ENCODER_1, 1, "back", 0);
        hints[n++] = enc_hint(JIM_ENCODER_4, 0, "scroll list", 0);
        hints[n++] = enc_hint(JIM_ENCODER_4, 1, "choose an effect", 0);
    } else { /* an effect's row: left to right, each listed control (blue's click: back), then orange */
        const jim_module *m = jim_os_slot_module(unit, os.row[unit]);
        jim_str_copy(title, sizeof title, "effects / ");
        jim_str_append(title, sizeof title, m ? m->name : "");
        for (unsigned k = 0; k < 3u; k++) { /* blue, green, white: each listed control (ABI 5) */
            const int lp = listed_param(m, k);
            if (lp >= 0) {
                hints[n++] = enc_hint((jim_encoder)(JIM_ENCODER_1 + k), 0, m->params[lp].name, 0);
            }
            if (k == 0) {
                hints[n++] = enc_hint(JIM_ENCODER_1, 1, "back", 0);
            }
        }
        hints[n++] = enc_hint(JIM_ENCODER_4, 0, "scroll list", "move it");
        hints[n++] = enc_hint(JIM_ENCODER_4, 1, "open it", "delete it");
    }
    jim_ui_hints(c, title, hints, n, os.help_scroll);
}

void jim_os_draw(const jim_canvas *c)
{
    jim_ui_begin();
    if (os.standby) {
        jim_fill(c, 0, 0, os.width, os.height, JIM_BLACK);
        jim_ui_note("standby", os.low_since ? "battery low" : "power switch off", 0, 0, 0, 0);
        return;
    }
    if (os.low_since) {
        static const char *const lines[] = { "below 3.0 v: charge me", "standing by in 10 s" };
        jim_fill(c, 0, 0, os.width, os.height, JIM_BLACK);
        jim_ui_help(c, "battery low", lines, 2);
        jim_ui_bar(c, "battery", "", os.battery, os.charging, 0, 0);
        return;
    }
    if (os.asleep) {
        jim_fill(c, 0, 0, os.width, os.height, JIM_BLACK);
        jim_ui_logo(c, os.logo_x, os.logo_y, jim_ui_encoder_colour((jim_encoder)os.colour));
        jim_ui_note("screensaver", saver_logo, os.logo_x, os.logo_y, JIM_UI_LOGO_W, JIM_UI_LOGO_H);
        return;
    }
    if (os.finder) {
        jim_safe_finder_draw(c);
        return;
    }
    if (os.settings) { /* the settings page: a list; orange scrolls, white edits */
        const jim_ui_row rows[] = {
            { "screen timeout", timeout_names[os.timeout], { 0, 0, 0 } },
            { "force simple synth view", os.force_simple ? "on" : "off", { 0, 0, 0 } },
            { "safe area finder", "", { 0, 0, 0 } },
        };
        jim_fill(c, 0, 0, os.width, os.height, JIM_BLACK);
        jim_ui_list(c, rows, SETTINGS, os.setting);
        jim_ui_bar(c, "settings", "page 1", os.battery, os.charging, 0, 0); /* the top: nothing to go back to */
        if (os.help) { /* the help conventions: blue, then orange; what orange does depends on the row */
            static char title[JIM_UI_VALUE_MAX];
            jim_str_copy(title, sizeof title, "settings / ");
            jim_str_append(title, sizeof title, rows[os.setting].name);
            jim_ui_hint hints[4]; /* left to right: white's turn, orange's turn, orange's click; then how to leave */
            int n = 0;
            if (os.setting != ROW_FINDER) {
                hints[n++] = enc_hint(JIM_ENCODER_3, 0, "change it", 0);
            }
            hints[n++] = enc_hint(JIM_ENCODER_4, 0, "scroll list", 0);
            if (os.setting == ROW_FINDER) {
                hints[n++] = enc_hint(JIM_ENCODER_4, 1, "open it", 0);
            }
            hints[n++] = note_hint("a mode key leaves settings"); /* the owner: a key on the unit, not blue */
            jim_ui_hints(c, title, hints, n, 0);
        }
        return;
    }
    if (os.crash_lines) {
        const char *lines[JIM_OS_CRASH_LINES];
        for (int i = 0; i < os.crash_lines; i++) {
            lines[i] = os.crash[i];
        }
        jim_fill(c, 0, 0, os.width, os.height, JIM_BLACK);
        jim_ui_help(c, "last run crashed", lines, os.crash_lines);
        jim_ui_bar(c, "crashed", "any key: carry on", -1, -1, 0, 0);
        jim_ui_note("crash", os.crash[0], 0, 0, 0, 0);
        return;
    }
    jim_fill(c, 0, 0, os.width, os.height, JIM_BLACK);
    if (jim_browser_is_open()) { /* Presets hook: Platform to take or redo. The sound browser's page */
        jim_browser_draw(c, mode_names[os.mode], os.battery, os.charging, os.help, os.help_scroll);
        return;
    }
    if (os.over == OVER_VOICE) {
        draw_voice(c);
        return;
    }
    if (os.over == OVER_NOTE_LIST) {
        draw_note_list(c);
        return;
    }
    if (os.over == OVER_MOD_LIST) {
        draw_mod_list(c);
        return;
    }
    if (os.over == OVER_TAPE_LIST) {
        draw_tape_list(c);
        return;
    }
    if (os.over == OVER_NOTE && !jim_os_note_is_on(mode_channel(os.mode))) { /* the owner: the feature off, as stock */
        jim_ui_bar(c, over_names[os.over], "off", os.battery, os.charging, 0, 0);
        const jim_ui_hint off[] = { key_hint(JIM_UI_KEY_SEQ, "turn it on", "sequencers") };
        jim_ui_empty(c, "sequencer off", off, 1);
        if (os.help) {
            jim_ui_hint hints[2] = { key_hint(JIM_UI_KEY_SEQ, "on, off", "sequencers"),
                                     note_hint("the keyboard plays the sound") };
            over_help(c, "sequencer", hints, 2);
        }
        return;
    }
    const jim_module *module = mode_module(os.mode);
    const jim_unit unit = mode_unit(os.mode);
    const int listing = has_effects(os.mode) && os.view != VIEW_PAGE;
    char place[JIM_UI_VALUE_MAX];
    if (listing) {
        jim_str_copy(place, sizeof place, os.view == VIEW_ADD ? "add effect" : "effects");
    } else if (on_effects(os.mode) && !module) {
        jim_str_copy(place, sizeof place, "no effects");
    } else if (on_effects(os.mode)) { /* ADR 0008: which effect of how many, and its share of the audio time */
        const unsigned shown = shown_effect(unit);
        char n[12];
        jim_decimal(n, (int32_t)shown);
        jim_str_copy(place, sizeof place, n);
        jim_str_append(place, sizeof place, "/");
        jim_decimal(n, (int32_t)jim_os_chain_length(unit));
        jim_str_append(place, sizeof place, n);
        jim_str_append(place, sizeof place, " ");
        jim_str_append(place, sizeof place, module->name);
        const uint32_t cpu = jim_os_cpu(unit, shown);
        if (jim_os_bypassed(unit, shown)) {
            jim_str_append(place, sizeof place, " bypassed"); /* over budget (the guard) */
        } else if (cpu) {
            jim_str_append(place, sizeof place, " ");
            jim_decimal(n, (int32_t)(cpu / 10u));
            jim_str_append(place, sizeof place, n);
            jim_str_append(place, sizeof place, ".");
            jim_decimal(n, (int32_t)(cpu % 10u));
            jim_str_append(place, sizeof place, n);
            jim_str_append(place, sizeof place, "%");
        }
    } else if (os.over == OVER_NOTE && !module) { /* the channel's sequencer off */
        jim_str_copy(place, sizeof place, "off");
    } else {
        jim_str_copy(place, sizeof place, module ? module->name : "");
        /* Presets hook: Platform to take or redo. "sub: bass", "3 sub: bass" (the sound's number when it isn't 1) */
        const char *preset = jim_browser_current(unit);
        const int sound = (os.mode == MODE_SYNTH || os.mode == MODE_DRUM) ? jim_sounds_current(unit) : 0;
        if (module && sound) {
            const char number[3] = { (char)('1' + sound), ' ', 0 };
            jim_str_copy(place, sizeof place, number);
            jim_str_append(place, sizeof place, module->name);
        }
        if (module && preset) {
            jim_str_append(place, sizeof place, ": ");
            jim_str_append(place, sizeof place, preset);
        }
    }
    /* The owner (2026-12-01): no top bar; breadcrumbs (and the battery) in a small bar at the bottom. */
    jim_ui_bar(c, os.over ? over_names[os.over] : mode_names[os.mode], place, os.battery, os.charging, 0,
               (int32_t)(os.now_ms - os.notice_until) < 0 ? os.notice
               : os.monitor && jim_os_slot_module(JIM_UNIT_INPUT, 0) ? jim_os_slot_module(JIM_UNIT_INPUT, 0)->name
               : os.monitor                                ? (os.line_in ? "line in" : "mic in")
                                                           : 0);
    if (listing) {
        draw_effects_list(c, unit);
        return;
    }
    if (on_effects(os.mode) && !module) { /* E100: an empty chain */
        /* E104 (the owner): an empty state: "no effects" in the middle and, above key 3, shift + 3 for the effects
         * list, the only way to add one */
        const jim_ui_hint empty[] = { key_hint(JIM_UI_KEY_T3, 0, "effects list") };
        jim_ui_empty(c, "no effects", empty, 1);
        jim_ui_note("effects", "no effects", 0, 0, 0, 0);
        if (os.help) {
            static char title[JIM_UI_VALUE_MAX];
            jim_str_copy(title, sizeof title, mode_names[os.mode]);
            jim_str_append(title, sizeof title, " / no effects");
            jim_ui_hint hints[4]; /* the owner: nothing is added from here, only from the effects list */
            jim_ui_hints(c, title, hints, shell_t_hints(hints, 0, 4), os.help_scroll);
        }
        return;
    }
    const jim_rect a = jim_ui_safe();
    const int cell = (a.x1 - a.x0) / JIM_ENCODER_COUNT, top = a.y0 + 6;
    const int height = a.y1 - JIM_UI_BAR_H - JIM_UI_ABOVE_BAR - top;
    if (os.help) {
        /* E104: help covers the page: the module's own screen isn't drawn under it (the EQ's took 5 ms a frame, and
         * help's icons draw 30 frames a second) */
    } else if (module && module->draw && !(os.force_simple && module->kind == JIM_MODULE_SYNTH)) {
        module->draw(mode_state(os.mode), c); /* M4.2: the module's own screen (ADR 0007) */
    } else {
        const jim_controls k = controls_of(module, mode_state(os.mode));
        for (int e = 0; e < JIM_ENCODER_COUNT; e++) {
            if (module) { /* M4.2: the core's standard screen, from the module's parameters (the shift layer's while held) */
                const int p = layer(&k) + e;
                if (os.over == OVER_MOD && !layer(&k) && e >= 2) { /* the target: its place, its parameter's value */
                    const jim_unit u = mode_channel(os.mode);
                    const unsigned mk = os.mod_shown[u];
                    const jim_module *t = jim_os_slot_module((jim_unit)os.target[u][mk].unit, os.target[u][mk].place);
                    const uint8_t *tv = jim_audio_values((jim_unit)os.target[u][mk].unit, os.target[u][mk].place);
                    const int ok = t && movable(t, os.target[u][mk].param);
                    const char *label = !ok ? "no target" : e == 2 ? t->name : t->params[os.target[u][mk].param].name;
                    jim_ui_param_bar(c, (jim_encoder)e, a.x0 + e * cell, top, cell, height,
                                     ok && e == 3 && tv ? tv[os.target[u][mk].param] : ok ? VALUE_MAX : 0, VALUE_MAX, label);
                    continue;
                }
                jim_ui_param_bar(c, (jim_encoder)e, a.x0 + e * cell, top, cell, height, mode_values(os.mode)[p],
                                 VALUE_MAX, k.params[p].name ? k.params[p].name : "-");
            } else {
                jim_ui_encoder_bar(c, (jim_encoder)e, a.x0 + e * cell, top, cell, height, os.blank[e],
                                   VALUE_MAX);
            }
        }
    }
    if (!os.help && os.octave_until && (int32_t)(os.now_ms - os.octave_until) < 0) { /* the stock's: the octave, big, for a moment */
        char n[4];
        jim_decimal(n, os.octave);
        jim_ui_big_value(c, "octave", n, "octave");
    }
    if (os.help) { /* the help conventions (docs/plans/ui-kit.md): the module's controls, then its notes */
        jim_ui_hint hints[40];
        const jim_controls k = controls_of(module, mode_state(os.mode));
        int n = module_hints(&k, hints, 38);
        for (int i = 0; os.over == OVER_MOD && i < n; i++) { /* a modulator's white and orange: the host's target */
            if (hints[i].encoder >= JIM_ENCODER_3 && !hints[i].press && !hints[i].text) {
                hints[i].text = hints[i].encoder == JIM_ENCODER_3 ? "target" : "its parameter";
            }
        }
        if (has_effects(os.mode)) {
            n = shell_t_hints(hints, n, 40);
        } else if (!module) {
            hints[n++] = key_hint(JIM_UI_KEY_SYNTH, "synth", 0);
            hints[n++] = key_hint(JIM_UI_KEY_DRUM, "drum", 0);
        }
        static char title[JIM_UI_VALUE_MAX];
        jim_str_copy(title, sizeof title, os.over ? over_names[os.over] : mode_names[os.mode]);
        jim_str_append(title, sizeof title, " / ");
        jim_str_append(title, sizeof title, module ? module->name : "help");
        jim_ui_hints(c, title, hints, n, os.help_scroll);
    }
}

/* E89: the frame clock follows what a present cost (microseconds; 0 where the platform doesn't say). */
static void paced(uint32_t us)
{
    uint32_t ms = us * FRAME_SHARE / 1000u;
    ms = ms < FRAME_MS ? FRAME_MS : ms > FRAME_MS_MAX ? FRAME_MS_MAX : ms;
    const int slow = ms > FRAME_MS, was = os.frame_ms > FRAME_MS;
    os.frame_ms = ms;
    if (slow != was) {
        char line[64], n[12];
        jim_str_copy(line, sizeof line, slow ? "frames slowed: drawing took " : "frames at full rate: drawing took ");
        jim_decimal(n, (int32_t)us);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, " us");
        jim_hal_log(JIM_LOG_INFO, "os", line);
    }
}

static void present(void)
{
    jim_ui_set_time(os.now_ms); /* the icons' clock: one time for every part of the frame */
    paced(jim_hal_present());
    os.animated = jim_ui_animated(); /* E104: it drew icons: they move, so the next frame comes too */
    os.frames++;
    os.dirty = 0;
    os.partly = 0;
}

/* Part of the scene changed: grow the area to redraw. */
static void changed(jim_rect r)
{
    if (!os.partly) {
        os.changed = r;
        os.partly = 1;
        return;
    }
    os.changed.x0 = r.x0 < os.changed.x0 ? r.x0 : os.changed.x0;
    os.changed.y0 = r.y0 < os.changed.y0 ? r.y0 : os.changed.y0;
    os.changed.x1 = r.x1 > os.changed.x1 ? r.x1 : os.changed.x1;
    os.changed.y1 = r.y1 > os.changed.y1 ? r.y1 : os.changed.y1;
}

void jim_os_start(int width, int height, jim_rect safe, uint32_t now_ms)
{
    (void)now_ms;
    os.width = width;
    os.height = height;
    jim_ui_set_safe(safe);
    os.mode = MODE_SYNTH;
    for (int p = 0; p < (int)JIM_PARAM_COUNT; p++) {
        os.blank[p] = VALUE_MAX / 2;
    }
    for (int m = 0; m < MODE_COUNT; m++) {
        os.page[m] = PAGE_SOURCE;
    }
    for (unsigned u = 0; u < JIM_UNITS; u++) {
        os.selected[u] = 1;
        os.row[u] = 1;
    }
    os.view = VIEW_PAGE;
    os.browse = 0;
    os.octave = 0;
    os.drums = 0;
    for (int k = 0; k < 24; k++) {
        os.held[k] = 0;
        os.held_note[k] = 0;
    }
    os.over = OVER_NONE;
    os.bend = 0;
    for (int i = 0; i < 2; i++) { /* the voice banks at their start (jim/dsp/voice.h), sent when a source takes them */
        for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
            os.voice[i][p] = (uint8_t)((jim_voice_bank.params[p].initial * VALUE_MAX + Q15_MAX / 2) / Q15_MAX);
        }
        os.voice_sent[i] = 0;
    }
    for (unsigned u = 0; u < JIM_UNITS; u++) { /* each source (and the tape) starts where its screen does */
        const jim_module *module = jim_os_slot_module((jim_unit)u, 0);
        for (int p = 0; p < (int)JIM_PARAM_COUNT; p++) {
            if (module && module->params[p].name && !(module->endless & (1u << p))) {
                send_param((jim_unit)u, 0, p); /* an endless control has no value (E98) */
            }
        }
    }
    os.last_input = now_ms;
    os.asleep = 0;
    os.battery = jim_hal_battery_percent();
    os.charging = jim_hal_battery_charging();
    os.next_battery = now_ms + 1000u;
    os.help = 0;
    os.shift = 0;
    os.finder = 0;
    os.settings = 0;
    os.setting = 0;
    os.timeout = TIMEOUT_START;
    os.force_simple = 0;
    os.frames = 0;
    jim_hal_log(JIM_LOG_INFO, "os", "JimOS " JIM_OS_VERSION " started");
    present();
}

/* The keyboard: f3 (the lowest key) is MIDI 53. */
#define LOWEST_NOTE 53
#define OCTAVES 3   /* the arrows move the keyboard -3..+3 octaves (the owner, 2026-12-03): f3 + 3 octaves' top is 112 */
#define DRUM_NOTE 36 /* E98: the drum slot's key 0 (jim/engines/drumsynth.h's JIM_DRUMSYNTH_NOTE_BASE) */

static void send_param(jim_unit unit, unsigned place, int e)
{
    const uint8_t *values = jim_audio_values(unit, place);
    if (!values) {
        return;
    }
    const jim_module *m = jim_os_slot_module(unit, place);
    const jim_event ev = { 0, JIM_EVENT_PARAM, 0, 0, (uint8_t)e, jim_audio_value_q15(m ? m->choices[e] : 0, values[e]) };
    to_module(unit, place, &ev);
}

/* The settings page's controls; 1 if `event` was one of them. Orange (enc4) turned scrolls (the owner, 2026-12-02:
 * orange scrolls every list), white (enc3) turned edits the selected row; a blue click does nothing (the top page; a mode
 * key leaves settings, the owner), an orange click goes to the next page (there
 * is only one so far). Notes still play. */
static int settings_input(const jim_input *event)
{
    if (event->kind == JIM_INPUT_TURN) {
        if (event->id == JIM_ENCODER_4) { /* the owner, 2026-12-02: orange scrolls every list; white changes the row */
            os.setting = clamp(os.setting + event->delta, 0, SETTINGS - 1);
        } else if (event->id == JIM_ENCODER_3 && os.setting == 0) {
            os.timeout = clamp(os.timeout + event->delta, 0, TIMEOUTS - 1);
            jim_hal_log(JIM_LOG_INFO, "settings", timeout_names[os.timeout]);
        } else if (event->id == JIM_ENCODER_3 && os.setting == 1) {
            os.force_simple = event->delta > 0;
            jim_hal_log(JIM_LOG_INFO, "settings", os.force_simple ? "force simple synth view: on"
                                                                    : "force simple synth view: off");
        }
        return 1; /* every encoder belongs to the page while it is open */
    }
    if (event->id == JIM_KEY_ENC1) {
        return 1; /* the owner: settings' top page has nothing to go back to; a mode key leaves it */
    }
    if (event->kind == JIM_INPUT_KEY_DOWN && event->id == JIM_KEY_ENC4) {
        if (os.setting == ROW_FINDER) { /* orange click on a row that opens something: open it */
            os.settings = 0;
            os.finder = 1;
            jim_safe_finder_open(jim_ui_safe(), os.width, os.height);
            return 1;
        }
        return 1; /* orange click elsewhere: the next page; there is no page 2 yet */
    }
    return event->id == JIM_KEY_ENC1 || event->id == JIM_KEY_ENC4; /* their key-ups */
}

/* An event for a mode's module. Its screen shows the module's state, which changes only when the audio path handles
 * the event: the shell redraws then too, or a present between the input and the audio's next block would show the
 * state before it until something else redrew (E90). */
static void to_module(jim_unit unit, unsigned place, const jim_event *ev)
{
    jim_audio_send_to(unit, place, ev);
    os.await_mark = jim_audio_mark();
    os.awaiting = 1;
}

/* M7: a message for outside (the ring drops the newest when full). */
static void midi_send(uint8_t status, uint8_t data1, uint8_t data2)
{
    if ((uint8_t)(os.midi_out_head - os.midi_out_tail) >= 32u) {
        return;
    }
    uint8_t *m = os.midi_out[os.midi_out_head & 31u];
    m[0] = status, m[1] = data1, m[2] = data2;
    os.midi_out_head++;
}

int jim_os_midi_out(uint8_t message[3])
{
    if (os.midi_out_head == os.midi_out_tail) {
        return 0;
    }
    const uint8_t *m = os.midi_out[os.midi_out_tail & 31u];
    message[0] = m[0], message[1] = m[1], message[2] = m[2];
    os.midi_out_tail++;
    return 1;
}

/* A MIDI note off for the note MIDI started, wherever it went. */
static void midi_note_off(uint8_t note)
{
    const uint8_t at = os.midi_slot[note];
    if (!at) {
        return;
    }
    const jim_slot slot = (jim_slot)((at & 0x7Fu) - 1u);
    const jim_event ev = { 0, JIM_EVENT_NOTE_OFF, note, 0, 0, 0 };
    if (at & 0x80u) {
        jim_audio_send_to(slot == JIM_SLOT_DRUM ? JIM_UNIT_DRUM : JIM_UNIT_SYNTH, JIM_NOTE_PLACE, &ev);
    } else {
        jim_audio_send(slot, &ev);
    }
    os.midi_slot[note] = 0;
}

void jim_os_midi(uint8_t status, uint8_t data1, uint8_t data2)
{
    const uint8_t kind = status & 0xF0u, note = data1 & 0x7Fu;
    if (os.standby) {
        return;
    }
    if (kind == 0x80u || (kind == 0x90u && data2 == 0)) {
        midi_note_off(note);
        return;
    }
    if (kind == 0x90u) {
        midi_note_off(note); /* the same note again: the old one ends first */
        const jim_unit channel = keyboard_channel();
        const jim_slot slot = channel == JIM_UNIT_DRUM ? JIM_SLOT_DRUM : JIM_SLOT_SYNTH;
        const int via_effect = jim_os_note_is_on(channel);
        const jim_event ev = { 0, JIM_EVENT_NOTE_ON, note, (uint8_t)(data2 & 0x7Fu), 0, 0 };
        if (via_effect) {
            jim_audio_send_to(channel, JIM_NOTE_PLACE, &ev);
        } else {
            jim_audio_send(slot, &ev);
        }
        os.midi_slot[note] = (uint8_t)((slot + 1u) | (via_effect ? 0x80u : 0u));
        return;
    }
    if (kind == 0xB0u && data1 == 123u) { /* all notes off */
        for (unsigned n = 0; n < 128u; n++) {
            midi_note_off((uint8_t)n);
        }
    }
}

static void play(jim_key key, int down)
{
    const int k = key - JIM_KEY_NOTE_0;
    if (down) {
        /* E98: the keyboard plays the instrument chosen last, as on the OP-1: the drum's 24 keys are notes 36 to 59
         * (its kit; the octave keys don't move them), the synth's follow the octave */
        const int drums = keyboard_channel() == JIM_UNIT_DRUM;
        const int note = drums ? DRUM_NOTE + k : LOWEST_NOTE + k + 12 * os.octave;
        os.held[k] = (uint8_t)note;
        os.held_slot[k] = (uint8_t)(drums ? JIM_SLOT_DRUM : JIM_SLOT_SYNTH);
        /* ADR 0009: while the channel's note effect is on, the keyboard plays it (shift in `param`: endless records) */
        os.held_note[k] = (uint8_t)jim_os_note_is_on(keyboard_channel());
        const jim_event ev = { 0, JIM_EVENT_NOTE_ON, (uint8_t)note, 100, (uint8_t)(os.shift ? JIM_NOTE_SHIFT : 0), 0 };
        midi_send(0x90u, (uint8_t)note, 100u); /* M7: for outside (USB MIDI) */
        if (os.held_note[k]) {
            jim_audio_send_to(keyboard_channel(), JIM_NOTE_PLACE, &ev);
        } else {
            jim_audio_send((jim_slot)os.held_slot[k], &ev);
        }
    } else if (os.held[k]) {
        const jim_event ev = { 0, JIM_EVENT_NOTE_OFF, os.held[k], 0, (uint8_t)(os.shift ? JIM_NOTE_SHIFT : 0), 0 };
        midi_send(0x80u, os.held[k], 0u);
        if (os.held_note[k]) {
            jim_audio_send_to(os.held_slot[k] == JIM_SLOT_DRUM ? JIM_UNIT_DRUM : JIM_UNIT_SYNTH, JIM_NOTE_PLACE, &ev);
        } else {
            jim_audio_send((jim_slot)os.held_slot[k], &ev);
        }
        os.held[k] = 0;
    }
}

/* Back to the effect T3 shows. */
static void show_effects(int mode)
{
    os.view = VIEW_PAGE;
    os.page[mode] = PAGE_EFFECTS; /* the master's too: its T1 is the mixer (ADR 0009) */
}

/* The effects keys (ADR 0008; the owner's design, E100), in synth, drum and master modes; 1 if `key` was one of them.
 *   T1: the source. T3: the effect last shown, or the first ("no effects" when there is none).
 *   Shift + T3: the effects list: a row per effect in order, then "add new effect".
 *   On the list: orange click opens the effect, or on "add new effect" the effects to add; shift + orange click asks to
 *   delete the effect. On the effects to add: orange click adds it at the end and opens it, blue click goes back.
 *   On the pop-up: orange click deletes, any other key keeps it. */
static int effects_key(jim_key key, int down)
{
    const int mode = os.mode;
    if (os.settings || os.finder || !has_effects(mode)) {
        return 0;
    }
    const jim_unit unit = mode_unit(mode);
    const unsigned length = jim_os_chain_length(unit);
    const int encoder = key >= JIM_KEY_ENC1 && key <= JIM_KEY_ENC4;
    if (os.view == VIEW_CONFIRM) { /* every key answers the pop-up */
        if (down && key != JIM_KEY_SHIFT) {
            if (key == JIM_KEY_ENC4 && !os.shift && jim_os_remove(unit, os.row[unit]) == 0) {
                const unsigned left = jim_os_chain_length(unit);
                os.row[unit] = os.row[unit] > left + 1u ? left + 1u : os.row[unit];
                os.selected[unit] = os.selected[unit] > left ? left : os.selected[unit];
            }
            os.view = VIEW_LIST;
        }
        return key != JIM_KEY_SHIFT;
    }
    if (key == JIM_KEY_T1 || key == JIM_KEY_T3) {
        if (down) {
            jim_browser_close(); /* Presets hook: Platform to take or redo. T1 and T3 leave the browser */
        }
        if (down && key == JIM_KEY_T1 && os.shift && mode != MODE_MASTER) {
            /* Presets hook: Platform to take or redo. Shift + T1: the sound browser (as shift + T3 the effects list) */
            os.view = VIEW_PAGE;
            os.page[mode] = PAGE_SOURCE;
            jim_browser_open(unit);
        } else if (down && key == JIM_KEY_T3 && os.shift) {
            os.view = VIEW_LIST;
            const unsigned shown = shown_effect(unit);
            os.row[unit] = shown ? shown : length + 1u;
        } else if (down && key == JIM_KEY_T3) {
            show_effects(mode);
        } else if (down && (mode != MODE_MASTER || jim_os_slot_module(JIM_UNIT_MIXER, 0))) {
            os.view = VIEW_PAGE; /* the source; the mixer key's T1, the mixer (ADR 0009) */
            os.page[mode] = PAGE_SOURCE;
        }
        return 1;
    }
    if (os.view == VIEW_PAGE || !encoder) {
        return 0; /* the other keys, and an effect's own page, as before */
    }
    if (!down) {
        return 1;
    }
    if (os.view == VIEW_ADD) {
        if (key == JIM_KEY_ENC4) {
            const jim_module *const *list;
            const unsigned count = jim_audio_catalogue(&list);
            if (os.browse < count && jim_os_insert(unit, length + 1u, list[os.browse]) == 0) {
                os.selected[unit] = length + 1u; /* straight to its page */
                show_effects(mode);
            } else if (os.browse < count) { /* refused (the log says why: over budget, no memory, a full chain) */
                jim_str_copy(os.notice, sizeof os.notice, "can't add ");
                jim_str_append(os.notice, sizeof os.notice, list[os.browse]->name);
                os.notice_until = os.now_ms + 4000u;
            }
        } else if (key == JIM_KEY_ENC1) {
            os.view = VIEW_LIST; /* blue click: back */
        }
        return 1;
    }
    /* the effects list */
    if (key == JIM_KEY_ENC1) { /* blue click: back to the effect shown */
        show_effects(mode);
    } else if (key == JIM_KEY_ENC4 && os.shift) {
        if (os.row[unit] <= length) {
            os.view = VIEW_CONFIRM;
        }
    } else if (key == JIM_KEY_ENC4) {
        if (os.row[unit] > length) {
            os.view = VIEW_ADD;
            os.browse = 0;
        } else {
            os.selected[unit] = os.row[unit];
            show_effects(mode);
        }
    }
    return 1;
}

/* ADR 0009's pages over a mode; 1 if `key` was theirs.
 *   T2 (synth, drum): the voice bank, if the source plays the shared voice (JIM_FLAG_VOICE).
 *   The sequencer key (synth, drum): the channel's note effect on, and its page; again on its page: off. Shift + it, or
 *   it with none chosen: the list. On the list: orange click plays the row's, blue click goes back. From tape or mixer
 *   mode: the sequencer visited last (synth's or drum's), its page, on or off as it is (the owner, 2026-12-03).
 *   The tempo key: the clock's page; again: leaves it (unless its module takes it: tap tempo).
 *   The COM key: the recorder's page (album); again: leaves it. Shift + COM is reserved.
 *   T1 and T3 leave a page for the mode's own. */
static int pages_key(jim_key key, int down)
{
    if (os.settings || os.finder || os.help) {
        return 0;
    }
    const int channel_mode = os.mode == MODE_SYNTH || os.mode == MODE_DRUM;
    const jim_unit ch = mode_channel(os.mode);
    if (os.over == OVER_MOD_LIST && key >= JIM_KEY_ENC1 && key <= JIM_KEY_ENC4) {
        const jim_unit u = mode_channel(os.mode);
        unsigned held[JIM_MODS_MAX];
        const unsigned n = mods_held(u, held);
        if (!down) {
            return 1;
        }
        if (key == JIM_KEY_ENC1) { /* back: from adding to the list, from the list to the page */
            os.over = os.mod_adding ? OVER_MOD_LIST : n ? OVER_MOD : OVER_NONE;
            os.mod_adding = 0;
            os.mod_row = 0;
        } else if (key == JIM_KEY_ENC4 && os.mod_adding) {
            const jim_module *list[16];
            const unsigned count = modulators(list);
            unsigned k = 0;
            while (k < JIM_MODS_MAX && jim_os_slot_module(u, JIM_MOD_PLACE + k)) {
                k++;
            }
            if (os.mod_row < count && k < JIM_MODS_MAX && jim_os_put(u, JIM_MOD_PLACE + k, list[os.mod_row]) == 0) {
                os.target[u][k].param = -1; /* no target until white or orange picks one */
                os.mod_shown[u] = k;
                os.mod_adding = 0;
                os.over = OVER_MOD;
            }
        } else if (key == JIM_KEY_ENC4 && os.mod_row < n && os.shift) { /* remove it */
            jim_os_put(u, JIM_MOD_PLACE + held[os.mod_row], 0);
            os.mod_row = os.mod_row > 0 && os.mod_row >= n - 1u ? os.mod_row - 1u : os.mod_row;
        } else if (key == JIM_KEY_ENC4 && os.mod_row < n) { /* open it */
            os.mod_shown[u] = held[os.mod_row];
            os.over = OVER_MOD;
        } else if (key == JIM_KEY_ENC4) { /* add new modulator */
            os.mod_adding = 1;
            os.mod_row = 0;
        }
        return 1;
    }
    if (os.over == OVER_NOTE_LIST && key >= JIM_KEY_ENC1 && key <= JIM_KEY_ENC4) {
        if (down && key == JIM_KEY_ENC4) {
            const jim_module *list[16];
            const unsigned n = note_effects(list);
            if (os.note_row < n && (jim_os_slot_module(ch, JIM_NOTE_PLACE) == list[os.note_row] ||
                                    jim_os_put(ch, JIM_NOTE_PLACE, list[os.note_row]) == 0)) {
                jim_os_note_on(ch, 1);
                os.over = OVER_NOTE;
            }
        } else if (down && key == JIM_KEY_ENC1) {
            os.over = OVER_NONE;
        }
        return 1;
    }
    switch (key) {
    case JIM_KEY_T1:
    case JIM_KEY_T3:
        if (down && os.over) {
            os.over = OVER_NONE; /* and the effects keys go on to show the mode's page */
        }
        return 0;
    case JIM_KEY_T2: {
        if (os.mode == MODE_MASTER) { /* ADR 0009: the mixer key's T2, the master's first EQ (its effects page) */
            for (unsigned p = 1; down && p <= jim_os_chain_length(JIM_UNIT_MASTER); p++) {
                const jim_module *m = jim_os_slot_module(JIM_UNIT_MASTER, p);
                if (m && jim_str_equal(m->id, "org.jimos.eq")) {
                    os.selected[JIM_UNIT_MASTER] = p;
                    os.over = OVER_NONE;
                    os.view = VIEW_PAGE;
                    os.page[MODE_MASTER] = PAGE_EFFECTS;
                    break;
                }
            }
            return 1;
        }
        const jim_module *src = channel_mode ? jim_os_slot_module(ch, 0) : 0;
        if (down && src && (src->flags & JIM_FLAG_VOICE)) {
            jim_browser_close();
            os.view = VIEW_PAGE;
            os.over = OVER_VOICE;
        }
        return channel_mode;
    }
    case JIM_KEY_T4: /* the modulators (the owner: T4 everywhere), in synth, drum and mixer modes */
        if (down && (channel_mode || os.mode == MODE_MASTER)) {
            jim_browser_close();
            os.view = VIEW_PAGE;
            unsigned held[JIM_MODS_MAX];
            const unsigned n = mods_held(ch, held);
            os.mod_adding = 0;
            if (os.shift || !n) { /* the list; with none, straight to it (as the effects list) */
                os.over = OVER_MOD_LIST;
                os.mod_row = 0;
                for (unsigned i = 0; i < n; i++) {
                    os.mod_row = held[i] == os.mod_shown[ch] ? i : os.mod_row;
                }
            } else {
                if (!jim_os_slot_module(ch, JIM_MOD_PLACE + os.mod_shown[ch])) {
                    os.mod_shown[ch] = held[0]; /* the one shown last, or the first */
                }
                os.over = OVER_MOD;
            }
        }
        return channel_mode || os.mode == MODE_MASTER;
    case JIM_KEY_SEQ:
        if (down) {
            /* the owner (2026-12-03): from tape or mixer, the sequencer visited last (synth's or drum's), its page as it
             * is, on or off; in synth or drum mode, that channel's */
            if (!channel_mode) {
                switch_mode(os.seq_drum ? MODE_DRUM : MODE_SYNTH);
            }
            const jim_unit c = mode_channel(os.mode);
            jim_browser_close();
            os.view = VIEW_PAGE;
            const jim_module *list[16];
            const unsigned n = note_effects(list);
            if (os.shift) { /* shift + it: which sequencer (the list) */
                os.note_row = 0;
                for (unsigned i = 0; i < n; i++) {
                    os.note_row = list[i] == jim_os_slot_module(c, JIM_NOTE_PLACE) ? i : os.note_row;
                }
                os.over = OVER_NOTE_LIST;
            } else if (!jim_os_slot_module(c, JIM_NOTE_PLACE)) { /* none chosen yet: the first, on */
                if (n && jim_os_put(c, JIM_NOTE_PLACE, list[0]) == 0) {
                    os.over = OVER_NOTE;
                }
            } else if (!channel_mode) { /* come from elsewhere: just its page */
                os.over = OVER_NOTE;
            } else { /* the owner (stock): the channel's sequencer on or off, whichever it is; its page either way */
                jim_os_note_on(c, !jim_os_note_is_on(c));
                os.over = OVER_NOTE;
            }
        }
        return 1;
    case JIM_KEY_TEMPO:
        if (down) {
            jim_browser_close();
            os.over = os.over == OVER_TEMPO ? OVER_NONE : jim_os_slot_module(JIM_UNIT_CLOCK, 0) ? OVER_TEMPO : os.over;
        }
        return 1;
    case JIM_KEY_USB:
        if (down && !os.shift) {
            jim_browser_close();
            os.over = os.over == OVER_ALBUM ? OVER_NONE : jim_os_slot_module(JIM_UNIT_RECORDER, 0) ? OVER_ALBUM : os.over;
        }
        return 1;
    default:
        return 0;
    }
}

/* Turns on the effects list and the effects to add (E100); 1 if it was one. Orange: the row (shift: moves the effect);
 * blue, green and white: the row's listed parameters (ABI 5). */
static int effects_turn(const jim_input *event)
{
    if (!has_effects(os.mode) || os.view == VIEW_PAGE || os.settings || os.finder) {
        return 0;
    }
    const jim_unit unit = mode_unit(os.mode);
    const unsigned length = jim_os_chain_length(unit);
    if (os.view == VIEW_ADD) {
        const jim_module *const *list;
        const unsigned count = jim_audio_catalogue(&list);
        if (event->id == JIM_ENCODER_4 && count) {
            os.browse = (unsigned)clamp((int)os.browse + event->delta, 0, (int)count - 1);
        }
    } else if (os.view == VIEW_LIST && event->id == JIM_ENCODER_4 && os.shift) {
        for (int d = event->delta; d != 0 && os.row[unit] <= length; d += d > 0 ? -1 : 1) {
            if (jim_os_move(unit, os.row[unit], d > 0 ? 1 : -1) != 0) {
                break;
            }
            os.row[unit] = d > 0 ? os.row[unit] + 1u : os.row[unit] - 1u;
            os.selected[unit] = os.row[unit];
        }
    } else if (os.view == VIEW_LIST && event->id == JIM_ENCODER_4) {
        os.row[unit] = (unsigned)clamp((int)os.row[unit] + event->delta, 1, (int)length + 1);
    } else if (os.view == VIEW_LIST && event->id != JIM_ENCODER_4 && os.row[unit] <= length) {
        /* blue, green, white: the row's listed controls (ABI 5) */
        const jim_module *m = jim_os_slot_module(unit, os.row[unit]);
        uint8_t *values = jim_audio_values(unit, os.row[unit]);
        const int lp = listed_param(m, (unsigned)(event->id - JIM_ENCODER_1));
        if (values && lp >= 0) {
            values[lp] = (uint8_t)clamp((int)values[lp] + event->delta, 0, VALUE_MAX);
            send_param(unit, os.row[unit], lp);
        }
    }
    os.dirty = 1;
    return 1;
}

/* E104 (the owner): a mode key opens the mode's main page, and the mode left forgets where it was (its page, the
 * effect T3 showed, the list's row), as the stock firmware does: a fresh start each time. */
static void switch_mode(int mode)
{
    os.over = OVER_NONE;
    const jim_unit left = mode_unit(os.mode);
    os.page[os.mode] = PAGE_SOURCE;
    os.selected[left] = 1;
    os.row[left] = 1;
    os.mode = mode;
    os.page[os.mode] = PAGE_SOURCE;
    os.view = VIEW_PAGE;
    if (os.mode == MODE_SYNTH || os.mode == MODE_DRUM) {
        os.drums = os.mode == MODE_DRUM; /* E98: the keyboard's instrument, kept through tape and mixer */
    }
}

void jim_os_input(const jim_input *event, uint32_t now_ms)
{
    if (os.standby) {
        return; /* the switch is off: nothing plays */
    }
    os.last_input = now_ms;
    if (os.asleep) {
        os.asleep = 0; /* the first input only wakes the screen */
        os.dirty = 1;
        jim_hal_log(JIM_LOG_INFO, "os", "screensaver off");
        return;
    }
    if (os.crash_lines) {
        os.crash_lines = 0; /* the first input only closes the crash page */
        os.dirty = 1;
        return;
    }
    if (os.finder && event->kind == JIM_INPUT_TURN) {
        os.dirty |= jim_safe_finder_turn(event);
        return;
    }
    if (os.finder && event->kind == JIM_INPUT_KEY_DOWN && (event->id == JIM_KEY_ENC1 || event->id == JIM_KEY_HELP)) {
        /* a blue click (or help) closes the safe-area finder (E42), applying its rect, back to settings */
        jim_ui_set_safe(jim_safe_finder_rect());
        jim_hal_log(JIM_LOG_INFO, "safe", "finder closed; its rect is the safe area until restart");
        os.finder = 0;
        os.settings = 1;
        os.help = 0;
        os.dirty = 1;
        return;
    }
    if (os.settings && settings_input(event)) {
        os.dirty = 1;
        return;
    }
    if (jim_browser_is_open() && !os.help && jim_browser_input(event, os.shift)) { /* Presets hook: Platform to take or redo */
        os.dirty = 1;
        return;
    }
    if (event->kind == JIM_INPUT_TURN) {
        if (event->id >= JIM_ENCODER_COUNT) {
            return;
        }
        if (os.help && event->id == JIM_ENCODER_4 && jim_ui_hints_scroll_max() > 0) {
            os.help_scroll = clamp(os.help_scroll + event->delta, 0, jim_ui_hints_scroll_max()); /* E104 */
            os.dirty = 1;
            return;
        }
        if (effects_turn(event)) { /* E100: the effects list's turns */
            return;
        }
        if (os.over == OVER_TAPE_LIST) {
            const jim_module *list[16];
            const unsigned n = multitracks(list);
            if (event->id == JIM_ENCODER_4) {
                const int rows = (int)n + tape_erase_row();
                os.tape_row = (unsigned)clamp((int)os.tape_row + event->delta, 0, rows ? rows - 1 : 0);
            }
            os.dirty = 1;
            return;
        }
        if (os.over == OVER_VOICE || os.over == OVER_NOTE_LIST || os.over == OVER_MOD_LIST) {
            over_turn(event);
            return;
        }
        if (os.over == OVER_MOD && !os.shift && (event->id == JIM_ENCODER_3 || event->id == JIM_ENCODER_4)) {
            mod_target_turn(event); /* the host's half of a modulator's page: its target */
            os.dirty = 1;
            return;
        }
        const jim_module *module = mode_module(os.mode);
        const jim_controls k = controls_of(module, mode_state(os.mode));
        const int p = layer(&k) + event->id; /* shift held: the shift layer's parameter */
        if (module && !k.params[p].name) {
            return; /* the module doesn't use this control */
        }
        if (module && (k.endless & (1u << p))) { /* endless: the detents, no value kept (tape.md) */
            const jim_event ev = { 0, JIM_EVENT_TURN, 0, 0, (uint8_t)p, (q15)event->delta };
            to_module(mode_unit(os.mode), mode_place(os.mode), &ev);
            return;
        }
        uint8_t *value = &mode_values(os.mode)[p];
        *value = (uint8_t)step(*value, event->delta, module ? module->choices[p] : 0);
        if (module) {
            send_param(mode_unit(os.mode), mode_place(os.mode), p); /* both layers, the module ABI */
        }
        os.dirty = 1;
        return;
    }
    const jim_key key = (jim_key)event->id;
    const char *name = jim_key_name(key);
    if (!name[0]) {
        return;
    }
    const int down = event->kind == JIM_INPUT_KEY_DOWN;
    char line[JIM_UI_VALUE_MAX];
    jim_str_copy(line, sizeof line, name);
    jim_str_append(line, sizeof line, down ? " down" : " up");
    jim_hal_log(JIM_LOG_DEBUG, "input", line);
    const jim_module *shown = os.settings || os.finder || os.help ? 0 : mode_module(os.mode);
    if (key >= JIM_KEY_S1 && key <= JIM_KEY_S8 && !os.settings && !os.finder &&
        !(shown && (shown->keys & JIM_MKEY_BIT(module_key(key))))) {
        /* Sounds 1-8 (ADR 0009; the owner, 2026-12-03: from any mode, for the synth or drum page shown last, unless a
         * module on screen takes the number keys, as the tape does); shift + a number key: that sound, in the
         * browser (as stock) */
        if (down) {
            const jim_unit unit = os.drums ? JIM_UNIT_DRUM : JIM_UNIT_SYNTH;
            const int was_open = jim_browser_is_open();
            jim_sounds_select(unit, key - JIM_KEY_S1);
            if (os.shift || was_open) {
                os.mode = unit == JIM_UNIT_DRUM ? MODE_DRUM : MODE_SYNTH;
                os.over = OVER_NONE;
                os.view = VIEW_PAGE;
                os.page[os.mode] = PAGE_SOURCE;
                jim_browser_open(unit);
            }
            os.dirty = 1;
        }
        return;
    }
    if ((key == JIM_KEY_REC || key == JIM_KEY_PLAY || key == JIM_KEY_STOP) && !os.settings && !os.finder) {
        /* The owner (2026-12-03): the tape's transport works from every page; the clock module hears play and stop
         * too, so the click follows the tape. The module on screen still gets them below if it asks. */
        const jim_event ev = { 0, JIM_EVENT_KEY, (uint8_t)(os.shift ? 1 : 0), (uint8_t)(down ? 1 : 0),
                               (uint8_t)module_key(key), 0 };
        const jim_unit units[2] = { JIM_UNIT_TAPE, JIM_UNIT_CLOCK };
        for (int i = 0; i < 2; i++) {
            const jim_module *m = jim_os_slot_module(units[i], 0);
            if (m && m != shown && (m->keys & JIM_MKEY_BIT(module_key(key)))) {
                to_module(units[i], 0, &ev);
            }
        }
        if (!(shown && (shown->keys & JIM_MKEY_BIT(module_key(key))))) {
            os.dirty = 1;
            return;
        }
    }
    if (key == JIM_KEY_TAPE && os.shift && down && !os.settings && !os.finder && !os.help) {
        /* Shift + the tape key, from any mode: the multitracks (the owner, 2026-12-03: shift + T1 is the tape's track
         * 5). It takes the stock's erase (the guide 8.13: shift + tape): the list's "erase a track" arms it. */
        const jim_module *list[16];
        const unsigned n = multitracks(list);
        if (os.mode != MODE_MULTITRACK) {
            switch_mode(MODE_MULTITRACK);
        }
        jim_browser_close();
        os.tape_row = 0;
        for (unsigned i = 0; i < n; i++) {
            os.tape_row = list[i] == jim_os_slot_module(JIM_UNIT_TAPE, 0) ? i : os.tape_row;
        }
        os.over = OVER_TAPE_LIST;
        os.dirty = 1;
        return;
    }
    if (os.over == OVER_TAPE_LIST && key >= JIM_KEY_ENC1 && key <= JIM_KEY_ENC4 && !os.help) {
        if (down && key == JIM_KEY_ENC4) {
            const jim_module *list[16];
            const unsigned n = multitracks(list);
            if (os.tape_row < n && (list[os.tape_row] == jim_os_slot_module(JIM_UNIT_TAPE, 0) ||
                                    jim_os_put(JIM_UNIT_TAPE, 0, list[os.tape_row]) == 0)) {
                os.over = OVER_NONE;
            } else if (os.tape_row < n) {
                jim_str_copy(os.notice, sizeof os.notice, "can't use ");
                jim_str_append(os.notice, sizeof os.notice, list[os.tape_row]->name);
                os.notice_until = os.now_ms + 4000u;
            } else if (tape_erase_row()) { /* the tape's erase, as its shift + mode key armed it: back to its page */
                const jim_event press = { 0, JIM_EVENT_KEY, 1, 1, (uint8_t)JIM_MKEY_MODE, 0 };
                const jim_event release = { 0, JIM_EVENT_KEY, 1, 0, (uint8_t)JIM_MKEY_MODE, 0 };
                to_module(JIM_UNIT_TAPE, 0, &press);
                to_module(JIM_UNIT_TAPE, 0, &release);
                os.over = OVER_NONE;
            }
        } else if (down && key == JIM_KEY_ENC1) {
            os.over = OVER_NONE;
        }
        os.dirty = 1;
        return;
    }
    const jim_module *keyed = os.settings || os.finder || os.help || jim_browser_is_open() ? 0 : mode_module(os.mode);
    /* the mode's own key, pressed again, is the module's MODE key (shift + tape: erase); on the tempo page, the tempo
     * key (tap tempo). The keys that open and leave pages, and shift + mic (the source: ADR 0009), stay the core's. */
    jim_module_key mkey = module_key(key);
    if (!os.over && (int)key == (int)JIM_KEY_SYNTH + os.mode) {
        mkey = JIM_MKEY_MODE;
    } else if (os.over == OVER_TEMPO && key == JIM_KEY_TEMPO) {
        mkey = JIM_MKEY_MODE;
    }
    if ((key == JIM_KEY_MIC && (os.shift || os.over == OVER_INPUT)) || (key == JIM_KEY_SEQ && os.over == OVER_NOTE)) {
        mkey = JIM_MKEY_COUNT;
    }
    if (os.over == OVER_VOICE || os.over == OVER_NOTE_LIST || os.over == OVER_MOD_LIST) {
        keyed = 0;
    }
    if (keyed && mkey < JIM_MKEY_COUNT && (keyed->keys & JIM_MKEY_BIT(mkey))) {
        /* a key the mode's module asked for (tape.md T1): it gets it, down and up, with the shift state */
        const jim_event ev = { 0, JIM_EVENT_KEY, (uint8_t)(os.shift ? 1 : 0), (uint8_t)(down ? 1 : 0), (uint8_t)mkey, 0 };
        to_module(mode_unit(os.mode), mode_place(os.mode), &ev);
    } else if (pages_key(key, down)) {
        /* ADR 0009's pages over a mode */
    } else if (effects_key(key, down)) {
        /* T1, T3 and the effects list's keys in synth, drum and master modes (ADR 0008, E100) */
    } else if (key >= JIM_KEY_ENC1 && key < JIM_KEY_ENC1 + (int)JIM_ENCODERS && down && !os.finder) {
        /* An encoder pressed: the module's tap (4-7 with shift), if it declares one (the module ABI) */
        const jim_module *module = mode_module(os.mode);
        const jim_controls k = controls_of(module, mode_state(os.mode));
        const int t = (os.shift ? (int)JIM_PARAM_SHIFT : 0) + (key - JIM_KEY_ENC1);
        if (module && k.taps && k.taps[t]) {
            const jim_event ev = { 0, JIM_EVENT_TAP, 0, 0, (uint8_t)t, 0 };
            to_module(mode_unit(os.mode), mode_place(os.mode), &ev);
            jim_str_copy(line, sizeof line, "tap ");
            jim_str_append(line, sizeof line, k.taps[t]);
            jim_hal_log(JIM_LOG_DEBUG, "input", line);
        }
    } else if (key >= JIM_KEY_NOTE_0 && key <= JIM_KEY_NOTE_LAST) {
        play(key, down); /* the keyboard plays in every mode, as on the OP-1 */
    } else if ((key == JIM_KEY_LEFT || key == JIM_KEY_RIGHT) && ((down && os.shift) || (!down && os.bend))) {
        /* ADR 0009: shift + an arrow bends the keyboard's channel, springing back on release (the guide, p. 45) */
        os.bend = down ? (key == JIM_KEY_RIGHT ? 1 : -1) : 0;
        const jim_event ev = { 0, JIM_EVENT_BEND, 0, 0, 0, (q15)(os.bend * Q15_MAX) };
        jim_audio_send_to(keyboard_channel(), 0, &ev);
    } else if (down && (key == JIM_KEY_LEFT || key == JIM_KEY_RIGHT)) {
        os.octave = clamp(os.octave + (key == JIM_KEY_RIGHT ? 1 : -1), -OCTAVES, OCTAVES);
        os.octave_until = os.now_ms + 1000u; /* shown big for a second (the stock's) */
    } else if (key == JIM_KEY_SHIFT) {
        os.shift = down;
    } else if (key == JIM_KEY_HELP && down && os.shift && !os.settings && !os.finder) {
        os.settings = 1; /* shift + help: the settings page (the owner, 2026-12-01) */
        os.help = 0;
        jim_hal_log(JIM_LOG_INFO, "os", "settings");
    } else if (os.finder) {
        /* other keys do nothing while the finder is open */
    } else if (key == JIM_KEY_HELP) {
        os.help = down;
        os.help_scroll = 0; /* E104: help opens at its top */
    } else if (key == JIM_KEY_MIC && down) {
        if (os.shift) { /* shift + mic: the next source: mic, line, then each input module (the library: ADR 0009) */
            const jim_module *inputs[8];
            const unsigned n = jim_audio_catalogue_of(JIM_MODULE_INPUT, inputs, 8u);
            os.source = (os.source + 1) % (2 + (int)n);
            if (os.source < 2) {
                if (jim_os_slot_module(JIM_UNIT_INPUT, 0)) {
                    jim_os_put(JIM_UNIT_INPUT, 0, 0);
                }
                os.line_in = os.source == 1;
                jim_hal_sound_in_select(os.line_in ? JIM_SOUND_IN_LINE : JIM_SOUND_IN_MIC);
            } else if (jim_os_put(JIM_UNIT_INPUT, 0, inputs[os.source - 2]) != 0) {
                os.source = 0; /* refused (no memory): back to the mic */
                os.line_in = 0;
                jim_hal_sound_in_select(JIM_SOUND_IN_MIC);
            }
            const int module = jim_os_slot_module(JIM_UNIT_INPUT, 0) != 0;
            os.over = os.monitor && module && !os.over ? OVER_INPUT
                      : os.over == OVER_INPUT && !module ? OVER_NONE : os.over;
        } else { /* mic: the external input on or off (tape.md T8: in tape mode it is what gets recorded) */
            os.monitor = !os.monitor;
            jim_audio_monitor(os.monitor);
            if (os.monitor && jim_os_slot_module(JIM_UNIT_INPUT, 0)) { /* ADR 0009: its module's page (the library) */
                jim_browser_close();
                os.over = OVER_INPUT;
            } else if (!os.monitor && os.over == OVER_INPUT) {
                os.over = OVER_NONE;
            }
            jim_hal_log(JIM_LOG_INFO, "os", os.monitor ? "input on" : "input off");
        }
    } else if (down && key >= JIM_KEY_SYNTH && key <= JIM_KEY_MIXER) {
        jim_browser_close(); /* Presets hook: Platform to take or redo. A mode key leaves the browser */
        os.over = OVER_NONE; /* and any page over the mode */
        if (os.settings) { /* the owner: a key on the unit leaves settings, for that mode */
            os.settings = 0;
            jim_hal_log(JIM_LOG_INFO, "os", "settings closed");
        }
        switch_mode(key - JIM_KEY_SYNTH);
        jim_str_copy(line, sizeof line, "mode ");
        jim_str_append(line, sizeof line, mode_names[os.mode]);
        jim_hal_log(JIM_LOG_INFO, "os", line);
    }
    if (os.over == OVER_NOTE || os.over == OVER_NOTE_LIST) {
        os.seq_drum = os.mode == MODE_DRUM; /* the sequencer visited last: the sequencer key's from tape or mixer */
    }
    os.dirty = 1;
}

/* One step of the logo: a pixel along each axis; at an edge of the safe area it turns back and changes colour. */
static void saver_step(void)
{
    const jim_rect a = jim_ui_safe();
    const int w = JIM_UI_LOGO_W, h = JIM_UI_LOGO_H;
    changed((jim_rect){ os.logo_x, os.logo_y, os.logo_x + w, os.logo_y + h }); /* where it was */
    int bounced = 0;
    os.logo_x += os.dx;
    os.logo_y += os.dy;
    if (os.logo_x <= a.x0 || os.logo_x + w >= a.x1) {
        os.dx = -os.dx;
        bounced = 1;
    }
    if (os.logo_y <= a.y0 || os.logo_y + h >= a.y1) {
        os.dy = -os.dy;
        bounced = 1;
    }
    os.logo_x = os.logo_x < a.x0 ? a.x0 : os.logo_x + w > a.x1 ? a.x1 - w : os.logo_x;
    os.logo_y = os.logo_y < a.y0 ? a.y0 : os.logo_y + h > a.y1 ? a.y1 - h : os.logo_y;
    if (bounced) {
        os.colour = (os.colour + 1) % JIM_ENCODER_COUNT;
    }
    changed((jim_rect){ os.logo_x, os.logo_y, os.logo_x + w, os.logo_y + h }); /* where it is */
}

static void saver_start(uint32_t now_ms)
{
    const jim_rect a = jim_ui_safe();
    const int w = JIM_UI_LOGO_W, h = JIM_UI_LOGO_H;
    /* Where it starts varies with how long the OS has run, so it doesn't always trace the same path. */
    const uint32_t r = now_ms / SAVER_MS;
    os.logo_x = a.x0 + 1 + (int)(r % (uint32_t)(a.x1 - a.x0 - w - 2));
    os.logo_y = a.y0 + 1 + (int)((r / 7u) % (uint32_t)(a.y1 - a.y0 - h - 2));
    os.dx = r & 1u ? -1 : 1;
    os.dy = r & 2u ? -1 : 1;
    os.colour = (int)(r % JIM_ENCODER_COUNT);
    os.next_step = now_ms + SAVER_MS;
    os.dirty = 1;
}

void jim_os_tick(uint32_t now_ms)
{
    os.now_ms = now_ms;
    if (os.standby) {
        os.last_input = now_ms; /* no screensaver: the screen is black already */
    }
    const uint32_t sleep_ms = timeouts_ms[os.timeout];
    if (!os.asleep && sleep_ms && now_ms - os.last_input >= sleep_ms) {
        os.asleep = 1;
        os.help = 0;
        jim_hal_log(JIM_LOG_INFO, "os", "screensaver on (no input for the screen timeout)");
        saver_start(now_ms);
    } else if (os.asleep && (int32_t)(now_ms - os.next_step) >= 0) {
        os.next_step += SAVER_MS;
        if ((int32_t)(now_ms - os.next_step) >= 0) {
            os.next_step = now_ms + SAVER_MS; /* fell behind: don't run to catch up */
        }
        saver_step();
    }
    if ((int32_t)(now_ms - os.next_battery) >= 0) { /* E70: the header follows the battery */
        os.next_battery = now_ms + 1000u;
        if (!os.low_since && jim_hal_battery_low()) { /* E83: the page, then standby 10 s later */
            os.low_since = now_ms ? now_ms : 1u;
            os.asleep = 0;
            os.last_input = now_ms; /* no screensaver over the page */
            os.dirty = 1;
            jim_hal_log(JIM_LOG_WARN, "os", "battery low: standby in 10 s");
        } else if (os.low_since && !os.standby && now_ms - os.low_since >= 10000u) {
            jim_os_power(0, now_ms);
        }
        const int percent = jim_hal_battery_percent(), charging = jim_hal_battery_charging();
        if (percent != os.battery || charging != os.charging) {
            os.battery = percent;
            os.charging = charging;
            os.dirty |= !os.asleep;
        }
    }
    jim_audio_collect(); /* ADR 0008: memory of removed effects, once the audio path has let go */
    { /* JIM_EVENT_SHOWN: a module's page came or went (the tape previews its record level while shown) */
        const jim_module *m = os.asleep || os.standby || os.settings || os.finder ? 0 : mode_module(os.mode);
        const jim_unit u = mode_unit(os.mode);
        const unsigned p = mode_place(os.mode);
        if (m != os.shown_module || (m && (u != os.shown_unit || p != os.shown_place))) {
            if (os.shown_module && jim_os_slot_module(os.shown_unit, os.shown_place) == os.shown_module) {
                const jim_event gone = { 0, JIM_EVENT_SHOWN, 0, 0, 0, 0 };
                jim_audio_send_to(os.shown_unit, os.shown_place, &gone);
            }
            if (m) {
                const jim_event came = { 0, JIM_EVENT_SHOWN, 0, 0, 0, 1 };
                jim_audio_send_to(u, p, &came);
            }
            os.shown_module = m;
            os.shown_unit = u;
            os.shown_place = p;
        }
    }
    jim_audio_album();
    for (int i = 0; i < 2; i++) { /* ADR 0009: a new source playing the shared voice gets the channel's bank */
        const jim_unit u = i ? JIM_UNIT_DRUM : JIM_UNIT_SYNTH;
        const jim_module *m = jim_os_slot_module(u, 0);
        const void *state = jim_audio_slot_state(u, 0);
        if (m && (m->flags & JIM_FLAG_VOICE) && state != os.voice_sent[i]) {
            os.voice_sent[i] = state;
            for (int p = 0; p < (int)JIM_PARAM_COUNT; p++) {
                send_voice(u, p);
            }
        }
    }
    if (os.over == OVER_VOICE) { /* a source without the voice (a sound changed): its page goes */
        const jim_module *m = jim_os_slot_module(mode_channel(os.mode), 0);
        if (!m || !(m->flags & JIM_FLAG_VOICE)) {
            os.over = OVER_NONE;
            os.dirty = 1;
        }
    }
    const jim_module *bypassed = jim_audio_guard(); /* ADR 0008 stage 1: over budget, the newest effect bypassed */
    if (bypassed) {
        jim_str_copy(os.notice, sizeof os.notice, "over budget: ");
        jim_str_append(os.notice, sizeof os.notice, bypassed->name);
        jim_str_append(os.notice, sizeof os.notice, " off");
        os.notice_until = now_ms + 4000u;
        os.dirty |= !os.asleep;
    }
    if (os.octave_until && (int32_t)(now_ms - os.octave_until) >= 0) {
        os.octave_until = 0; /* the octave's moment is over: redraw without it */
        os.dirty |= !os.asleep;
    }
    if (os.notice_until && (int32_t)(now_ms - os.notice_until) >= 0) {
        os.notice_until = 0; /* the notice gone: redraw without it */
        os.dirty |= !os.asleep;
    }
    if (os.awaiting && jim_audio_reached(os.await_mark)) { /* E90: the module has its events now */
        os.awaiting = 0;
        os.dirty |= !os.asleep;
    }
    if (os.animated && !os.asleep && !os.standby) {
        os.dirty = 1; /* E104: icons on screen move (a turn's arrows go round, a click bursts): a frame every FRAME_MS */
    }
    { /* a module whose screen moves by itself (a rolling tape): a frame every FRAME_MS while it is shown */
        const jim_module *module = mode_module(os.mode);
        if (module && module->animating && module->draw && !os.asleep && !os.standby && !os.settings &&
            !os.finder && !os.crash_lines && module->animating(mode_state(os.mode))) {
            os.dirty = 1;
        }
    }
    if ((os.dirty || os.partly) && now_ms - os.last_present < (os.frame_ms ? os.frame_ms : FRAME_MS)) {
        return; /* the frame clock: drawn at the next frame */
    }
    if (os.dirty) {
        const jim_module *module = mode_module(os.mode); /* ABI 3: its main-loop work, once before each frame */
        if (module && module->idle && module->draw && !os.asleep && !os.standby && !os.settings && !os.finder &&
            !os.crash_lines && !os.help) { /* E104: nor under help, where its screen isn't drawn */
            void *state = jim_audio_slot_state_idle(mode_unit(os.mode), mode_place(os.mode));
            if (state) {
                module->idle(state);
            }
        }
        present();
        os.last_present = now_ms;
    } else if (os.partly) {
        paced(jim_hal_present_area(os.changed));
        os.frames++;
        os.partly = 0;
        os.last_present = now_ms;
    }
}

void jim_os_power(int on, uint32_t now_ms)
{
    if (on == !os.standby) {
        return;
    }
    os.standby = !on;
    if (os.standby) {
        for (int k = 0; k < 24; k++) {
            play((jim_key)(JIM_KEY_NOTE_0 + k), 0); /* every held note released */
        }
        for (unsigned n = 0; n < 128u; n++) {
            midi_note_off((uint8_t)n); /* M7: and MIDI's */
        }
        os.help = 0;
        os.shift = 0;
        os.asleep = 0;
        jim_hal_log(JIM_LOG_INFO, "os", os.low_since ? "battery low: standby" : "power switch off: standby");
    } else {
        jim_hal_log(JIM_LOG_INFO, "os", "power switch on");
    }
    os.last_input = now_ms;
    os.dirty = 1;
}

void jim_os_crash(const char *const *lines, int count)
{
    count = clamp(count, 0, JIM_OS_CRASH_LINES);
    for (int i = 0; i < count; i++) {
        jim_str_copy(os.crash[i], JIM_UI_VALUE_MAX, lines[i]);
    }
    os.crash_lines = count;
    os.help = 0;
    os.dirty = 1;
}

int jim_os_standby(void)
{
    return os.standby;
}

int jim_os_pending(void)
{
    return os.dirty || os.partly || os.awaiting; /* E90: or a module has events still to handle */
}

uint32_t jim_os_frames(void)
{
    return os.frames;
}

int jim_os_take_sample(uint32_t index)
{
    const jim_unit u = keyboard_channel();
    const jim_module *m = jim_os_slot_module(u, 0);
    const uint8_t *shown = jim_audio_values(u, 0);
    char name[JIM_STORE_NAME_MAX + 1u];
    if (!m || !m->bulk_used || !shown || jim_samples_name(index, name, sizeof name) != 0) {
        return -1;
    }
    int16_t values[JIM_PARAM_COUNT]; /* it keeps its controls */
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        values[p] = (int16_t)(shown[p] * Q15_MAX / VALUE_MAX);
    }
    if (jim_os_set_source(u, m, values, 0, 0, 0, name) != 0) {
        return -1;
    }
    jim_str_copy(os.notice, sizeof os.notice, name);
    os.notice_until = os.now_ms + 3000u;
    os.dirty = 1;
    return 0;
}

void jim_os_voice_bank(jim_unit channel, int16_t out[JIM_PARAM_COUNT])
{
    const int i = channel == JIM_UNIT_DRUM;
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        out[p] = jim_audio_value_q15(jim_voice_bank.choices[p], os.voice[i][p]);
    }
}

void jim_os_set_voice_bank(jim_unit channel, const int16_t in[JIM_PARAM_COUNT])
{
    if (channel != JIM_UNIT_SYNTH && channel != JIM_UNIT_DRUM) {
        return;
    }
    const int i = channel == JIM_UNIT_DRUM;
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        const int v = in[p] < 0 ? 0 : in[p];
        os.voice[i][p] = (uint8_t)((v * VALUE_MAX + Q15_MAX / 2) / Q15_MAX);
    }
    os.voice_sent[i] = 0; /* the next tick sends the whole bank to the channel's source */
    os.dirty = 1;
}
