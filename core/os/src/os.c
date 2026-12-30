/*
 * The JimOS shell (developer-experience.md): the mode keys choose a mode and show its module (the synth, the drum,
 * the tape, the master's effects), the four encoders turn its parameters, holding help shows what the controls do;
 * the effects lists, settings, the screensaver, the crash and battery pages. Drawn only with the UI kit.
 */
#include "jim/hal.h"
#include "jim/os.h"
#include "jim/ui.h"
#include "jim/ui_work.h"
#include "jim/path.h"
#include "album.h"
#include "albumname.h" /* E360 */
#include "audio.h"
#include "sdram.h"
#include "browser.h"
#include "history.h" /* issue #127: the undo */
#include "live.h"
#include "log.h"
#include "mpe.h"
#include "services.h"
#include "modules.h"
#include "signal.h"
#include "song.h"
#include "state.h"
#include "jim/store.h"
#include "jim/dsp/drum_env.h"
#include "jim/dsp/voice.h"
#include "splash.h"
#include "storage_page.h"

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
static void follow_input(void);
static jim_input_state input_now(void);
static void input_signals(void);
static int shown_load(int load);
static void switch_mode(int mode);
#define SAVER_MS 40u    /* a step: 25 a second */
/* The frame clock (M3.13, E78): at most one present every FRAME_MS; changes in between wait for it and are drawn
 * together, so a fast encoder turn costs one redraw a frame, not one an event. */
#define FRAME_MS 33u
/* E89: frames slow down when drawing gets expensive: the next frame is due once the last one's drawing time has
 * passed again, so drawing never takes more than half of the main loop's time... E170 (the owner: the screen is the
 * priority after audio): all of it. Audio's interrupt preempts drawing, so under a heavy audio load the screen gets
 * choppier first; storage and the rest run between frames. Never slower than FRAME_MS_MAX. */
#define FRAME_SHARE 1u
#define FRAME_MS_MAX 100u
static const char saver_logo[] = "JimOS"; /* what the record says it shows: the logo (jim_ui_logo) */

#define SETTINGS 5 /* rows on the settings page */
/* A number key held saves its sound as a preset (the guide v2.2, 5.8; the owner, 2026-12-20: the octave's pop-up,
 * "saving preset", counting 3 2 1): the pop-up from SOUND_HOLD_MS (a tap shows nothing), a number a SOUND_COUNT_MS. */
#define SOUND_HOLD_MS 500u
#define SOUND_COUNT_MS 1000u
#define SOUND_COUNT 3u
#define ROW_USB_OUT 2 /* what a computer hears over USB audio: the master or a module that sends (issue #124) */
#define ROW_STORAGE 3 /* the storage page: an orange click on it opens it (the owner, 2026-12-04) */
#define ROW_UTILITIES 4 /* the utilities (the owner, 2026-12-07): an orange click opens their list */
#define UTILITY_STATE_MAX 4096u /* the open utility's state, at most (MAIN_LOOP_DATA: SDRAM on the unit) */
#define STORAGE_POLL_MS 250u /* the storage page asks the platform again (the unit's area mounting at start) */

/* The stacks (the owner, 2026-12-03: "mods should work exactly like effects"): T3's effects and T4's modulators,
 * each a page (the one shown, or an empty state), a list (shift + the T key) with "add new" and what can be added
 * beside it, and the delete pop-up. */
enum { STACK_EFFECTS, STACK_MODS, STACKS };

static struct {
    int width, height;
    int mode;
    uint8_t enc_held;                /* the encoders held down (bit per encoder): a turn then is a fine one */
    uint16_t scene[JIM_OS_SCENES];   /* E358: the mute scenes, a mask of tape tracks each (0: none chosen) */
    uint8_t scene_held;              /* the scene whose T key is held with shift (1-4), or 0 */
    uint8_t scene_edited;            /* a number key pressed while held */
    uint32_t scene_at;               /* ms: when its T key went down */
    uint8_t sound_held;              /* 1 + the number key held to save its sound (the guide, 5.8), or 0 */
    uint8_t sound_counting;          /* the countdown's number on the pop-up now (SOUND_COUNT..1), or 0: none shown */
    uint32_t sound_held_at;          /* ms: when it went down */
    int page[MODE_COUNT];           /* PAGE_SOURCE (T1), PAGE_EFFECTS (T3) or PAGE_MODS (T4) (ADR 0008) */
    int view;                       /* E100: VIEW_PAGE, or the page's list, the ones to add, the delete pop-up */
    uint8_t shown[STACKS][JIM_UNITS]; /* the effect T3 shows, the modulator T4 shows: the last one shown (0..) */
    unsigned row;                   /* the list's highlighted row: 0..count-1, count "add new" */
    unsigned browse;                /* the highlighted row of the ones to add (the right column) */
    int help;   /* the help key is held */
    int help_scroll; /* E104: the first line of help shown (orange scrolls a help that doesn't fit) */
    int animated;    /* E104: the last frame drew icons, which move: keep drawing frames */
    int bolt;        /* E483: 1 + the step the bar's bolt was drawn at while it charges, or 0: none on screen */
    int moving;      /* the page's module said `animating` at the last look: one more frame when it stops (jim_os_tick) */
    char notice[JIM_UI_VALUE_MAX]; /* a word in the bottom bar for a few seconds (the guard: "over budget: eq off") */
    uint8_t loading; /* E139: 1 + the unit whose new source's sample is being read (0: none) */
    uint8_t seen_monitor; /* the state's input.monitor as last followed (follow_input) */
    uint8_t input_choice; /* E212: 1 + the inputs list's row chosen from the library's page over a sampler: its page or
                           * the sampler's own, once the state shows the new input's route (follow_input) */
    uint32_t notice_until;         /* ms */
    int shift;  /* the shift key is held */
    int rec_held; /* the rec key is held: a keyboard key starts the tape recording (the owner, 2026-12-04) */
    const jim_module *utility; /* the utility open (in settings: its page), or null */
    int utilities;             /* the utilities list is open (in settings) */
    int utility_row;           /* its highlighted row */
    int settings;        /* the settings page is open (shift + help; the owner, 2026-12-01) */
    int setting;         /* the selected row */
    int timeout;         /* index into timeouts_ms */
    int force_simple;    /* synths get the standard screen even if they draw their own */
    /* issue #124: what a computer hears over USB audio: the module at usb_out_place of usb_out_unit (null: the master) */
    const jim_module *usb_out_module;
    jim_unit usb_out_unit;
    unsigned usb_out_place;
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
    uint8_t list_row;          /* the slot lists' highlighted row (multitracks, inputs, recorders) */
    uint8_t setting_col;       /* the settings page on a module's row: 0 the left column, 1 its settings */
    uint8_t setting_row2;      /* the module's setting highlighted */
    uint8_t list_from;         /* the page a slot list opened over (OVER_*): where a blue click goes back to */
    uint8_t popup;             /* the pop-up (flash) shows until popup_until */
    /* E283: a channel's expression asked for whole (a sound loaded): the row, whether it still waits to be posted
     * (bit `channel`: the actions' queue was full), and whether the state doesn't show it yet (posted; the serial it
     * had then): until it does, what was asked is what the channel's expression is (jim_os_voice_bank). */
    q15 style_asked[2][JIM_EXPRESSION_MAX];
    jim_play_shapes shapes_asked; /* E292: the synth channel's curve and tuning asked with its row */
    uint8_t style_pending, style_waiting;
    uint32_t style_serial[2];
    const jim_module *shift_told; /* the module last told of shift (JIM_MKEY_SHIFT), and what it was told */
    uint8_t shift_told_down;
    const jim_module *module_shown; /* the module whose page was last marked to draw (jim_os_tick) */
    uint32_t style_shown[2]; /* the state's serial when the expression's page was last marked to draw */
    int bend;                          /* shift + left or right held: -1, +1; 0 none */
    /* The pop-up shown big in the middle until popup_until (the OP-1's octave; jim_ui_big): what `flash` put there. */
    uint32_t popup_until;              /* ms */
    const jim_module *shown_module;    /* the module whose page is on screen (JIM_EVENT_SHOWN), its unit and place */
    jim_unit shown_unit;
    unsigned shown_place;
    uint8_t mod_order[JIM_UNITS][JIM_MODS_MAX]; /* the modulators' places in their list's order (moved as effects) */
    struct { uint8_t unit, place; int8_t param; } target[JIM_UNITS][JIM_MODS_MAX]; /* each modulator's target (T4) */
    uint32_t last_input; /* ms */
    int asleep;
    int splash_wanted;   /* the platform shows the start screen (jim_os_splash): the unit does, the simulator if asked */
    int splash;          /* the start screen is up: until the setup is back (live.c), at least the animation */
    uint32_t splash_from, splash_drawn; /* ms: when it went up; the time its last frame showed */
    uint32_t next_step;  /* ms */
    int logo_x, logo_y;  /* the logo's top left */
    int dx, dy;          /* +1 or -1 a step */
    int colour;          /* which encoder's colour */
    char crash[JIM_OS_CRASH_LINES][JIM_UI_VALUE_MAX]; /* the crash page's lines (E69) */
    int crash_lines;     /* 0: no crash page */
    int crash_stopped;   /* the page is a module stopped now (ADR 0019), not the last run's crash */
    int standby;         /* the power switch is off (E74), or the battery ran low (E83) */
    uint32_t low_since;  /* E83: when the battery-low page went up; 0: not shown */
    int dirty;           /* the whole scene changed */
    uint32_t frames;
    uint32_t last_present; /* ms */
    uint32_t now_ms;       /* the time jim_os_tick was last given */
    uint32_t frame_ms;     /* E89: the frame clock's period now */
    int awaiting;          /* E90: an event for a module is queued: redraw once the audio path has handled it */
    uint32_t await_mark;
    int load;              /* the audio's load as the bottom bar's meter shows it (per mille; -1 none), a second's */
    uint32_t next_battery; /* ms */
    uint32_t next_setting, settings_seen; /* issue #78: when to look at the module row's settings again; what they were */
    uint32_t signals_seen; /* ADR 0017: the signals' revision as last drawn */
} os;

/* The pop-up's words (flash): main loop only, so in SDRAM on the unit (sdram.h). */
static struct {
    char label[28], value[16], record[16]; /* record: the name it is recorded by (the label, or one without spaces) */
} popup_text MAIN_LOOP_DATA;

static struct {
    int open;             /* the page is open, over settings (an orange click on its row) */
    jim_storage_use use;   /* JimOS's files by kind, walked when the page opens and when the storage is ready */
    jim_storage_view view; /* what the page shows */
    jim_storage_view fresh; /* the platform's numbers now, compared with what's shown */
    int row;               /* the list's selected row */
    uint32_t next;         /* ms: when to ask the platform again */
    char line[JIM_UI_VALUE_MAX]; /* a line of its help */
} storage MAIN_LOOP_DATA;

static struct {
    int on;             /* the disk page is up: every key is its (issue #53) */
    int asked;          /* a mode key before the computer ejected: again leaves anyway */
    jim_disk_info info; /* the platform's, as shown */
    uint32_t next;      /* ms: when to ask the platform again */
    char note[JIM_UI_VALUE_MAX]; /* "stop the album first", shown on the storage page */
} disk MAIN_LOOP_DATA;

enum { PAGE_SOURCE, PAGE_EFFECTS, PAGE_MODS };
/* PAGE_EFFECTS + a stack */
enum { VIEW_PAGE, VIEW_LIST, VIEW_ADD, VIEW_CONFIRM };
/* ADR 0009: pages over a mode's: T2's expression (E283); the sequencer key's note effect, and shift + it the list of them; the
 * tempo key's clock; the mic key's input module (the library); the COM key's recorder (album). The slot lists (the
 * owner, 2026-12-04: one list for each kind of module a key holds): shift + tape the multitracks, shift + mic the
 * inputs, shift + COM the recorders, shift + tempo the clocks (E336). A mode key leaves. In mixer mode (E300, the owner, 2026-12-09; E332: the type
 * `master`): T2 the master (the master's place 0: empty until one is chosen), shift + T1 the mixers, shift + T2 the
 * master modules and "none": shift + a T key is the list of modules for that key's place, everywhere (E280). */
enum { OVER_NONE, OVER_STYLE, OVER_NOTE, OVER_NOTE_LIST, OVER_TEMPO, OVER_INPUT, OVER_ALBUM, OVER_MASTER, OVER_TAPE_LIST,
       OVER_INPUT_LIST, OVER_RECORDER_LIST, OVER_MIXER_LIST, OVER_MASTER_LIST, OVER_STYLE_LIST, OVER_ENGINE_LIST,
       OVER_CLOCK_LIST, OVER_SEND1_LIST, OVER_SEND2_LIST, OVER_SEND1, OVER_SEND2 };
static const char *const over_names[] = { "", "expression", "sequencer", "sequencers", "tempo", "input", "album",
                                          "master", "multitracks", "inputs", "recorders", "mixers",
                                          "masters", "expressions", "engines", "clocks", "fx send 1", "fx send 2",
                                          "fx send 1", "fx send 2" };
#define IS_SLOT_LIST(o) ((o) >= OVER_TAPE_LIST && (o) <= OVER_SEND2_LIST)
/* E357: the master's send effects' pages (the mixer key's T3 list, its "fx send" rows): k 0 or 1, else -1 */
#define SEND_PAGE(o) ((o) == OVER_SEND1 ? 0 : (o) == OVER_SEND2 ? 1 : -1)

/* E483: what the bottom bar's bolt shows (jim_ui_bar's `power`). */
static int plugged_in(void)
{
    return jim_signal_get(JIM_SIGNAL_CHARGING) == 1 || (jim_signal_get(JIM_SIGNAL_POWER) & 2) != 0;
}

/* What the bolt, the LEDs and a page call charging. At 100 % with the cable known to be in it is full: the charger goes
 * on topping up, by its timer, for up to hours after that (E483; the owner, 2026-12-29). */
static int charging_shown(void)
{
    const int charging = jim_hal_battery_charging();
    return charging == 1 && jim_hal_battery_percent() >= 100 && jim_hal_usb_power() > 0 ? 0 : charging;
}

static int bar_power(void)
{
    return jim_signal_get(JIM_SIGNAL_CHARGING) == 1 ? JIM_UI_POWER_CHARGING : plugged_in() ? JIM_UI_POWER_PLUGGED : 0;
}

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
    static const uint8_t over_units[] = { 0, 0, 0, 0, JIM_UNIT_CLOCK, JIM_UNIT_INPUT, JIM_UNIT_RECORDER,
                                          JIM_UNIT_MASTER };
    if (mode == os.mode && os.over >= OVER_TEMPO && os.over <= OVER_MASTER) {
        return (jim_unit)over_units[os.over];
    }
    if (mode == os.mode && SEND_PAGE(os.over) >= 0) {
        return JIM_UNIT_MASTER; /* E357: a send effect's page */
    }
    if (mode == MODE_MASTER && os.view == VIEW_PAGE && os.page[mode] == PAGE_SOURCE &&
        jim_os_slot_module(JIM_UNIT_MIXER, 0)) {
        return JIM_UNIT_MIXER;
    }
    return mode_channel(mode);
}


/* A mode with stacks (ADR 0008, E100): synth, drum, and the master (the mixer key). */
static int has_effects(int mode)
{
    return !os.over && (mode == MODE_SYNTH || mode == MODE_DRUM || mode == MODE_MASTER);
}

/* The stack the mode's page is on (its page, its list), or -1: T3's effects, T4's modulators. The master's T1 is the
 * mixer, or "no mixer installed" (the owner, 2026-12-09: a page for every key that opens a module). */
static int page_stack(int mode)
{
    if (!has_effects(mode)) {
        return -1;
    }
    return os.page[mode] >= PAGE_EFFECTS ? os.page[mode] - PAGE_EFFECTS : -1;
}

/* The stack whose page (an effect's, a modulator's, or the empty state) the mode shows, or -1. */
static int on_stack(int mode)
{
    return os.view == VIEW_PAGE ? page_stack(mode) : -1;
}

/* How many a unit's stack holds. */
static unsigned stack_count(int s, jim_unit unit)
{
    if (s == STACK_EFFECTS) {
        return jim_os_chain_length(unit);
    }
    unsigned n = 0;
    for (unsigned k = 0; k < JIM_MODS_MAX; k++) {
        n += jim_os_slot_module(unit, JIM_MOD_PLACE + k) != 0;
    }
    return n;
}

/* E357: the rows a stack's list has after "add new": the master's effects list ends with its two sends. */
static unsigned send_rows(int s, jim_unit unit)
{
    return s == STACK_EFFECTS && unit == JIM_UNIT_MASTER ? JIM_SENDS : 0u;
}

/* The place of the stack's `i`th (0..count-1): an effect's in its chain; a modulator's, in the list's order. */
static unsigned stack_place(int s, jim_unit unit, unsigned i)
{
    if (s == STACK_EFFECTS) {
        return 1u + i;
    }
    for (unsigned o = 0; o < JIM_MODS_MAX; o++) {
        const unsigned place = JIM_MOD_PLACE + os.mod_order[unit][o];
        if (jim_os_slot_module(unit, place) && i-- == 0u) {
            return place;
        }
    }
    return JIM_MOD_PLACE;
}

/* The one the stack's page shows: the last shown, or the first; 0 when the stack is empty. */
static unsigned stack_shown(int s, jim_unit unit)
{
    const unsigned n = stack_count(s, unit);
    return n && os.shown[s][unit] >= n ? n - 1u : os.shown[s][unit];
}

/* The place the mode shows: 0 (its source, or the tape), the note effect, or the effect or modulator shown. */
static unsigned mode_place(int mode)
{
    if (mode == os.mode && os.over == OVER_NOTE) {
        return JIM_NOTE_PLACE;
    }
    if (mode == os.mode && os.over == OVER_STYLE) {
        return JIM_STYLE_PLACE;
    }
    if (mode == os.mode && SEND_PAGE(os.over) >= 0) {
        return JIM_SEND_PLACE + (unsigned)SEND_PAGE(os.over);
    }
    const int s = on_stack(mode);
    return s >= 0 && stack_count(s, mode_unit(mode)) ? stack_place(s, mode_unit(mode), stack_shown(s, mode_unit(mode)))
                                                     : 0u;
}

/* E283: whether a channel's instrument plays by the channel's expression: its manifest declares the capability
 * "expression" (so the core gave it the service). */
static int uses_style(jim_unit u)
{
    const jim_module *src = jim_os_slot_module(u, 0);
    return src && (jim_os_module_capabilities(src) & JIM_MODFILE_CAP_EXPRESSION) != 0;
}

/* The module on screen: none on the list views, nor on a stack's page when it is empty. */
static const jim_module *mode_module(int mode)
{
    if (mode == os.mode && (os.over == OVER_NOTE_LIST || IS_SLOT_LIST(os.over) ||
                            (os.over == OVER_NOTE && !jim_os_note_is_on(mode_channel(mode))) ||
                            (os.over == OVER_STYLE && !uses_style(mode_channel(mode))))) {
        return 0; /* the core's own pages (the sequencer off, an instrument without an expression: empty states) */
    }
    if (has_effects(mode) && os.view != VIEW_PAGE) {
        return 0;
    }
    if (on_stack(mode) >= 0 && !stack_count(on_stack(mode), mode_unit(mode))) {
        return 0;
    }
    if (mode_unit(mode) == JIM_UNIT_MASTER && mode_place(mode) == 0u && !(mode == os.mode && os.over == OVER_MASTER)) {
        return 0; /* the mixer key's T1 with no mixer: not the master module, which is T2's (E300) */
    }
    return jim_os_slot_module(mode_unit(mode), mode_place(mode));
}

/* The page target: the module whose page is on screen and what the page code needs of it. Every module's page is
 * drawn, turned, clicked, keyed and helped through this, whatever its kind; page_now() fills it (main loop only).
 *
 * A utility's page is one (the owner, 2026-12-12). What differs is that a utility has no place in the graph
 * (ADR 0015): it lives while its page is open, over everything else. So, and nothing more (`loose`): its state is
 * made when it opens and freed when it closes (open_utility), its callbacks are called here in the main loop, blue's
 * click goes back to the list it opened from, and its own draw() has every row of the screen, the bar's too. */
static struct page {
    const jim_module *module; /* null: no module's page here (an empty place, a list, settings) */
    const void *state;
    uint16_t *values;         /* the values the host keeps for its parameters (null with no module) */
    const char *where;        /* the bar's first word and help's: the mode, the page over it, "utilities" */
    jim_unit unit;            /* its place in the graph: its events go there through the audio path's queue */
    unsigned place;
    int8_t stack;             /* the stack its page is on (STACK_EFFECTS, STACK_MODS), or -1 */
    uint8_t t_keys;           /* the shell's T keys are in its help (a mode with stacks) */
    uint8_t loose;            /* not in the graph (above) */
} pg;

/* The open utility's state and values: one at a time, fresh each time it opens. A privileged utility's state (and any
 * on a platform that isolates nothing) is the shell's, `utility_own` (SDRAM on the unit); an isolated one's is its
 * own memory, taken when its page opens and given back when it closes (E288, ADR 0019: it may write nothing else). */
static _Alignas(32) uint8_t utility_own[UTILITY_STATE_MAX] MAIN_LOOP_DATA;
/* The rows of the core's lists of installed modules (a kind's, with "none" before them where a list has it), and the
 * names of a second column: every module installed has its row, and the list scrolls. Drawing only: SDRAM on the
 * unit, not the stack. */
#define LIST_ROWS (JIM_AUDIO_LISTED + 2u)
static jim_ui_row list_rows[LIST_ROWS] MAIN_LOOP_DATA;
static const char *list_names[JIM_AUDIO_LISTED] MAIN_LOOP_DATA;
/* The lists' rows an orange click acts on (uses it, adds it: the owner, 2026-12-20, every action shows its click) */
static uint8_t list_clicks[LIST_ROWS > JIM_AUDIO_LISTED ? LIST_ROWS : JIM_AUDIO_LISTED] MAIN_LOOP_DATA;
static void *utility_state MAIN_LOOP_DATA;
static uint16_t utility_values[JIM_PARAM_COUNT] MAIN_LOOP_DATA;

static void page_now(void)
{
    if (os.utility) { /* no unit: no sound of its own, no stack, no list */
        pg = (struct page){ os.utility, utility_state, utility_values, "utilities", (jim_unit)JIM_UNITS, 0, -1, 0, 1 };
        return;
    }
    const jim_unit unit = mode_unit(os.mode);
    const unsigned place = mode_place(os.mode);
    const jim_module *m = os.settings ? 0 : mode_module(os.mode);
    pg = (struct page){ m, jim_audio_slot_state(unit, place), m ? jim_audio_values(unit, place) : 0,
                        os.over && os.over != OVER_STYLE ? over_names[os.over] : mode_names[os.mode], unit, place,
                        (int8_t)on_stack(os.mode), (uint8_t)has_effects(os.mode), 0 };
}

/* An event for the page's module: to its place in the graph, or called here. */
static void page_send(const jim_event *ev)
{
    if (pg.loose) {
        jim_ui_set_time(os.now_ms); /* its motion goes by the frame's time (jim_ui_time) */
        jim_module_call_event(pg.module, utility_state, ev);
    } else {
        to_module(pg.unit, pg.place, ev);
    }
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
/* The controls of the page a module shows now (its controls()), or its descriptor's. */
static jim_controls controls_of(const jim_module *m, const void *state)
{
    const jim_controls *c = m && m->controls && state ? jim_module_call_controls(m, state) : 0;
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
    if (mkey == JIM_MKEY_MODE) { /* the mode key; on the tempo page the tempo key (E336) */
        return os.over == OVER_TEMPO ? JIM_UI_KEY_TEMPO : (jim_ui_key)(JIM_UI_KEY_SYNTH + os.mode);
    }
    return mkey < JIM_MKEY_COUNT ? (jim_ui_key)keys[mkey] : JIM_UI_KEY_NONE;
}

/* A module's help (the conventions, issue #30): from what it declares, the encoders left to right, each
 * one's turn (its shift parameter on the same line) then its click (its shift tap alongside); then its keys,
 * then its `help` lines, notes on anything else. At most `max` lines. */
static int module_hints(const jim_controls *m, jim_ui_hint *h, int max)
{
    int n = 0;
    for (unsigned e = 0; m->params && e < JIM_ENCODERS && n < max; e++) {
        const char *turn = m->params[e].name, *shift_turn = m->params[JIM_PARAM_SHIFT + e].name;
        if ((turn || shift_turn) && n < max) {
            h[n++] = jim_ui_enc_hint((jim_encoder)e, 0, turn, shift_turn);
        }
        /* white's click on an effect's or a modulator's page: on, off (the shell's; the owner, 2026-12-03) */
        /* and blue's on a page opened from a list: back to it */
        const char *tap = e == 2 && pg.stack >= 0 ? "on, off" : e == 0 && pg.loose ? "back" : m->taps ? m->taps[e] : 0;
        const char *shift_tap = m->taps ? m->taps[JIM_PARAM_SHIFT + e] : 0;
        if ((tap || shift_tap) && n < max) {
            h[n++] = jim_ui_enc_hint((jim_encoder)e, 1, tap, shift_tap);
        }
    }
    int tape_key = 0;
    /* shift + the tape key is the shell's (the multitracks), whatever the tape module says of it; on the tempo page,
     * shift + the tempo key (the clocks, E336) */
    const char *shell_list = pg.unit == JIM_UNIT_TAPE && !pg.place ? "multitracks"
                             : pg.unit == JIM_UNIT_CLOCK           ? "clocks"
                                                                   : 0;
    for (const jim_key_help *k = m->key_help; k && (k->text || k->shifted) && n < max; k++) {
        const int shell_shift = shell_list && k->key == JIM_MKEY_MODE;
        tape_key |= shell_shift;
        h[n++] = jim_ui_key_hint(ui_key(k->key), k->text, shell_shift ? shell_list : k->shifted);
    }
    if (shell_list && !tape_key && n < max) {
        h[n++] = jim_ui_key_hint(pg.unit == JIM_UNIT_CLOCK ? JIM_UI_KEY_TEMPO : JIM_UI_KEY_TAPE, 0, shell_list);
    }
    for (unsigned i = 0; m->help && i < JIM_HELP_LINES && n < max; i++) {
        if (m->help[i]) {
            h[n++] = jim_ui_note_hint(m->help[i]);
        }
    }
    return n;
}

/* The shell's own T keys in a mode with effects (ADR 0008, E100): 1 the sound, 3 the effects, shift + 3 the list. */
static int shell_t_hints(jim_ui_hint *h, int n, int max)
{
    if (os.mode != MODE_MASTER && n < max) {
        const int engines = os.mode == MODE_SYNTH || os.mode == MODE_DRUM; /* E335: shift + T1, the engines */
        h[n++] = jim_ui_key_hint(JIM_UI_KEY_T1, "sound", engines ? "list" : 0);
        if (n < max && uses_style(mode_channel(os.mode))) { /* E283: the expression's page, shift: which */
            const jim_module *style = jim_os_slot_module(mode_channel(os.mode), JIM_STYLE_PLACE);
            h[n++] = jim_ui_key_hint(JIM_UI_KEY_T2, style ? style->name : "expression", "list");
        }
    } else if (n < max) { /* E280: each key its place's module, shift + it the list of those it can hold */
        const jim_module *second = jim_os_slot_module(JIM_UNIT_MASTER, 0);
        h[n++] = jim_ui_key_hint(JIM_UI_KEY_T1, "mixer", "list");
        if (n < max) { /* E300: the master module's page */
            h[n++] = jim_ui_key_hint(JIM_UI_KEY_T2, second ? second->name : "master", "list");
        }
    }
    if (n < max) {
        h[n++] = jim_ui_key_hint(JIM_UI_KEY_T3, "effects", "list");
    }
    if (n < max) {
        h[n++] = jim_ui_key_hint(JIM_UI_KEY_T4, "mods", "list");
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

/* A value turned `delta` detents: a choice one choice a detent (ADR 0009), else a hundredth of VALUE_MAX a detent,
 * a thousandth when `fine` (the encoder held down while it turns). */
static int step(int v, int delta, const char *const *choices, int fine)
{
    int n = 0;
    while (choices && choices[n]) {
        n++;
    }
    if (n < 2) {
        return clamp(v + delta * (fine ? 1 : JIM_OS_VALUE_STEP), 0, VALUE_MAX);
    }
    const int i = clamp((v * (n - 1) + VALUE_MAX / 2) / VALUE_MAX + delta, 0, n - 1);
    return (i * VALUE_MAX + (n - 1) / 2) / (n - 1);
}

/* The owner (2026-12-09): an encoder with no click of its own, held down while it turns, turns finely (a tenth of
 * a step). Not in the help: the player finds it. A click a module declares (its tap) or the stack's white click
 * (on, off) keeps the encoder's turns whole. */
static int fine_turn(const jim_controls *k, int p)
{
    const int e = p % (int)JIM_PARAM_SHIFT;
    if (!((os.enc_held >> e) & 1) || (k->taps && k->taps[p]) || (e == 2 && pg.stack >= 0)) {
        return 0;
    }
    return 1;
}

/* Whether parameter p's shown value has its tenth: its encoder held (the fine turn), the value between steps. */
static int fine_shown(int p)
{
    const int e = p % (int)JIM_PARAM_SHIFT;
    return ((os.enc_held >> e) & 1) && pg.values[p] % JIM_OS_VALUE_STEP != 0;
}

/* A value as shown: 0..100, and its tenth when `tenth` ("30.5"). */
static void value_text(char *text, int v, int tenth)
{
    if (!tenth) {
        jim_decimal(text, (v + JIM_OS_VALUE_STEP / 2) / JIM_OS_VALUE_STEP);
        return;
    }
    const int n = jim_decimal(text, v / JIM_OS_VALUE_STEP);
    text[n] = '.';
    jim_decimal(text + n + 1, v % JIM_OS_VALUE_STEP);
}

/* A parameter's value as the host keeps it, to the page's module. */
static void page_param(int p)
{
    const jim_event ev = { 0, JIM_EVENT_PARAM, 0, 0, (uint8_t)p,
                           jim_audio_value_q15(pg.module->choices[p], pg.values[p]) };
    page_send(&ev);
}

/* An encoder turned on a module's page (shift held: its shift layer's). One rule for every kind of module: a
 * parameter the page names has a value, which the host keeps and sends (JIM_EVENT_PARAM); one it names and marks
 * endless gets the detents (JIM_EVENT_TURN) and no value (tape.md); an encoder it doesn't name does nothing. */
static void page_turn(const jim_input *event)
{
    const jim_controls k = controls_of(pg.module, pg.state);
    const int p = layer(&k) + event->id;
    if (!pg.module || !k.params[p].name) {
        return; /* nothing installed here, or the module doesn't use this control */
    }
    if (k.endless & (1u << p)) {
        const jim_event ev = { 0, JIM_EVENT_TURN, 0, 0, (uint8_t)p, (q15)event->delta };
        page_send(&ev);
        return;
    }
    const uint16_t before = pg.values[p];
    pg.values[p] = (uint16_t)step(pg.values[p], event->delta, pg.module->choices[p], fine_turn(&k, p));
    page_param(p); /* both layers, the module ABI */
    if (!pg.loose && pg.values[p] != before) { /* issue #127: a step the undo can take back (a utility's isn't) */
        jim_history_param(pg.module, pg.unit, pg.place, (unsigned)p, before, pg.values[p], os.last_input,
                          pg.module->name, k.params[p].name);
    }
    os.dirty = 1;
}

/* An encoder pressed on a module's page: its tap (4-7 with shift), if it declares one (the module ABI). */
static void page_tap(int e)
{
    const jim_controls k = controls_of(pg.module, pg.state);
    const int t = (os.shift ? (int)JIM_PARAM_SHIFT : 0) + e;
    if (pg.module && k.taps && k.taps[t]) {
        const jim_event ev = { 0, JIM_EVENT_TAP, 0, 0, (uint8_t)t, 0 };
        char line[JIM_UI_VALUE_MAX];
        page_send(&ev);
        jim_str_copy(line, sizeof line, "tap ");
        jim_str_append(line, sizeof line, k.taps[t]);
        jim_hal_log(JIM_LOG_DEBUG, "input", line);
    }
}

/* A key the page's module asked for (its `keys`; tape.md T1): it gets it, down and up, with the shift state. 1 if
 * it was one. */
static int page_key(jim_module_key mkey, int down)
{
    if (!pg.module || mkey >= JIM_MKEY_COUNT || !(pg.module->keys & JIM_MKEY_BIT(mkey))) {
        return 0;
    }
    const jim_event ev = { 0, JIM_EVENT_KEY, (uint8_t)(os.shift ? 1 : 0), (uint8_t)(down ? 1 : 0), (uint8_t)mkey, 0 };
    page_send(&ev);
    return 1;
}

/* The channel the keyboard plays (E98): the drum's after drum mode, if one is loaded. */
static jim_unit keyboard_channel(void)
{
    return os.drums && jim_audio_module(JIM_SLOT_DRUM) ? JIM_UNIT_DRUM : JIM_UNIT_SYNTH;
}

/* The note effects the catalogue holds (the sequencer key's list). */
static unsigned note_effects(const jim_module *const **list)
{
    return jim_audio_catalogue_of(JIM_MODULE_NOTE, list);
}

/* Is a module of `kind` installed? (ADR 0018: the "none installed" pages) */
static int kind_installed(uint32_t kind)
{
    const jim_module *const *list;
    return jim_audio_catalogue_of(kind, &list) != 0u;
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

/* A modulator's target as the audio's routes have it now (they follow the chain's changes, and a sound loads them);
 * none: the place picked stays, its parameter none. */
static void sync_target(jim_unit u, unsigned k)
{
    jim_unit target;
    unsigned place;
    int param;
    if (jim_os_route_of(u, k, &target, &place, &param) == 0) {
        os.target[u][k].unit = (uint8_t)target;
        os.target[u][k].place = (uint8_t)place;
        os.target[u][k].param = (int8_t)param;
    } else {
        os.target[u][k].param = -1;
    }
}

void jim_os_mod_order(jim_unit unit, uint8_t order[JIM_MODS_MAX], int set)
{
    if ((unsigned)unit >= JIM_UNITS) {
        return;
    }
    for (unsigned o = 0; o < JIM_MODS_MAX; o++) {
        if (set) {
            os.mod_order[unit][o] = (uint8_t)(order[o] & 7u);
        } else {
            order[o] = os.mod_order[unit][o];
        }
    }
}

/* White picks the target's place, orange its parameter (the host's half of a modulator's page); the route follows. */
static void mod_target_turn(const jim_input *event)
{
    const jim_unit u = mode_channel(os.mode);
    if (!stack_count(STACK_MODS, u)) {
        return;
    }
    const unsigned k = stack_place(STACK_MODS, u, stack_shown(STACK_MODS, u)) - JIM_MOD_PLACE;
    sync_target(u, k);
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

/* What a stack's list offers to add: every effect installed, or every modulator. */
static unsigned stack_catalogue(int s, const jim_module *const **list)
{
    return jim_audio_catalogue_of(s == STACK_EFFECTS ? JIM_MODULE_EFFECT : JIM_MODULE_MODULATOR, list);
}

/* Adds `m` at the end of a unit's stack (a modulator in its first free place, last in the list). 0 or -1. */
static int stack_add(int s, jim_unit unit, const jim_module *m)
{
    if (s == STACK_EFFECTS) {
        return jim_os_insert(unit, jim_os_chain_length(unit) + 1u, m);
    }
    unsigned k = 0;
    while (k < JIM_MODS_MAX && jim_os_slot_module(unit, JIM_MOD_PLACE + k)) {
        k++;
    }
    if (k == JIM_MODS_MAX || jim_os_put(unit, JIM_MOD_PLACE + k, m) != 0) {
        return -1;
    }
    os.target[unit][k].param = -1; /* no target until white or orange picks one */
    unsigned o = 0;
    while (os.mod_order[unit][o] != k) {
        o++;
    }
    for (; o + 1u < JIM_MODS_MAX; o++) {
        os.mod_order[unit][o] = os.mod_order[unit][o + 1u];
    }
    os.mod_order[unit][JIM_MODS_MAX - 1u] = (uint8_t)k;
    return 0;
}

static int stack_remove(int s, jim_unit unit, unsigned i)
{
    return s == STACK_EFFECTS ? jim_os_remove(unit, 1u + i) : jim_os_put(unit, stack_place(s, unit, i), 0);
}

/* Moves the stack's `i`th one step earlier (-1) or later (+1): an effect in its chain, a modulator in its list. */
static int stack_move(int s, jim_unit unit, unsigned i, int delta)
{
    if (s == STACK_EFFECTS) {
        return jim_os_move(unit, 1u + i, delta);
    }
    const int j = (int)i + delta;
    if (j < 0 || j >= (int)stack_count(s, unit)) {
        return -1;
    }
    const uint8_t a = (uint8_t)(stack_place(s, unit, i) - JIM_MOD_PLACE);
    const uint8_t b = (uint8_t)(stack_place(s, unit, (unsigned)j) - JIM_MOD_PLACE);
    for (unsigned o = 0; o < JIM_MODS_MAX; o++) {
        const uint8_t k = os.mod_order[unit][o];
        os.mod_order[unit][o] = k == a ? b : k == b ? a : k;
    }
    return 0;
}

/* What the shell says of each stack. */
static const struct {
    const char *many, *add_row, *add_title, *choose, *empty, *list_hint, *none;
    uint8_t key;
} stack_names[STACKS] = {
    { "effects", "add new effect", "add effect", "choose an effect", "no effects", "effects list",
      "no effects installed", JIM_UI_KEY_T3 },
    { "modulators", "add new modulator", "add modulator", "choose a modulator", "no modulators", "mods list",
      "no modulators installed", JIM_UI_KEY_T4 },
};

/* ADR 0018: nothing of a kind installed (no synth, no mixer, no effect...): the page says so, and how to add one. The
 * same for every key that opens a module (the owner, 2026-12-09); every key on it does nothing harmful. */
static void draw_none_installed(const jim_canvas *c, const char *what)
{
    const jim_ui_hint how[] = { jim_ui_note_hint("copy .jmod files into modules/"),
                                jim_ui_note_hint("in disk mode: shift + help, storage") };
    jim_ui_empty(c, what, how, 2);
}

/* Turns on the core's own list over a mode: the sequencers (orange). */
static void over_turn(const jim_input *event)
{
    if (event->id == JIM_ENCODER_4) {
        const jim_module *const *list;
        const unsigned n = note_effects(&list);
        os.note_row = (unsigned)jim_ui_scroll((int)os.note_row, event->delta, (int)n);
    }
    os.dirty = 1;
}

static void over_help(const jim_canvas *c, const char *what, const jim_ui_hint *hints, int n)
{
    static char title[JIM_UI_VALUE_MAX] MAIN_LOOP_DATA; /* drawing only: SDRAM on the unit */
    jim_str_copy(title, sizeof title, mode_names[os.mode]);
    jim_str_append(title, sizeof title, " / ");
    jim_str_append(title, sizeof title, what);
    jim_ui_hints(c, title, hints, n, os.help_scroll);
}

/* T2 in synth and drum mode with no page to show (E283): the instrument doesn't use an expression (it didn't declare
 * the capability), or no expression module is installed: the notes play with the settings the sound has. */
static void __attribute__((noinline)) draw_no_style(const jim_canvas *c)
{
    const jim_unit u = mode_channel(os.mode);
    const jim_module *src = jim_os_slot_module(u, 0);
    jim_ui_bar(c, mode_names[os.mode], "expression", (int)jim_signal_get(JIM_SIGNAL_BATTERY),
               bar_power(), 0, 0);
    if (!uses_style(u)) {
        static char line[JIM_UI_VALUE_MAX] MAIN_LOOP_DATA; /* drawing only: SDRAM on the unit */
        jim_str_copy(line, sizeof line, src ? src->name : "this instrument");
        jim_str_append(line, sizeof line, " plays its own way");
        const jim_ui_hint why[] = { jim_ui_note_hint(line) };
        jim_ui_empty(c, "no expression", why, 1);
    } else {
        const jim_ui_hint how[] = { jim_ui_note_hint("notes play with the sound's settings"),
                                    jim_ui_note_hint("copy .jmod files into modules/") };
        jim_ui_empty(c, "no expression installed", how, 2);
    }
    if (os.help) {
        jim_ui_hint hints[4];
        over_help(c, "expression", hints, shell_t_hints(hints, 0, 4));
    }
}

/* T2 in mixer mode with master modules installed and none chosen (E300), or the tempo key with clocks installed and
 * none chosen (E336): the place is empty, as an empty chain's page (E104): what it is, and shift + the key for the
 * list, the only way to choose one. */
static void __attribute__((noinline)) draw_none_chosen(const jim_canvas *c)
{
    const int clock = os.over == OVER_TEMPO;
    jim_ui_bar(c, over_names[os.over], "none", (int)jim_signal_get(JIM_SIGNAL_BATTERY),
               bar_power(), 0, 0);
    const jim_ui_hint how[] = { clock ? jim_ui_key_hint(JIM_UI_KEY_TEMPO, 0, "clock list")
                                      : jim_ui_key_hint(JIM_UI_KEY_T2, 0, "master list") };
    jim_ui_empty(c, clock ? "no clock" : "no master", how, 1);
    if (os.help) {
        jim_ui_hint hints[4] = { how[0] };
        over_help(c, over_names[os.over], hints, clock ? 1 : shell_t_hints(hints, 0, 4));
    }
}

/* The core's lists over a mode (the sequencers, the multitracks): the rows (or an empty state), the bar with its back
 * arrow, and help: a blue click back, orange scrolls, an orange click does `click`, then the list's key. */
static void draw_over_list(const jim_canvas *c, const char *what, const jim_ui_row *rows, int count, unsigned row,
                           const char *empty, const char *click, jim_ui_hint key)
{
    if (count) {
        for (int i = 0; i < count && i < (int)sizeof list_clicks; i++) {
            list_clicks[i] = JIM_UI_MARK_CLICK(JIM_ENCODER_4); /* every row: an orange click uses it */
        }
        jim_ui_list_marked(c, rows, count, (int)row, list_clicks);
    } else { /* a list of what is installed of a kind: empty only when none is */
        draw_none_installed(c, empty);
    }
    jim_ui_bar(c, mode_names[os.mode], what, (int)jim_signal_get(JIM_SIGNAL_BATTERY), bar_power(), 1, 0);
    if (os.help) {
        const jim_ui_hint hints[] = { jim_ui_enc_hint(JIM_ENCODER_1, 1, "back", 0),
                                      jim_ui_enc_hint(JIM_ENCODER_4, 0, "scroll list", 0),
                                      jim_ui_enc_hint(JIM_ENCODER_4, 1, click, 0), key };
        over_help(c, what, hints, 4);
    }
}

/* Shift + the sequencer key: the note effects (ADR 0009, the JimOS way): orange scrolls, an orange click chooses and
 * turns it on, a blue click goes back. */
static void __attribute__((noinline)) draw_note_list(const jim_canvas *c)
{
    const jim_module *const *list;
    const unsigned n = note_effects(&list);
    const jim_module *current = jim_os_slot_module(mode_channel(os.mode), JIM_NOTE_PLACE);
    const int on = jim_os_note_is_on(mode_channel(os.mode));
    jim_ui_row *const rows = list_rows;
    for (unsigned i = 0; i < n; i++) {
        rows[i] = (jim_ui_row){ list[i]->name, list[i] == current ? (on ? "on" : "off") : "", { 0, 0, 0 } };
    }
    draw_over_list(c, "sequencers", rows, (int)n, os.note_row, "no sequencers installed", "play it",
                   jim_ui_key_hint(JIM_UI_KEY_SEQ, "on, off", "this list"));
}

/* The slot lists (the owner, 2026-12-04): a list of the modules one slot can hold, the one in use marked; orange
 * scrolls, an orange click uses the row's, a blue click goes back. The inputs list is the input modules (E212: the mic,
 * the line in, a computer's sound, the radio, then the library): which one is used is the input for everything, heard
 * with the mic key, sampled by a sampler, recorded by the tape. */
static const struct {
    const char *title, *empty, *click;
    uint8_t kind, unit, key, fixed; /* the modules' kind, the slot's unit, the key's mark, the rows before them */
    const char *key_text;
} slot_lists[10] = {
    { "multitracks", "no multitracks installed", "use it", JIM_MODULE_MULTITRACK, JIM_UNIT_TAPE, JIM_UI_KEY_TAPE, 0,
      "the tape" },
    { "inputs", "no inputs installed", "use it", JIM_MODULE_INPUT, JIM_UNIT_INPUT, JIM_UI_KEY_MIC, 0, "monitor" },
    { "recorders", "no recorders installed", "use it", JIM_MODULE_RECORDER, JIM_UNIT_RECORDER, JIM_UI_KEY_COM, 0,
      "its page" },
    { "mixers", "no mixers installed", "use it", JIM_MODULE_MIXER, JIM_UNIT_MIXER, JIM_UI_KEY_T1, 0, "the mixer" },
    /* E300: the master modules, after a row "none" (the place is optional: the owner chooses one, or none) */
    { "masters", "no masters installed", "use it", JIM_MODULE_MASTER, JIM_UNIT_MASTER,
      JIM_UI_KEY_T2, 1, "its page" },
    /* E283: the mode's channel's expressions (its kind and unit follow the mode: slot_kind, slot_unit) */
    { "expressions", "no expressions installed", "use it", 0, 0, JIM_UI_KEY_T2, 0, "its page" },
    /* E335 (the owner, 2026-12-10; the OP-1 guide v2.2 5.2 and 5.7: shift + T1 changes only the engine): the mode's
     * channel's engines, shift + T1: one chosen swaps the engine alone, the expression, effects and modulators kept
     * (a sound, shift + 1-8, is loaded whole) */
    { "engines", "no engines installed", "use it", 0, 0, JIM_UI_KEY_T1, 0, "sound" },
    /* E336 (the owner, 2026-12-10: "a shift + tempo list chooses the clock module, like every other place"): the
     * clock modules after "none", shift + the tempo key from any mode */
    { "clocks", "no clocks installed", "use it", JIM_MODULE_CLOCK, JIM_UNIT_CLOCK, JIM_UI_KEY_TEMPO, 1, "its page" },
    /* E357 (the owner, 2026-12-10: "two entries at bottom of list for fx send 1 fxsend 2"): the effect each of the
     * master's sends feeds, after "none", from the mixer key's T3 list */
    { "fx send 1", "no effects installed", "use it", JIM_MODULE_EFFECT, JIM_UNIT_MASTER, JIM_UI_KEY_T3, 1,
      "the effects" },
    { "fx send 2", "no effects installed", "use it", JIM_MODULE_EFFECT, JIM_UNIT_MASTER, JIM_UI_KEY_T3, 1,
      "the effects" },
};
enum { LIST_TAPES, LIST_INPUTS, LIST_RECORDERS, LIST_MIXERS, LIST_MASTER, LIST_STYLES, LIST_ENGINES, LIST_CLOCKS,
       LIST_SEND1, LIST_SEND2 };

/* A slot list's place: its unit, the place in it, the kind it takes. */
static jim_unit slot_unit(int l)
{
    return l == LIST_STYLES || l == LIST_ENGINES ? mode_channel(os.mode) : (jim_unit)slot_lists[l].unit;
}

static unsigned slot_place(int l)
{
    return l == LIST_STYLES ? JIM_STYLE_PLACE : l >= LIST_SEND1 ? JIM_SEND_PLACE + (unsigned)(l - LIST_SEND1) : 0u;
}

static uint32_t slot_kind(int l)
{
    return l != LIST_STYLES ? slot_lists[l].kind
           : os.mode == MODE_DRUM ? JIM_MODULE_DRUM_EXPRESSION : JIM_MODULE_SYNTH_EXPRESSION;
}

static int slot_list_of(int over)
{
    return over - OVER_TAPE_LIST;
}

/* The installed modules a slot list offers, all of them; how many. The engines: the channel's instruments, as the
 * browser's. */
static unsigned slot_modules(int l, const jim_module *const **list)
{
    if (l == LIST_ENGINES) {
        return jim_os_instruments(slot_unit(l), list);
    }
    return jim_audio_catalogue_of(slot_kind(l), list);
}

/* The rows a slot list has before its `n` modules: the master modules' and the clocks' "none" (E300, E336); none while
 * nothing is installed for it (the list is then its "none installed" page). */
static unsigned slot_fixed(int l, unsigned n)
{
    return n ? slot_lists[l].fixed : 0u;
}

/* The row in use: the input's source (the inputs), or the slot's module. */
static unsigned slot_in_use(int l)
{
    if (l == LIST_INPUTS) {
        return input_now().source;
    }
    const jim_module *const *list;
    const unsigned n = slot_modules(l, &list);
    for (unsigned i = 0; i < n; i++) {
        if (list[i] == jim_os_slot_module(slot_unit(l), slot_place(l))) {
            return slot_fixed(l, n) + i;
        }
    }
    return 0; /* the first row: "none", where the list has it */
}

/* The input's name as the bottom bar says it: the input module's ("mic", "line in", "library"). */
static const char *source_name(void)
{
    const jim_module *m = jim_os_slot_module(JIM_UNIT_INPUT, 0);
    return m ? m->name : "";
}

/* The instrument on screen when it samples the input (it declares "input": a sampler, the drum sampler), or null. The
 * owner (2026-12-05): its input page is the input's own. With a platform's input (the mic, the line in...: a route),
 * its sampling page ("hold a key to sample"); with an input making its own sound (the library: JIM_ROUTE_NONE), that
 * module's page over it, whose sample it then takes. */
static const jim_module *sampling_instrument(void)
{
    const jim_module *m = os.mode == MODE_SYNTH || os.mode == MODE_DRUM ? jim_os_slot_module(mode_channel(os.mode), 0) : 0;
    return jim_audio_hears_input(m) ? m : 0;
}

/* The input for everything (the inputs list's row, E212): the catalogue's `source`-th input module in the input slot,
 * its init asking for its route (until then none: the route NONE first, so a route never outlives its module), and the
 * state's source. 0, or -1 if there is no such row or the module was refused (no memory): the first, then. */
static int use_source(int source)
{
    const jim_module *const *inputs;
    const unsigned n = jim_audio_catalogue_of(JIM_MODULE_INPUT, &inputs);
    if (!n) {
        return -1;
    }
    int now = source >= 0 && source < (int)n ? source : 0;
    if (jim_os_slot_module(JIM_UNIT_INPUT, 0) != inputs[now]) {
        jim_audio_request(JIM_ACTION_HOST_INPUT_ROUTE, JIM_ROUTE_NONE);
        if (jim_os_put(JIM_UNIT_INPUT, 0, inputs[now]) != 0 && now != 0) {
            now = 0;
            if (jim_os_slot_module(JIM_UNIT_INPUT, 0) != inputs[0]) {
                (void)jim_os_put(JIM_UNIT_INPUT, 0, inputs[0]);
            }
        }
    }
    jim_audio_request(JIM_ACTION_HOST_INPUT_SOURCE, now); /* ADR 0012: the shared state says which */
    char line[JIM_UI_VALUE_MAX];
    jim_str_copy(line, sizeof line, "input: ");
    jim_str_append(line, sizeof line, inputs[now]->name);
    jim_hal_log(JIM_LOG_INFO, "os", line);
    return now == source ? 0 : -1;
}

/* The inputs list's row of the module in the input's place: where the modules folder is read before the OS starts
 * (the simulator), the place is filled already, as the saved setup names (modules.c's apply_defaults). 0, the first
 * input module, with the place empty. */
static __attribute__((noinline)) int source_in_place(void)
{
    const jim_module *const *inputs;
    const unsigned n = jim_audio_catalogue_of(JIM_MODULE_INPUT, &inputs);
    const jim_module *now = jim_os_slot_module(JIM_UNIT_INPUT, 0);
    for (unsigned i = 0; now && i < n; i++) {
        if (inputs[i] == now) {
            return (int)i;
        }
    }
    return 0;
}

/* E212 (ADR 0017): the input's route, as the state has it, switches the platform's input. None (the library makes its
 * own sound) and the master (the core's own, issue #84) select the mic, so the radio powers down. A platform without the input asked for (no USB audio) gets
 * the first input module back; the radio, selected, is tuned again where it was. */
static void input_route_effect(int32_t now, int32_t was)
{
    (void)was;
    static const uint8_t sound_in[JIM_ROUTES] = { JIM_SOUND_IN_MIC, JIM_SOUND_IN_MIC,   JIM_SOUND_IN_LINE,
                                                  JIM_SOUND_IN_RADIO, JIM_SOUND_IN_USB, JIM_SOUND_IN_MIC };
    const uint32_t r = (uint32_t)now < JIM_ROUTES ? (uint32_t)now : JIM_ROUTE_NONE;
    if (jim_hal_sound_in_select((jim_sound_in)sound_in[r]) != 0 && r != JIM_ROUTE_NONE && r != JIM_ROUTE_MIC &&
        r != JIM_ROUTE_MASTER) {
        jim_hal_log(JIM_LOG_WARN, "os", "no such input here: the first input");
        (void)jim_hal_sound_in_select(JIM_SOUND_IN_MIC);
        (void)use_source(0);
        return;
    }
    if (r == JIM_ROUTE_RADIO) {
        jim_services_radio_asked(); /* the radio service's (ADR 0020): tuned where it was, asked how it is */
    }
}

/* ---- The jacks' effects (E198, ADR 0017): what a cable in or out does, whatever page is showing. ---- */

/* The input jack does nothing by itself (E281, the owner, 2026-12-09: "drop the auto switch for line in"): the input
 * is the one chosen in the inputs list. The input service still says whether a cable is in (`cable`). */

/* The output jack: the speaker off while a cable is in it. */
static void output_jack_effect(int32_t now, int32_t was)
{
    (void)was;
    jim_signal_set(JIM_SIGNAL_SPEAKER, (now & JIM_JACK_OUT) ? 0 : 1);
}

/* The speaker as decided: the platform switches it. */
static void speaker_effect(int32_t now, int32_t was)
{
    (void)was;
    jim_hal_log(JIM_LOG_INFO, "os", now ? "speaker on" : "speaker off (a cable in the output jack)");
    jim_hal_speaker((int)now);
}

/* Opens a slot list over the page shown, on the row in use; again from the list: closes it. */
static void open_slot_list(int over)
{
    if (os.over == over) {
        os.over = os.list_from;
        return;
    }
    jim_browser_close();
    os.input_choice = 0; /* a choice still waiting for the state (E212) is dropped: a new one comes */
    os.list_from = (uint8_t)(IS_SLOT_LIST(os.over) ? OVER_NONE : os.over);
    os.over = over;
    os.list_row = (uint8_t)slot_in_use(slot_list_of(over));
}

/* E357: the master's effects list, its cursor on send k's row. */
static void send_row_back(int k)
{
    os.over = OVER_NONE;
    os.page[MODE_MASTER] = PAGE_EFFECTS + STACK_EFFECTS;
    os.view = VIEW_LIST;
    os.row = stack_count(STACK_EFFECTS, JIM_UNIT_MASTER) + 1u + (unsigned)k;
}

/* E357: a send's row clicked: its effect's page; with none, or `choose` (shift), the effects to choose from. */
static void send_open(int k, int choose)
{
    if (!choose && jim_os_slot_module(JIM_UNIT_MASTER, JIM_SEND_PLACE + (unsigned)k)) {
        os.over = k ? OVER_SEND2 : OVER_SEND1;
    } else {
        open_slot_list(k ? OVER_SEND2_LIST : OVER_SEND1_LIST);
    }
}

/* An orange click on a slot list's row: that one used; the list closes onto its page (the recorder's, an input
 * module's while the input is heard), or back where it opened. */
static void slot_list_choose(void)
{
    const int l = slot_list_of(os.over);
    const jim_module *const *list;
    const unsigned n = slot_modules(l, &list), fixed = slot_fixed(l, n);
    if (os.list_row >= fixed + n) {
        return;
    }
    if (os.list_row < fixed) { /* "none" (E300, E336): the place emptied, and its page says so */
        if (jim_os_slot_module(slot_unit(l), slot_place(l)) && jim_os_put(slot_unit(l), slot_place(l), 0) != 0) {
            return;
        }
        jim_live_set_emptied(slot_unit(l), slot_place(l)); /* chosen: a start leaves it empty (live.h) */
        if (l >= LIST_SEND1) { /* E357: back to the master's effects list, on the send's row */
            send_row_back(l - LIST_SEND1);
            return;
        }
        os.over = l == LIST_CLOCKS ? OVER_TEMPO : OVER_MASTER;
        return;
    }
    if (l == LIST_INPUTS) {
        /* E212 (the owner, 2026-12-08: as the sequencer list): the row's input used, heard, its page. Over a sampler,
         * from the library's page: once the state shows the new input, the library's page again or, for a platform's
         * input, the sampler's own sampling page (follow_input) */
        const jim_module *sampling = os.list_from == OVER_INPUT ? sampling_instrument() : 0;
        const int from_library = input_now().route == JIM_ROUTE_NONE;
        use_source((int)os.list_row);
        jim_browser_close();
        os.over = OVER_INPUT;
        if (sampling && from_library) {
            os.input_choice = (uint8_t)(1u + os.list_row);
        } else {
            jim_audio_request(JIM_ACTION_HOST_INPUT_MONITOR, 1);
        }
        return;
    }
    const jim_module *m = list[os.list_row - fixed];
    const jim_unit unit = slot_unit(l);
    if (m != jim_os_slot_module(unit, slot_place(l)) && jim_os_put(unit, slot_place(l), m) != 0) {
        jim_str_copy(os.notice, sizeof os.notice, "can't use ");
        jim_str_append(os.notice, sizeof os.notice, m->name);
        os.notice_until = os.now_ms + 4000u;
        return;
    }
    os.over = l == LIST_RECORDERS ? OVER_ALBUM : l == LIST_MASTER ? OVER_MASTER
              : l == LIST_STYLES ? OVER_STYLE : l == LIST_CLOCKS ? OVER_TEMPO
              : l == LIST_SEND1 ? OVER_SEND1 : l == LIST_SEND2 ? OVER_SEND2 : OVER_NONE;
    if (l == LIST_MIXERS || l == LIST_ENGINES) { /* the mixer's page; E335: the engine's, the sound's T1 */
        os.view = VIEW_PAGE;
        os.page[l == LIST_MIXERS ? MODE_MASTER : os.mode] = PAGE_SOURCE;
    }
    if (l == LIST_ENGINES) {
        char line[JIM_UI_VALUE_MAX];
        jim_str_copy(line, sizeof line, "engine: ");
        jim_str_append(line, sizeof line, m->name);
        jim_hal_log(JIM_LOG_INFO, "os", line);
    }
}

/* A slot list: the rows, the one in use marked "in use". */
static void __attribute__((noinline)) draw_slot_list(const jim_canvas *c)
{
    const int l = slot_list_of(os.over);
    const jim_module *const *list;
    const unsigned n = slot_modules(l, &list), fixed = slot_fixed(l, n), in_use = slot_in_use(l);
    jim_ui_row *const rows = list_rows;
    for (unsigned i = 0; i < fixed + n && i < LIST_ROWS; i++) {
        rows[i] = (jim_ui_row){ i < fixed ? "none" : list[i - fixed]->name, i == in_use ? "in use" : "", { 0, 0, 0 } };
    }
    draw_over_list(c, slot_lists[l].title, rows, (int)(fixed + n), os.list_row, slot_lists[l].empty,
                   slot_lists[l].click, jim_ui_key_hint((jim_ui_key)slot_lists[l].key, slot_lists[l].key_text,
                                                        "this list"));
}

/* A stack's row on its list: the name, a value ("off": white's click; "bypassed": the guard's; a modulator's
 * target), and a small bar per listed control in its encoder's colour (blue, green, white). */
static jim_ui_row stack_row(int s, jim_unit unit, unsigned i)
{
    const unsigned place = stack_place(s, unit, i);
    const jim_module *m = jim_os_slot_module(unit, place);
    const uint16_t *v = jim_audio_values(unit, place);
    const char *value = jim_os_bypassed(unit, place) ? "bypassed" : "";
    if (jim_os_is_off(unit, place)) {
        value = "off"; /* the player's (white's click) */
    } else if (s == STACK_MODS) {
        const unsigned k = place - JIM_MOD_PLACE;
        sync_target(unit, k);
        const jim_module *t = jim_os_slot_module((jim_unit)os.target[unit][k].unit, os.target[unit][k].place);
        value = jim_os_route_missing(unit, k) ? "missing"
                : t && movable(t, os.target[unit][k].param) ? t->params[os.target[unit][k].param].name
                                                            : "no target";
    }
    jim_ui_row row = { m ? m->name : "", value, { 0, 0, 0 } };
    for (unsigned k = 0; k < 3u; k++) {
        const int lp = listed_param(m, k);
        row.bars[k] = lp >= 0 && v ? (uint8_t)((v[lp] + JIM_OS_VALUE_STEP / 2) / JIM_OS_VALUE_STEP + 1u) : 0u;
    }
    return row;
}

/* E100, and the owner (2026-12-03) for both stacks: the list, a row per effect or modulator in order then "add new";
 * on "add new", two columns: the list, and beside it what can be added (an orange click enters it, orange scrolls it,
 * an orange click adds, a blue click goes back to the list); and the delete pop-up. Help explains the row the cursor
 * is on, left to right. */
static void __attribute__((noinline)) draw_stack_list(const jim_canvas *c, int s, jim_unit unit)
{
    const unsigned count = stack_count(s, unit);
    const jim_module *const *add;
    const unsigned adds = stack_catalogue(s, &add);
    jim_ui_row rows[(JIM_CHAIN_MAX > JIM_MODS_MAX ? JIM_CHAIN_MAX + 1u : JIM_MODS_MAX + 1u) + JIM_SENDS];
    for (unsigned i = 0; i < count; i++) {
        rows[i] = stack_row(s, unit, i);
    }
    rows[count] = (jim_ui_row){ stack_names[s].add_row, "", { 0, 0, 0 } };
    const unsigned sends = send_rows(s, unit);
    static const char *const send_names[JIM_SENDS] = { "fx send 1", "fx send 2" };
    for (unsigned k = 0; k < sends; k++) { /* E357: the master's sends, each with its effect's name */
        const jim_module *m = jim_os_slot_module(unit, JIM_SEND_PLACE + k);
        rows[count + 1u + k] = (jim_ui_row){ send_names[k], m ? m->name : "none", { 0, 0, 0 } };
    }
    if (!count && !adds) { /* none of the kind installed: nothing to list, nothing to add */
        draw_none_installed(c, stack_names[s].none);
    } else if (os.row != count) {
        jim_ui_list(c, rows, (int)(count + 1u + sends), (int)os.row);
    } else { /* "add new": the list and, beside it, what can be added (as the browser's engines and presets) */
        const char *left[sizeof rows / sizeof rows[0]];
        const char **const right = list_names;
        for (unsigned i = 0; i <= count + sends; i++) {
            left[i] = rows[i].name;
        }
        for (unsigned i = 0; i < adds; i++) {
            right[i] = add[i]->name;
            list_clicks[i] = JIM_UI_MARK_CLICK(JIM_ENCODER_4); /* an orange click adds it */
        }
        const jim_ui_column l = { left, 0, (int)(count + 1u + sends), (int)count };
        const jim_ui_column r = { right, list_clicks, (int)adds, (int)os.browse };
        jim_ui_columns(c, &l, &r, os.view == VIEW_ADD);
    }
    if (os.view == VIEW_CONFIRM) { /* the owner: a pop-up, as the crash page */
        jim_ui_confirm(c, os.row < count ? rows[os.row].name : "");
        return;
    }
    if (!os.help) {
        return;
    }
    /* Help, with icons (the owner, E100): the controls left to right, blue first, each encoder's turn before its
     * click; titled with where the cursor is ("effects / drive"). */
    jim_ui_hint hints[12];
    int n = 0;
    static char title[JIM_UI_VALUE_MAX] MAIN_LOOP_DATA; /* drawing only: SDRAM on the unit */
    if (os.view == VIEW_ADD) {
        jim_str_copy(title, sizeof title, stack_names[s].add_title);
        if (os.browse < adds) {
            jim_str_append(title, sizeof title, " / ");
            jim_str_append(title, sizeof title, add[os.browse]->name);
        }
        hints[n++] = jim_ui_enc_hint(JIM_ENCODER_1, 1, "back", 0);
        hints[n++] = jim_ui_enc_hint(JIM_ENCODER_4, 0, "scroll list", 0);
        hints[n++] = jim_ui_enc_hint(JIM_ENCODER_4, 1, "add it", 0);
    } else if (os.row > count) { /* E357: a send's row */
        jim_str_copy(title, sizeof title, rows[os.row].name);
        hints[n++] = jim_ui_enc_hint(JIM_ENCODER_1, 1, "back", 0);
        hints[n++] = jim_ui_enc_hint(JIM_ENCODER_4, 0, "scroll list", 0);
        hints[n++] = jim_ui_enc_hint(JIM_ENCODER_4, 1, "open it", "choose its effect");
    } else if (os.row >= count) {
        jim_str_copy(title, sizeof title, stack_names[s].many);
        jim_str_append(title, sizeof title, " / ");
        jim_str_append(title, sizeof title, stack_names[s].add_row);
        hints[n++] = jim_ui_enc_hint(JIM_ENCODER_1, 1, "back", 0);
        hints[n++] = jim_ui_enc_hint(JIM_ENCODER_4, 0, "scroll list", 0);
        hints[n++] = jim_ui_enc_hint(JIM_ENCODER_4, 1, stack_names[s].choose, 0);
    } else { /* a row: left to right, each listed control (blue's click: back), then orange */
        const jim_module *m = jim_os_slot_module(unit, stack_place(s, unit, os.row));
        jim_str_copy(title, sizeof title, stack_names[s].many);
        jim_str_append(title, sizeof title, " / ");
        jim_str_append(title, sizeof title, m ? m->name : "");
        for (unsigned k = 0; k < 3u; k++) { /* blue, green, white: each listed control */
            const int lp = listed_param(m, k);
            if (lp >= 0) {
                hints[n++] = jim_ui_enc_hint((jim_encoder)(JIM_ENCODER_1 + k), 0, m->params[lp].name, 0);
            }
            if (k == 0) {
                hints[n++] = jim_ui_enc_hint(JIM_ENCODER_1, 1, "back", 0);
            }
            if (k == 2) {
                hints[n++] = jim_ui_enc_hint(JIM_ENCODER_3, 1, "on, off", 0);
            }
        }
        hints[n++] = jim_ui_enc_hint(JIM_ENCODER_4, 0, "scroll list", "move it");
        hints[n++] = jim_ui_enc_hint(JIM_ENCODER_4, 1, "open it", "delete it");
    }
    jim_ui_hints(c, title, hints, n, os.help_scroll);
}

/* The pop-up (jim_ui_big): `label` small, `value` big, in the middle for a moment over any page (the OP-1's octave). */
static void flash(const char *label, const char *value)
{
    jim_str_copy(popup_text.record, sizeof popup_text.record, label);
    jim_str_copy(popup_text.label, sizeof popup_text.label, label);
    jim_str_copy(popup_text.value, sizeof popup_text.value, value);
    os.popup = 1;
    os.popup_until = os.now_ms + JIM_UI_POPUP_MS;
}

/* ---- The undo (issue #127; the owner, 2026-12-20): shift + stop, from any page ----
 * A tap (stop let go before UNDO_HOLD_MS): the last step undone, the pop-up says which. Held past it: the history as a
 * list over everything, newest at the top, the marker on what is done now; orange moves it (down: further back,
 * up: what was undone, done again) and letting go of stop goes there, every step between applied in order. Nothing
 * happens while it scrolls; let go where it opened and nothing changes. The history: history.c. */
#define UNDO_HOLD_MS 400u /* a starting guess (the plan): tuned on the unit */
static struct {
    uint8_t down; /* shift + stop pressed, stop not let go yet */
    uint8_t list; /* held long enough: the list is open */
    uint32_t at;  /* when it was pressed */
    unsigned marker; /* the list's: the steps that will be done once stop is let go (0..count) */
} undo MAIN_LOOP_DATA;

/* A step whose module is no longer in its place: nothing to undo it into. */
static int step_gone(const jim_history_entry *s)
{
    return jim_os_slot_module((jim_unit)s->unit, s->place) != s->module;
}

/* The owner (2026-12-20): a channel's sound changed, its steps leave the history (the sound's source and effects; the
 * sound left behind is no longer what they changed). */
static unsigned sound_changed_unit MAIN_LOOP_DATA;
static int step_of_sound(const jim_history_entry *s)
{
    return s->unit == sound_changed_unit;
}

/* A step applied: a parameter's value (`back`: from before it) kept by the host and sent to its module, as a turn
 * of it does; a module's own step undone (`back`) or done again, by its module (the history service). */
static void step_apply(const jim_history_entry *s, int back)
{
    if (s->kind == JIM_HISTORY_MODULE) {
        const jim_event ev = { 0, JIM_EVENT_UNDO, 0, (uint8_t)(back ? 1 : 0), 0, (q15)s->before };
        to_module((jim_unit)s->unit, s->place, &ev);
        return;
    }
    uint16_t *values = jim_audio_values((jim_unit)s->unit, s->place);
    if (values) {
        values[s->param] = back ? s->before : s->after;
        send_param((jim_unit)s->unit, s->place, s->param);
    }
}

/* A module's step leaving the history while its module is there: what it kept for it may go. */
static void step_dropped(const jim_history_entry *s)
{
    if (s->kind == JIM_HISTORY_MODULE && !step_gone(s)) {
        const jim_event ev = { 0, JIM_EVENT_HISTORY_GONE, 0, 0, 0, (q15)s->before };
        to_module((jim_unit)s->unit, s->place, &ev);
    }
}

/* Back or on to `target` steps done, each step between applied in order; the pop-up says the last one applied. */
static void undo_to(unsigned target)
{
    jim_history_prune(step_gone);
    unsigned at = jim_history_cursor();
    target = target > jim_history_count() ? jim_history_count() : target;
    if (target == at) {
        if (!at) {
            flash("nothing to undo", "undo");
            jim_str_copy(popup_text.record, sizeof popup_text.record, "undo");
        }
        return;
    }
    const int back = target < at;
    const jim_history_entry *last = 0;
    for (; at > target; at--) {
        last = jim_history_at(at - 1u);
        step_apply(last, 1);
    }
    for (; at < target; at++) {
        last = jim_history_at(at);
        step_apply(last, 0);
    }
    jim_history_set_cursor(target);
    /* the pop-up, as the octave's: "undo" (or "redo") big, the step small above it ("tone: shape") */
    char label[sizeof popup_text.label];
    jim_str_copy(label, sizeof label, last->module_name);
    jim_str_append(label, sizeof label, ": ");
    jim_str_append(label, sizeof label, last->name);
    flash(label, back ? "undo" : "redo");
    jim_str_copy(popup_text.record, sizeof popup_text.record, back ? "undo" : "redo");
    jim_hal_log(JIM_LOG_INFO, back ? "undo" : "redo", label);
    os.dirty = 1;
}

/* Shift + stop and, while the list is open, everything: 1 if it took `event`. */
static int undo_input(const jim_input *event, uint32_t now_ms)
{
    const int down = event->kind == JIM_INPUT_KEY_DOWN, up = event->kind == JIM_INPUT_KEY_UP;
    if (undo.list) {
        if (event->kind == JIM_INPUT_TURN && event->id == JIM_ENCODER_4) {
            const int to = (int)undo.marker + event->delta; /* orange up the list: further back */
            undo.marker = (unsigned)clamp(to, 0, (int)jim_history_count());
        } else if (up && event->id == JIM_KEY_STOP) {
            undo.list = undo.down = 0;
            undo_to(undo.marker);
        } else if (event->id == JIM_KEY_SHIFT && event->kind != JIM_INPUT_TURN) {
            return 0; /* shift is followed as ever */
        }
        os.dirty = 1;
        return 1; /* the rest does nothing while the list is open */
    }
    if (event->kind == JIM_INPUT_TURN || event->id != JIM_KEY_STOP) {
        return 0;
    }
    if (down && os.shift) {
        undo.down = 1;
        undo.at = now_ms;
        return 1;
    }
    if (up && undo.down) { /* a tap: one step back, from where the history is once steps whose module left are gone */
        undo.down = 0;
        jim_history_prune(step_gone);
        undo_to(jim_history_cursor() ? jim_history_cursor() - 1u : 0u);
        return 1;
    }
    return 0;
}

/* Shift + stop held past UNDO_HOLD_MS: the list opens, the marker where things are. */
static void undo_tick(uint32_t now_ms)
{
    if (undo.down && !undo.list && now_ms - undo.at >= UNDO_HOLD_MS) {
        jim_history_prune(step_gone);
        undo.list = 1;
        undo.marker = jim_history_cursor();
        os.dirty = 1;
    }
}

/* The history (the owner, 2026-12-20): help's box over the page, titled "history", a list read upwards: "start"
 * (nothing done) at the top, the newest step at the bottom, where it opens; going up goes back in time. The marker's
 * row selected; a step undone says so. A row's value is never empty (an empty one would draw the arrow of a row that
 * opens something). */
static void __attribute__((noinline)) draw_undo_list(const jim_canvas *c)
{
    static jim_ui_row rows[JIM_HISTORY_MAX + 1u] MAIN_LOOP_DATA;
    static char names[JIM_HISTORY_MAX][JIM_HISTORY_NAME * 2u + 2u] MAIN_LOOP_DATA;
    const unsigned n = jim_history_count(), done = jim_history_cursor();
    rows[0] = (jim_ui_row){ "start", " ", { 0, 0, 0 } };
    for (unsigned i = 0; i < n; i++) {
        const jim_history_entry *s = jim_history_at(i);
        jim_str_copy(names[i], sizeof names[i], s->module_name);
        jim_str_append(names[i], sizeof names[i], ": ");
        jim_str_append(names[i], sizeof names[i], s->name);
        rows[i + 1u] = (jim_ui_row){ names[i], i < done ? " " : "undone", { 0, 0, 0 } };
    }
    jim_fill(c, 0, 0, os.width, os.height, JIM_BLACK); /* as help: the page isn't drawn under it */
    jim_ui_modal_list(c, "history", rows, (int)n + 1, (int)undo.marker);
    jim_ui_bar(c, "history", 0, (int)jim_signal_get(JIM_SIGNAL_BATTERY),
               bar_power(), 0, 0);
}

static void __attribute__((noinline)) draw_popup(const jim_canvas *c)
{
    if (!os.popup || (int32_t)(os.now_ms - os.popup_until) >= 0) {
        return;
    }
    const jim_ui_popup p = { popup_text.label, popup_text.value, 0, 0, 0, 0 };
    jim_ui_big(c, &p, popup_text.record);
    jim_ui_note("popup.label", popup_text.label, 0, 0, 0, 0); /* what it is about ("tone: shape", "octave") */
}

/* Issue #124: the places whose module declares "usb-out" (what a computer may hear in the master's place), in the
 * graph's order: each unit's source, effects, then the rest. Up to `max`. */
JIM_COLD static unsigned usb_senders(jim_unit *units, unsigned *places, unsigned max)
{
    unsigned n = 0;
    for (unsigned u = 0; u < JIM_UNITS; u++) {
        for (unsigned p = 0; p < JIM_PLACES && n < max; p++) {
            const jim_module *m = jim_os_slot_module((jim_unit)u, p);
            if (m && (jim_os_module_capabilities(m) & JIM_MODFILE_CAP_USB_OUT)) {
                units[n] = (jim_unit)u;
                places[n++] = p;
            }
        }
    }
    return n;
}

/* Issue #124: a computer hears the module at `place` of `unit` (`m`, which is placed there), or the master (null). */
JIM_COLD static void usb_out_choose(const jim_module *m, jim_unit unit, unsigned place, const char *why)
{
    os.usb_out_module = m;
    os.usb_out_unit = unit;
    os.usb_out_place = place;
    (void)jim_os_usb_out(m ? unit : JIM_UNITS, place);
    jim_hal_usb_out(m ? JIM_USB_OUT_MODULE : JIM_USB_OUT_MASTER);
    char line[48];
    jim_str_copy(line, (int)sizeof line, "usb out: ");
    jim_str_append(line, (int)sizeof line, m ? m->name : "master");
    jim_str_append(line, (int)sizeof line, why);
    jim_hal_log(JIM_LOG_INFO, "settings", line);
}

/* Issue #124: turning settings' "usb out": master, then each sender (usb_senders), a step a turn. */
JIM_COLD static void usb_out_turn(int32_t delta)
{
    jim_unit units[8];
    unsigned places[8];
    const unsigned n = usb_senders(units, places, 8u);
    int at = 0; /* 0 the master, k the k-th sender */
    for (unsigned i = 0; os.usb_out_module && i < n; i++) {
        at = units[i] == os.usb_out_unit && places[i] == os.usb_out_place ? (int)i + 1 : at;
    }
    const int was = at;
    at = clamp(at + (delta > 0 ? 1 : delta < 0 ? -1 : 0), 0, (int)n);
    if (at == was) {
        return; /* at an end of the list: nothing changes, nothing logged */
    }
    if (at == 0) {
        usb_out_choose(0, JIM_UNITS, 0, "");
    } else {
        usb_out_choose(jim_os_slot_module(units[at - 1], places[at - 1]), units[at - 1], places[at - 1], "");
    }
}

/* The modules with settings (the owner 2026-12-04: "module settings exposed through the settings
 * page"): each unit's source slot's module that declares some, after the settings page's own rows. Up to `max`. */
static unsigned setting_modules(jim_unit *units, unsigned max)
{
    unsigned n = 0;
    for (unsigned u = 0; u < JIM_UNITS && n < max; u++) {
        const jim_module *m = jim_os_slot_module((jim_unit)u, 0);
        if (m && m->settings && m->settings[0].name && m->setting) {
            units[n++] = (jim_unit)u;
        }
    }
    return n;
}

static unsigned settings_of(const jim_module *m)
{
    unsigned n = 0;
    while (m && m->settings && n < JIM_SETTINGS_MAX && m->settings[n].name) {
        n++;
    }
    return n;
}

/* Issue #78: what the module row on screen shows of its settings (each one's choice), folded into a number: a setting
 * may change by itself (the tape's "bounce stems" says which track it is on), and the page follows. 0: no module's row. */
static uint32_t settings_shown(void)
{
    jim_unit units[8];
    const unsigned modules = setting_modules(units, 8u);
    if (!os.settings || os.setting < SETTINGS || (unsigned)(os.setting - SETTINGS) >= modules) {
        return 0;
    }
    const jim_unit unit = units[os.setting - SETTINGS];
    const jim_module *m = jim_os_slot_module(unit, 0);
    const void *st = jim_audio_slot_state(unit, 0);
    uint32_t h = 1;
    for (unsigned i = 0; m && st && i < settings_of(m); i++) {
        h = h * 31u + jim_module_call_setting(m, st, i) + 1u;
    }
    return h;
}

static unsigned choices_of(const char *const *choices)
{
    unsigned n = 0;
    while (choices && choices[n]) {
        n++;
    }
    return n;
}

/* The core's standard page (the owner, 2026-12-07; issue #30, "Blocks"): a block an encoder, from the
 * module's parameters, its shift layer's beside them, and its picture (`visual`) if it has one. A block's value is
 * the module's own words (`show`), a choice's name, or 0-100. */
static char block_text[2 * JIM_ENCODERS][16] MAIN_LOOP_DATA; /* drawing only: SDRAM on the unit */

/* Out of line (E324): inlined, its locals are in draw_blocks' frame, which is on the stack's deepest path (the page's
 * picture is drawn from there): 12 bytes more, 392 free of the margin's 400. */
static void __attribute__((noinline)) param_block(jim_ui_block *b, char *text, const jim_module *m,
                                                  const jim_controls *k, int p)
{
    static const char *const records[2 * JIM_ENCODERS] = { "block.enc1", "block.enc2", "block.enc3", "block.enc4",
                                                            "block.shift.enc1", "block.shift.enc2",
                                                            "block.shift.enc3", "block.shift.enc4" };
    *b = (jim_ui_block){ 0, 0, JIM_UI_GAUGE_NONE, 0, 0, 0, records[p] };
    b->label = k->params[p].name;
    if (!b->label) { /* no name: unused, nothing shown (ADR 0020, section 4) */
        return;
    }
    const int v = pg.values[p];
    const int shown = m->show ? jim_module_call_show(m, pg.state, (uint32_t)p, text, 16u) : -2;
    if (shown != -2) {
        b->gauge = shown >= 0 ? JIM_UI_GAUGE_BAR : JIM_UI_GAUGE_NONE;
        b->at = (int16_t)shown;
        b->of = 1000;
    } else if (k->endless & (1u << p)) {
        jim_str_copy(text, 16, "turn");
    } else if (choices_of(m->choices[p]) >= 2u) {
        const int n = (int)choices_of(m->choices[p]);
        const int i = (v * (n - 1) + VALUE_MAX / 2) / VALUE_MAX;
        jim_str_copy(text, 16, m->choices[p][i]);
        *b = (jim_ui_block){ b->label, 0, JIM_UI_GAUGE_PICK, (int16_t)i, (int16_t)n, 0, b->record };
    } else {
        value_text(text, v, fine_shown(p));
        b->gauge = JIM_UI_GAUGE_BAR;
        b->at = (int16_t)v;
        b->of = VALUE_MAX;
    }
    b->value = text;
}

static void __attribute__((noinline)) draw_blocks(const jim_canvas *c, int stack)
{
    const jim_module *module = pg.module;
    jim_ui_block blocks[2 * JIM_ENCODERS];
    const jim_controls k = controls_of(module, pg.state);
    int shifted = 0;
    for (int p = 0; p < (int)(2 * JIM_ENCODERS); p++) {
        param_block(&blocks[p], block_text[p], module, &k, p);
        shifted |= p >= (int)JIM_PARAM_SHIFT && blocks[p].label != 0;
    }
    if (stack == STACK_MODS) { /* white and orange: the host's, the target and its parameter (ADR 0009) */
        const jim_unit u = mode_channel(os.mode);
        const unsigned mk = pg.place - JIM_MOD_PLACE;
        sync_target(u, mk);
        const jim_module *t = jim_os_slot_module((jim_unit)os.target[u][mk].unit, os.target[u][mk].place);
        const uint16_t *tv = jim_audio_values((jim_unit)os.target[u][mk].unit, os.target[u][mk].place);
        const int ok = t && movable(t, os.target[u][mk].param);
        const int tp = ok ? os.target[u][mk].param : 0;
        const char *none = jim_os_route_missing(u, mk) ? "missing" : "none"; /* issue #91: its place is empty */
        blocks[2] = (jim_ui_block){ "target", ok ? t->name : none, JIM_UI_GAUGE_NONE, 0, 0, 0, "block.enc3" };
        blocks[3] = (jim_ui_block){ "param", ok ? t->params[tp].name : "none", ok && tv ? JIM_UI_GAUGE_BAR
                                                                                      : JIM_UI_GAUGE_NONE,
                                    (int16_t)(ok && tv ? tv[tp] : 0), VALUE_MAX, 0, "block.enc4" };
    }
    const int lay = layer(&k);
    for (int e = 0; e < (int)JIM_ENCODERS; e++) { /* what the encoders reach now, as the bars recorded it */
        const jim_ui_block *b = &blocks[lay + e];
        static const char *const values[JIM_ENCODERS] = { "encoder.enc1", "encoder.enc2", "encoder.enc3",
                                                          "encoder.enc4" };
        static const char *const labels[JIM_ENCODERS] = { "label.enc1", "label.enc2", "label.enc3", "label.enc4" };
        char n[12];
        const int p = lay + e;
        const int has = k.params[p].name && !(k.endless & (1u << p));
        value_text(n, has ? pg.values[p] : 0, has && fine_shown(p));
        if (b->label) {
            jim_ui_note(labels[e], b->label, 0, 0, 0, 0);
            jim_ui_note(values[e], has ? n : b->value, 0, 0, 0, 0);
        }
    }
    const int visual = module->visual != 0;
    const jim_rect r = jim_ui_blocks(c, blocks, shifted ? &blocks[JIM_PARAM_SHIFT] : 0, lay != 0, visual);
    if (visual) {
        jim_module_call_visual(module, pg.state, c, r.x0, r.y0, r.x1, r.y1);
    }
}

static void draw_scene(const jim_canvas *c);

void jim_os_draw(const jim_canvas *c)
{
    jim_ui_set_load(os.load); /* the bottom bar's CPU meter (the owner, 2026-12-03) */
    draw_scene(c);
    /* over every page, the settings' too (the owner, 2026-12-20: no page is special) */
    if (!os.standby && !os.low_since && !os.splash && !os.asleep && !os.crash_lines && !os.help && !undo.list) {
        draw_popup(c);
    }
}

/* The settings' pages and the crash report (E200): their own function, never inlined, so their lists and hints
 * are on the stack only while one of them shows, not under a module's draw() (tools/check_stack.py). 1 if one was
 * drawn. */
static int __attribute__((noinline)) draw_system_page(const jim_canvas *c)
{
    if (os.settings && os.utilities) { /* the utilities: a list; orange scrolls, an orange click opens one */
        const jim_module *const *list;
        const int n = (int)jim_audio_catalogue_of(JIM_MODULE_UTILITY, &list);
        jim_ui_row *const rows = list_rows;
        for (int i = 0; i < n; i++) {
            rows[i] = (jim_ui_row){ list[i]->name, "", { 0, 0, 0 } };
        }
        jim_fill(c, 0, 0, os.width, os.height, JIM_BLACK);
        if (n) {
            os.utility_row = os.utility_row < n ? os.utility_row : n - 1;
            jim_ui_list(c, rows, n, os.utility_row);
        } else {
            draw_none_installed(c, "no utilities installed");
        }
        jim_ui_bar(c, "settings", "utilities", (int)jim_signal_get(JIM_SIGNAL_BATTERY), bar_power(), 1, 0);
        if (os.help) {
            jim_ui_hint hints[4];
            int h = 0;
            hints[h++] = jim_ui_enc_hint(JIM_ENCODER_1, 1, "back", 0);
            hints[h++] = jim_ui_enc_hint(JIM_ENCODER_4, 0, "scroll list", 0);
            hints[h++] = jim_ui_enc_hint(JIM_ENCODER_4, 1, "open it", 0);
            jim_ui_hints(c, "settings / utilities", hints, h, 0);
        }
        return 1;
    }
    if (os.settings && storage.open) { /* the storage page: what uses the storage; orange scrolls, blue goes back */
        jim_fill(c, 0, 0, os.width, os.height, JIM_BLACK);
        jim_storage_page_draw(c, &storage.view, storage.row);
        jim_ui_bar(c, "settings", "storage", (int)jim_signal_get(JIM_SIGNAL_BATTERY), bar_power(), 1,
                   storage.view.simulated ? "simulated" : 0);
        if (os.help) {
            char *const line = storage.line;
            jim_ui_hint hints[8];
            const int n = jim_storage_page_hints(&storage.view, hints, 8, line, (int)sizeof storage.line);
            jim_ui_hints(c, "settings / storage", hints, n, 0);
        }
        return 1;
    }
    if (os.settings) { /* the settings page: a list; orange scrolls, white edits */
        jim_unit units[8];
        const unsigned modules = setting_modules(units, 8u);
        jim_ui_row rows[SETTINGS + 8] = {
            { "screen timeout", timeout_names[os.timeout], { 0, 0, 0 } },
            { "force simple synth view", os.force_simple ? "on" : "off", { 0, 0, 0 } },
            { "usb out", os.usb_out_module ? os.usb_out_module->name : "master", { 0, 0, 0 } },
            { "storage", "", { 0, 0, 0 } },
            { "utilities", "", { 0, 0, 0 } },
        };
        for (unsigned i = 0; i < modules; i++) { /* a module's row opens its settings beside it */
            rows[SETTINGS + i] = (jim_ui_row){ jim_os_slot_module(units[i], 0)->name, "", { 0, 0, 0 } };
        }
        const int count = SETTINGS + (int)modules;
        os.setting = os.setting < count ? os.setting : count - 1;
        jim_fill(c, 0, 0, os.width, os.height, JIM_BLACK);
        if (os.setting >= SETTINGS) {
            /* a module's row: the rows on the left, its settings beside them, each "name: choice" (the owner,
             * 2026-12-04: hover over tape and the second column shows its settings) */
            const jim_unit unit = units[os.setting - SETTINGS];
            const jim_module *m = jim_os_slot_module(unit, 0);
            const void *st = jim_audio_slot_state(unit, 0);
            const unsigned n = settings_of(m);
            static char lines[JIM_SETTINGS_MAX][JIM_UI_VALUE_MAX] MAIN_LOOP_DATA; /* drawing only: SDRAM on the unit */
            const char *left[SETTINGS + 8], *right[JIM_SETTINGS_MAX];
            uint8_t marks[JIM_SETTINGS_MAX];
            for (int i = 0; i < count; i++) {
                left[i] = rows[i].name;
            }
            for (unsigned i = 0; i < n; i++) {
                const uint32_t raw = st ? jim_module_call_setting(m, st, i) : 0u;
                const uint32_t v = raw & ~(JIM_SETTING_BUSY | JIM_SETTING_ACTION);
                const unsigned k = choices_of(m->settings[i].choices);
                marks[i] = (uint8_t)((raw & JIM_SETTING_BUSY ? JIM_UI_MARK_BUSY : 0u) | /* at work: the kit's spinner */
                                     (raw & JIM_SETTING_ACTION ? JIM_UI_MARK_CLICK(JIM_ENCODER_3) : 0u)); /* white does it */
                jim_str_copy(lines[i], JIM_UI_VALUE_MAX, m->settings[i].name);
                jim_str_append(lines[i], JIM_UI_VALUE_MAX, ": ");
                jim_str_append(lines[i], JIM_UI_VALUE_MAX, v < k ? m->settings[i].choices[v] : "?");
                right[i] = lines[i];
            }
            os.setting_row2 = (uint8_t)(os.setting_row2 < n ? os.setting_row2 : 0u);
            const jim_ui_column l = { left, 0, count, os.setting };
            const jim_ui_column r = { right, marks, (int)n, os.setting_row2 };
            jim_ui_columns(c, &l, &r, os.setting_col);
            jim_ui_bar(c, "settings", m->name, (int)jim_signal_get(JIM_SIGNAL_BATTERY), bar_power(), os.setting_col, 0);
            if (os.help) {
                static char title[JIM_UI_VALUE_MAX] MAIN_LOOP_DATA;
                jim_str_copy(title, sizeof title, "settings / ");
                jim_str_append(title, sizeof title, m->name);
                jim_ui_hint hints[5];
                int h = 0;
                if (os.setting_col) {
                    hints[h++] = jim_ui_enc_hint(JIM_ENCODER_1, 1, "back", 0);
                    hints[h++] = jim_ui_enc_hint(JIM_ENCODER_3, 0, "change it", 0);
                    hints[h++] = jim_ui_enc_hint(JIM_ENCODER_3, 1, "do it (an action)", 0);
                    hints[h++] = jim_ui_enc_hint(JIM_ENCODER_4, 0, "scroll list", 0);
                } else {
                    hints[h++] = jim_ui_enc_hint(JIM_ENCODER_4, 0, "scroll list", 0);
                    hints[h++] = jim_ui_enc_hint(JIM_ENCODER_4, 1, "its settings", 0);
                }
                    jim_ui_hints(c, title, hints, h, 0);
            }
            return 1;
        }
        os.setting_col = 0;
        jim_ui_list(c, rows, count, os.setting);
        jim_ui_bar(c, "settings", "page 1", (int)jim_signal_get(JIM_SIGNAL_BATTERY), bar_power(), 0, 0); /* the top: nothing to go back to */
        if (os.help) { /* the help conventions: blue, then orange; what orange does depends on the row */
            static char title[JIM_UI_VALUE_MAX] MAIN_LOOP_DATA; /* drawing only: SDRAM on the unit */
            jim_str_copy(title, sizeof title, "settings / ");
            jim_str_append(title, sizeof title, rows[os.setting].name);
            jim_ui_hint hints[4]; /* left to right: white's turn, orange's turn, orange's click; then how to leave */
            int n = 0;
            const int opens = os.setting == ROW_UTILITIES || os.setting == ROW_STORAGE;
            if (!opens) {
                hints[n++] = jim_ui_enc_hint(JIM_ENCODER_3, 0, "change it", 0);
            }
            hints[n++] = jim_ui_enc_hint(JIM_ENCODER_4, 0, "scroll list", 0);
            if (opens) {
                hints[n++] = jim_ui_enc_hint(JIM_ENCODER_4, 1, "open it", 0);
            }
            jim_ui_hints(c, title, hints, n, 0);
        }
        return 1;
    }
    if (os.crash_lines) {
        const char *lines[JIM_OS_CRASH_LINES];
        for (int i = 0; i < os.crash_lines; i++) {
            lines[i] = os.crash[i];
        }
        jim_fill(c, 0, 0, os.width, os.height, JIM_BLACK);
        jim_ui_help(c, os.crash_stopped ? "module stopped" : "last run crashed", lines, os.crash_lines);
        jim_ui_bar(c, os.crash_stopped ? "stopped" : "crashed", "any key: carry on", -1, -1, 0, 0);
        jim_ui_note("crash", os.crash[0], 0, 0, 0, 0);
        return 1;
    }
    return 0;
}

/* The mode's pages that are not a module's: the browser, the lists, the empty states. Out of line as the system
 * pages are (E200). 1 if one was drawn. */
static int __attribute__((noinline)) draw_mode_page(const jim_canvas *c)
{
    jim_fill(c, 0, 0, os.width, os.height, JIM_BLACK);
    if (jim_browser_is_open()) { /* The sound browser's page */
        jim_browser_draw(c, mode_names[os.mode], (int)jim_signal_get(JIM_SIGNAL_BATTERY), bar_power(), os.help, os.help_scroll);
        return 1;
    }
    if (jim_album_name_is_open() && os.over == OVER_ALBUM) { /* E360: the album's name, asked by its recorder */
        jim_album_name_draw(c, (int)jim_signal_get(JIM_SIGNAL_BATTERY), bar_power(), os.help,
                            os.help_scroll);
        return 1;
    }
    if (os.over == OVER_STYLE && !mode_module(os.mode)) { /* E283: no expression here, or none installed */
        draw_no_style(c);
        return 1;
    }
    if (os.over == OVER_NOTE_LIST) {
        draw_note_list(c);
        return 1;
    }
    if (IS_SLOT_LIST(os.over)) {
        draw_slot_list(c);
        return 1;
    }
    if ((os.over == OVER_MASTER && !jim_os_slot_module(JIM_UNIT_MASTER, 0) && kind_installed(JIM_MODULE_MASTER)) ||
        (os.over == OVER_TEMPO && !jim_os_slot_module(JIM_UNIT_CLOCK, 0) && kind_installed(JIM_MODULE_CLOCK))) {
        draw_none_chosen(c); /* E300, E336: some installed, none chosen */
        return 1;
    }
    if (os.over == OVER_NOTE && !jim_os_slot_module(mode_channel(os.mode), JIM_NOTE_PLACE) &&
        !kind_installed(JIM_MODULE_NOTE)) {
        jim_ui_bar(c, over_names[os.over], "none", (int)jim_signal_get(JIM_SIGNAL_BATTERY),
                   bar_power(), 0, 0);
        draw_none_installed(c, "no sequencers installed"); /* ADR 0018: nothing to turn on */
        return 1;
    }
    if (os.over == OVER_NOTE && !jim_os_note_is_on(mode_channel(os.mode))) { /* the owner: the feature off */
        jim_ui_bar(c, over_names[os.over], "off", (int)jim_signal_get(JIM_SIGNAL_BATTERY), bar_power(), 0, 0);
        const jim_ui_hint off[] = { jim_ui_key_hint(JIM_UI_KEY_SEQ, "turn it on", "sequencers") };
        jim_ui_empty(c, "sequencer off", off, 1);
        if (os.help) {
            jim_ui_hint hints[2] = { jim_ui_key_hint(JIM_UI_KEY_SEQ, "on, off", "sequencers"),
                                     jim_ui_note_hint("the keyboard plays the sound") };
            over_help(c, "sequencer", hints, 2);
        }
        return 1;
    }
    if (jim_modules_none()) { /* ADR 0018: zero modules is a JimOS that runs: it says so, and how to add them */
        jim_ui_bar(c, mode_names[os.mode], "no modules", (int)jim_signal_get(JIM_SIGNAL_BATTERY),
                   bar_power(), 0,
                   (int32_t)(os.now_ms - os.notice_until) < 0 ? os.notice : 0);
        draw_none_installed(c, "no modules installed");
        return 1;
    }
    return 0;
}

static void draw_scene(const jim_canvas *c)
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
        jim_ui_bar(c, "battery", "", (int)jim_signal_get(JIM_SIGNAL_BATTERY), bar_power(), 0, 0);
        return;
    }
    if (os.splash) {
        const uint32_t ms = os.now_ms - os.splash_from;
        os.splash_drawn = ms;
        jim_splash_draw(c, ms, ms >= JIM_SPLASH_ANIMATION_MS);
        return;
    }
    if (os.asleep) {
        jim_fill(c, 0, 0, os.width, os.height, JIM_BLACK);
        jim_ui_logo(c, os.logo_x, os.logo_y, jim_ui_encoder_colour((jim_encoder)os.colour));
        jim_ui_note("screensaver", saver_logo, os.logo_x, os.logo_y, JIM_UI_LOGO_W, JIM_UI_LOGO_H);
        return;
    }
    if (undo.list) { /* issue #127: shift + stop held, over everything */
        draw_undo_list(c);
        return;
    }
    if (disk.on) { /* disk mode's page: nothing else until it's left */
        jim_fill(c, 0, 0, os.width, os.height, JIM_BLACK);
        jim_disk_page_draw(c, &disk.info, disk.asked);
        jim_ui_bar(c, "settings", "disk mode", (int)jim_signal_get(JIM_SIGNAL_BATTERY), bar_power(), 0, 0);
        if (os.help) {
            jim_ui_hint hints[6];
            const int n = jim_disk_page_hints(&disk.info, hints, 6);
            jim_ui_hints(c, "disk mode", hints, n, 0);
        }
        return;
    }
    page_now();
    if (pg.loose && pg.module->draw && !os.help) { /* every row is its draw()'s: no fill, no bar under it (E281) */
        jim_module_call_draw(pg.module, pg.state, c);
        return;
    }
    if (pg.loose) { /* over everything: none of the shell's own pages */
        jim_fill(c, 0, 0, os.width, os.height, JIM_BLACK);
    } else if (draw_system_page(c) || draw_mode_page(c)) {
        return;
    }
    const jim_module *module = pg.module;
    const jim_unit unit = pg.unit;
    const int listing = !module && has_effects(os.mode) && os.view != VIEW_PAGE;
    const int stack = listing ? page_stack(os.mode) : pg.stack;
    char place[JIM_UI_VALUE_MAX];
    if (listing) {
        jim_str_copy(place, sizeof place, os.view == VIEW_ADD ? stack_names[stack].add_title : stack_names[stack].many);
    } else if (stack >= 0 && !module) {
        jim_str_copy(place, sizeof place, stack_names[stack].empty);
    } else if (stack >= 0) { /* ADR 0008: which effect (or modulator) of how many, and its share of the audio time */
        const unsigned shown = pg.place;
        char n[12];
        jim_decimal(n, (int32_t)stack_shown(stack, unit) + 1);
        jim_str_copy(place, sizeof place, n);
        jim_str_append(place, sizeof place, "/");
        jim_decimal(n, (int32_t)stack_count(stack, unit));
        jim_str_append(place, sizeof place, n);
        jim_str_append(place, sizeof place, " ");
        jim_str_append(place, sizeof place, module->name);
        const uint32_t cpu = jim_os_cpu(unit, shown);
        if (jim_os_is_off(unit, shown)) {
            jim_str_append(place, sizeof place, " off"); /* the player's: white's click */
        } else if (jim_os_bypassed(unit, shown)) {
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
    } else if (os.over == OVER_STYLE) { /* E283: the channel's expression: "synth / voice" */
        jim_str_copy(place, sizeof place, module->name);
    } else {
        jim_str_copy(place, sizeof place, module ? module->name : "");
        /* "gears: bass", "3 gears: bass" (the sound's number when it isn't 1) */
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
    jim_ui_bar(c, pg.where, place, (int)jim_signal_get(JIM_SIGNAL_BATTERY), bar_power(), listing || pg.loose,
               (int32_t)(os.now_ms - os.notice_until) < 0 ? os.notice
               : input_now().monitor || jim_audio_hears_input(module) ? source_name() /* heard, or sampled */
                                                            : 0);
    if (listing) {
        draw_stack_list(c, stack, unit);
        return;
    }
    if (!module && stack < 0) { /* ADR 0018: nothing installed for this place (the mode's, or the page over it) */
        static const char *const none[MODE_COUNT] = { "no synths installed", "no drums installed", "no tape installed",
                                                      "no mixer installed" };
        draw_none_installed(c, os.over == OVER_TEMPO   ? "no clock installed"
                               : os.over == OVER_INPUT ? "no inputs installed"
                               : os.over == OVER_ALBUM ? "no recorder installed"
                               : os.over == OVER_MASTER ? "no masters installed"
                                                           : none[os.mode]);
        return;
    }
    if (stack >= 0 && !module && !kind_installed(stack == STACK_EFFECTS ? JIM_MODULE_EFFECT : JIM_MODULE_MODULATOR)) {
        draw_none_installed(c, stack_names[stack].none); /* ADR 0018: an empty chain with nothing to add to it */
        return;
    }
    if (stack >= 0 && !module) { /* E100: an empty chain */
        /* E104 (the owner): an empty state: "no effects" in the middle and, above key 3, shift + 3 for the effects
         * list, the only way to add one; the modulators' the same, above key 4 (the owner, 2026-12-03) */
        const jim_ui_hint empty[] = { jim_ui_key_hint((jim_ui_key)stack_names[stack].key, 0,
                                                      stack_names[stack].list_hint) };
        jim_ui_empty(c, stack_names[stack].empty, empty, 1);
        jim_ui_note(stack_names[stack].many, stack_names[stack].empty, 0, 0, 0, 0);
        if (os.help) {
            static char title[JIM_UI_VALUE_MAX] MAIN_LOOP_DATA; /* drawing only: SDRAM on the unit */
            jim_str_copy(title, sizeof title, mode_names[os.mode]);
            jim_str_append(title, sizeof title, " / ");
            jim_str_append(title, sizeof title, stack_names[stack].empty);
            jim_ui_hint hints[4]; /* the owner: nothing is added from here, only from the effects list */
            jim_ui_hints(c, title, hints, shell_t_hints(hints, 0, 4), os.help_scroll);
        }
        return;
    }
    if (os.help) {
        /* E104: help covers the page: the module's own screen isn't drawn under it (the EQ's took 5 ms a frame, and
         * help's icons draw 30 frames a second) */
    } else if (module->draw && !(os.force_simple && module->kind == JIM_MODULE_SYNTH)) {
        jim_module_call_draw(module, pg.state, c); /* M4.2: the module's own screen (ADR 0007) */
    } else {
        draw_blocks(c, stack);
    }
    static const jim_module *origin_of MAIN_LOOP_DATA; /* issue #104: whose `origin` line is read, while help is up */
    static char origin[JIM_UI_VALUE_MAX + 24] MAIN_LOOP_DATA;
    if (!os.help) {
        origin_of = 0; /* read again at the next opening: an install may have changed it */
    }
    if (os.help) { /* the help conventions (issue #30): the module's controls, then its notes */
        static jim_ui_hint hints[40] MAIN_LOOP_DATA; /* not on the stack: a module's draw() runs in this function's
                                                      * frame too (E170), on the unit's 4 KB stack */
        const jim_controls k = controls_of(module, pg.state);
        int n = module_hints(&k, hints, 37);
        if (origin_of != module) { /* its version and where its file came from: read once, as help opens */
            jim_os_module_origin(module, origin, (int)sizeof origin);
            origin_of = module;
        }
        if (origin[0]) {
            hints[n++] = jim_ui_note_hint(origin);
        }
        for (int i = 0; stack == STACK_MODS && i < n; i++) { /* a modulator's white and orange: the host's target */
            if (hints[i].encoder >= JIM_ENCODER_3 && !hints[i].press && !hints[i].text) {
                hints[i].text = hints[i].encoder == JIM_ENCODER_3 ? "target" : "its parameter";
            }
        }
        if (pg.t_keys) {
            n = shell_t_hints(hints, n, 40);
        }
        static char title[JIM_UI_VALUE_MAX] MAIN_LOOP_DATA; /* drawing only: SDRAM on the unit */
        jim_str_copy(title, sizeof title, pg.where);
        jim_str_append(title, sizeof title, " / ");
        jim_str_append(title, sizeof title, module->name);
        jim_ui_hints(c, title, hints, n, os.help_scroll);
    }
}

/* E179: locked to the screen's refresh where the platform has one (docs/architecture.md, principle 7): a frame every
 * `lock.every` refreshes (1: 60 a second, 2: 30, 3: 20...), so each frame is shown for the same whole number of
 * refreshes, frame after frame: even motion, never a ragged rate. Up a step at once when drawing took more than its
 * refreshes; down a step only after a second of frames that would fit in one refresh fewer with a tenth to spare, so
 * the rate doesn't flicker between two. The rest of the main loop (storage, USB) runs between frames. */
#define LOCK_MAX 6u /* 10 a second: FRAME_MS_MAX */
static struct {
    uint32_t every, under, last;
    uint32_t wall_sum, walls, wall_max, wall_span; /* E180: the frames' wall times, logged every 10 s */
} lock = { 1u, 0u, 0u, 0u, 0u, 0u, 0u };

static void lock_paced(uint32_t us, uint32_t period_us)
{
    uint32_t want = (us + period_us - 1u) / period_us;
    want = want < 1u ? 1u : want > LOCK_MAX ? LOCK_MAX : want;
    const uint32_t was = lock.every;
    lock.wall_sum += us;
    lock.walls++;
    lock.wall_max = us > lock.wall_max ? us : lock.wall_max;
    lock.wall_span += lock.every * period_us;
    if (lock.wall_span >= 10000000u) { /* E180: what the lock decides by: the frame's whole time, a millisecond in */
        char line[80], n[12];
        jim_str_copy(line, sizeof line, "frame wall us mean ");
        jim_decimal(n, (int32_t)(lock.wall_sum / lock.walls));
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, " max ");
        jim_decimal(n, (int32_t)lock.wall_max);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, ", frames a second ");
        jim_decimal(n, (int32_t)((1000000u / period_us + lock.every / 2u) / lock.every));
        jim_str_append(line, sizeof line, n);
        jim_hal_log(JIM_LOG_INFO, "os", line);
        lock.wall_sum = lock.walls = lock.wall_max = lock.wall_span = 0;
    }
    if (want > lock.every) {
        lock.every = want;
        lock.under = 0;
    } else if (lock.every > 1u && us * 10u < (lock.every - 1u) * period_us * 9u) {
        if (++lock.under * lock.every * period_us >= 1000000u) { /* a second of frames under: a step down */
            lock.every--;
            lock.under = 0;
        }
    } else {
        lock.under = 0;
    }
    if (lock.every != was) {
        char line[64], n[12];
        jim_str_copy(line, sizeof line, "frames a second: ");
        jim_decimal(n, (int32_t)((1000000u / period_us + lock.every / 2u) / lock.every));
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, ", drawing took us ");
        jim_decimal(n, (int32_t)us);
        jim_str_append(line, sizeof line, n);
        jim_hal_log(JIM_LOG_INFO, "os", line);
    }
}

/* E89: the frame clock follows what a present cost (microseconds; 0 where the platform doesn't say). */
static void paced(uint32_t us)
{
    uint32_t period_us;
    (void)jim_hal_refreshes(&period_us);
    if (period_us) {
        return; /* E179: locked to the refresh, by the frame's whole time (jim_os_tick) */
    }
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
    os.module_shown = mode_module(os.mode); /* this frame is its page (jim_os_tick: a change under it draws again) */
    paced(jim_hal_present());
    os.animated = jim_ui_animated(); /* E104: it drew icons: they move, so the next frame comes too */
    os.bolt = jim_ui_bolt_moves() ? 1 + (int)(os.now_ms / JIM_UI_BOLT_MS & 0xFFFFu) : 0;
    os.frames++;
    os.dirty = 0;
}

void jim_os_start(int width, int height, jim_rect safe, uint32_t now_ms)
{
    (void)now_ms;
    os.width = width;
    os.height = height;
    jim_ui_set_safe(safe);
    jim_ui_set_screen(width, height); /* the safe-area finder measures against it */
    os.mode = MODE_MULTITRACK; /* the owner (2026-12-09): "land on tape every time at start up" (or its empty page) */
    for (int m = 0; m < MODE_COUNT; m++) {
        os.page[m] = PAGE_SOURCE;
    }
    for (unsigned u = 0; u < JIM_UNITS; u++) {
        os.shown[STACK_EFFECTS][u] = os.shown[STACK_MODS][u] = 0;
        for (unsigned k = 0; k < JIM_MODS_MAX; k++) {
            os.mod_order[u][k] = (uint8_t)k;
        }
    }
    os.row = 0;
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
    os.style_pending = os.style_waiting = 0; /* E283: the expressions are the core's state, at their start there */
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
    os.splash = os.splash_wanted;
    os.splash_from = now_ms;
    os.splash_drawn = 0;
    jim_signals_init(); /* ADR 0017: what the OS shows and acts on, and what a change does */
    jim_history_clear(); /* issue #127: the undo's, empty at start */
    jim_history_on_drop(step_dropped);
    jim_signal_effect(JIM_SIGNAL_INPUT_ROUTE, input_route_effect); /* E212 */
    jim_signal_effect(JIM_SIGNAL_JACKS, output_jack_effect);
    jim_signal_effect(JIM_SIGNAL_SPEAKER, speaker_effect);
    jim_signal_set(JIM_SIGNAL_BATTERY, jim_hal_battery_percent());
    jim_signal_set(JIM_SIGNAL_CHARGING, charging_shown());
    os.load = jim_os_cpu_metered() ? (int)jim_os_cpu_total() : -1;
    jim_signal_set(JIM_SIGNAL_LOAD_SHOWN, shown_load(os.load));
    os.signals_seen = jim_signals_revision();
    os.next_battery = now_ms + 1000u;
    os.help = 0;
    os.shift = 0;
    os.utility = 0;
    os.utilities = 0;
    os.settings = 0;
    storage.open = 0;
    disk.on = 0;
    os.setting = 0;
    os.timeout = TIMEOUT_START;
    os.force_simple = 0;
    os.usb_out_module = 0;
    (void)jim_os_usb_out(JIM_UNITS, 0); /* issue #124: the master at start */
    os.frames = 0;
    os.input_choice = 0;
    jim_services_init(now_ms); /* ADR 0020 */
    (void)use_source(source_in_place()); /* E212: an input in use from the start */
    jim_hal_log(JIM_LOG_INFO, "os", "JimOS " JIM_OS_VERSION " started");
    present();
}

/* E283: the row asked for, to the reducer; 0, or -1 (no room: again next pass). */
static int style_post(unsigned ch)
{
    os.style_serial[ch] = jim_service_expression[ch].serial;
    return jim_audio_expression_all(ch, os.style_asked[ch],
                                    ch ? JIM_EXPRESSION_DRUM_SETTINGS : JIM_EXPRESSION_SYNTH_SETTINGS,
                                    ch ? 0 : &os.shapes_asked);
}

/* The keyboard: f3 (the lowest key) is MIDI 53. */
#define LOWEST_NOTE 53
#define OCTAVES 3   /* the arrows move the keyboard -3..+3 octaves (the owner, 2026-12-03): f3 + 3 octaves' top is 112 */
#define DRUM_NOTE 36 /* E98: the drum slot's key 0 (jim/engines/drumsynth.h's JIM_DRUMSYNTH_NOTE_BASE) */
/* The unit's keys have no velocity: each note is at 100, to the instrument and to USB MIDI (the owner, 2026-12-12; E294
 * had made it 127 on 2026-12-09), leaving room above for a played velocity. */
#define KEY_VELOCITY 100u

static void send_param(jim_unit unit, unsigned place, int e)
{
    const uint16_t *values = jim_audio_values(unit, place);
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
/* The bytes of the files directly in `dir` (jim_store_list: on the unit a few ms a directory). */
static uint32_t dir_bytes(const char *dir)
{
    char name[JIM_STORE_NAME_MAX + 1u];
    uint32_t sum = 0, bytes;
    for (unsigned i = 0; jim_store_list(dir, i, name, &bytes) == 0; i++) {
        sum += bytes;
    }
    return sum;
}

/* JimOS's files by kind: the samples, the presets (sounds/<synth|drum>/<module id>/, for each instrument), the album,
 * the setup. Anything else the store holds is the page's "other". */
static void storage_walk(void)
{
    jim_storage_use *u = &storage.use;
    u->samples = dir_bytes(JIM_SAMPLES_DIR);
    u->album = dir_bytes(JIM_ALBUM_DIR);
    u->setup = dir_bytes("live");
    u->sounds = 0;
    for (int ch = 0; ch < 2; ch++) {
        const jim_unit channel = ch ? JIM_UNIT_DRUM : JIM_UNIT_SYNTH;
        const jim_module *const *list;
        const unsigned n = jim_os_instruments(channel, &list);
        for (unsigned i = 0; i < n; i++) {
            char dir[JIM_STORE_PATH_MAX + 1u];
            jim_str_copy(dir, (int)sizeof dir, ch ? "sounds/drum/" : "sounds/synth/");
            jim_str_append(dir, (int)sizeof dir, list[i]->id);
            u->sounds += dir_bytes(dir);
        }
    }
}

/* The storage page's numbers from the platform (cheap: asked every STORAGE_POLL_MS while the page is open), the
 * store walked again when asked and once the storage is ready; redrawn if they changed. */
static void storage_refresh(int walk)
{
    jim_storage_info info;
    const int have = jim_hal_storage_info(&info) == 0;
    if (walk || (have && info.ready && storage.view.state != JIM_STORAGE_READY)) {
        storage_walk();
    }
    jim_storage_view *v = &storage.fresh;
    jim_storage_view_of(have ? &info : 0, &storage.use, v);
    const uint8_t *a = (const uint8_t *)v, *b = (const uint8_t *)&storage.view;
    int same = 1;
    for (unsigned i = 0; i < sizeof *v; i++) {
        same &= a[i] == b[i];
    }
    if (!same) {
        storage.view = *v;
        os.dirty = 1;
    }
    storage.next = os.now_ms + STORAGE_POLL_MS;
}

/* ---- utilities (the owner, 2026-12-07): modules about the unit itself, in settings ---- */

/* A utility opens: its state fresh (zeroed, init), its values where its parameters start, as any module put in a
 * place. */
static void open_utility(const jim_module *m)
{
    if (m->state_size > UTILITY_STATE_MAX || m->state_align > 32u) {
        jim_hal_log(JIM_LOG_WARN, "utilities", "refused: its state is too big");
        return;
    }
    if (jim_isolate_has_memory(m)) {
        utility_state = jim_isolate_state(m, m->state_size ? m->state_size : 4u, m->state_align); /* zeroed */
        if (!utility_state) {
            jim_hal_log(JIM_LOG_WARN, "utilities", "refused: no memory of its own left for its state");
            return;
        }
    } else {
        utility_state = utility_own;
        for (uint32_t i = 0; i < m->state_size; i++) {
            utility_own[i] = 0;
        }
    }
    jim_module_config config;
    jim_audio_utility_config(&config);
    config.log = jim_log_given(m); /* ADR 0020: the log service, if it declared "log" */
    jim_services_config(m, &config); /* and the other services it declared */
    jim_isolate_config(m, &config); /* E288: an isolated utility asks and logs through its call's queue */
    jim_ui_set_time(os.now_ms);
    jim_module_call_init(m, utility_state, &config);
    os.utility = m;
    jim_audio_starting_values(m, utility_values);
    page_now();
    for (int p = 0; p < (int)JIM_PARAM_COUNT; p++) { /* it starts where its screen does */
        if (m->params[p].name && !(m->endless & (1u << p))) {
            page_param(p);
        }
    }
    const jim_event shown = { 0, JIM_EVENT_SHOWN, 0, 0, 0, 1 };
    page_send(&shown);
    char line[JIM_UI_VALUE_MAX];
    jim_str_copy(line, sizeof line, "open ");
    jim_str_append(line, sizeof line, m->name);
    jim_hal_log(JIM_LOG_INFO, "utilities", line);
}

static void close_utility(void)
{
    if (!os.utility) {
        return;
    }
    const jim_event gone = { 0, JIM_EVENT_SHOWN, 0, 0, 0, 0 };
    jim_module_call_event(os.utility, utility_state, &gone);
    os.utility = 0;
    if (utility_state != (void *)utility_own) {
        (void)jim_isolate_free(utility_state); /* E288: an isolated utility's own memory back */
    }
    utility_state = utility_own;
    jim_hal_log(JIM_LOG_INFO, "utilities", "closed");
}

JIM_COLD void jim_os_say(const char *first, const char *second)
{
    jim_str_copy(os.notice, sizeof os.notice, first);
    jim_str_append(os.notice, sizeof os.notice, second ? second : "");
    os.notice_until = os.now_ms + 4000u;
    os.dirty = 1;
}

JIM_COLD void jim_os_redraw(void)
{
    os.dirty = 1;
}

/* Module files (modules.c): `old` replaced by `now` (or gone). Called before `old`'s code can go. */
JIM_COLD void jim_os_module_replaced(const jim_module *old, const jim_module *now)
{
    if (os.utility == old) {
        close_utility(); /* its state was the old one's to read */
    }
    if (os.shown_module == old) {
        os.shown_module = 0; /* the new one is told it's shown at the next pass */
    }
    jim_browser_module_replaced(old, now);
    os.dirty = 1;
}

/* The utilities list: orange scrolls it, an orange click opens one, a blue click goes back to settings' rows. */
static int utilities_input(const jim_input *event)
{
    const jim_module *const *list;
    const int n = (int)jim_audio_catalogue_of(JIM_MODULE_UTILITY, &list);
    if (event->kind == JIM_INPUT_TURN) {
        if (event->id == JIM_ENCODER_4 && n) {
            os.utility_row = jim_ui_scroll(os.utility_row, event->delta, n);
        }
        return 1;
    }
    if (event->id < JIM_KEY_ENC1 || event->id >= JIM_KEY_ENC1 + (int)JIM_ENCODERS) {
        return 0;
    }
    if (event->kind == JIM_INPUT_KEY_DOWN && event->id == JIM_KEY_ENC4 && os.utility_row < n) {
        open_utility(list[os.utility_row]);
    } else if (event->kind == JIM_INPUT_KEY_DOWN && event->id == JIM_KEY_ENC1) {
        os.utilities = 0;
    }
    return 1;
}

/* A SET_SAFE_AREA, applied (the pixels hidden on each side); one leaving too little is refused. */
static void apply_safe_area(int32_t value)
{
    const uint32_t v = (uint32_t)value;
    const jim_rect r = { (int)(v & 0xFFu), (int)((v >> 8) & 0xFFu), os.width - (int)((v >> 16) & 0xFFu),
                         os.height - (int)(v >> 24) };
    if (r.x1 - r.x0 < os.width / 2 || r.y1 - r.y0 < os.height / 2) {
        jim_hal_log(JIM_LOG_WARN, "safe", "refused: it leaves too little of the screen");
        return;
    }
    char line[96], n[12];
    const int edges[4] = { r.x0, r.y0, r.x1 - 1, r.y1 - 1 }, rect[4] = { r.x0, r.y0, r.x1, r.y1 };
    static const char *const names[4] = { "left ", " top ", " right ", " bottom " };
    line[0] = 0;
    for (int i = 0; i < 4; i++) {
        jim_str_append(line, sizeof line, names[i]);
        jim_decimal(n, edges[i]);
        jim_str_append(line, sizeof line, n);
    }
    jim_str_append(line, sizeof line, " rect ");
    for (int i = 0; i < 4; i++) {
        jim_decimal(n, rect[i]);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, i < 3 ? "," : "");
    }
    jim_ui_set_safe(r);
    jim_hal_log(JIM_LOG_INFO, "safe", line); /* E42's line: the safe area until the next start */
    os.dirty = 1;
}

/* The top-level keys (the owner, 2026-12-20): tempo, the four modes, the sequencer, the input (mic) and the album
 * (com). Each works from anywhere: from settings, it leaves them first. */
static int top_key(int key)
{
    return key == JIM_KEY_TEMPO || (key >= JIM_KEY_SYNTH && key <= JIM_KEY_MIXER) || key == JIM_KEY_SEQ ||
           key == JIM_KEY_MIC || key == JIM_KEY_USB;
}

static void leave_settings(void)
{
    close_utility();
    os.utilities = 0;
    os.settings = 0;
    storage.open = 0;
    os.over = OVER_NONE; /* the key opens its page, never closes one left under settings */
    jim_hal_log(JIM_LOG_INFO, "os", "settings closed");
}

static int settings_input(const jim_input *event)
{
    if (os.utility) { /* its page: the encoders, and the keys it asks for; blue's click goes back to the list */
        const int down = event->kind == JIM_INPUT_KEY_DOWN;
        page_now();
        if (event->kind == JIM_INPUT_TURN) {
            page_turn(event);
        } else if (event->id < JIM_KEY_ENC1 || event->id >= JIM_KEY_ENC1 + (int)JIM_ENCODERS) {
            return !os.help && page_key(module_key((jim_key)event->id), down); /* the rest: the shell's */
        } else if (down && event->id == JIM_KEY_ENC1) {
            close_utility();
            os.help = 0;
        } else if (down) {
            page_tap(event->id - JIM_KEY_ENC1);
        }
        return 1;
    }
    if (os.utilities) {
        return utilities_input(event);
    }
    if (storage.open && event->kind == JIM_INPUT_KEY_DOWN && event->id == JIM_KEY_T3) { /* disk mode (guide p. 40) */
        jim_live_save(); /* the setup as it is, before the computer has the files */
        if (jim_song_busy()) { /* E302: the tape's chunks are still on their way to the storage: in a moment */
            jim_hal_log(JIM_LOG_INFO, "settings", "disk mode: the tape is saving");
        } else if (jim_hal_disk_mode(1) == 0) {
            disk.on = 1;
            disk.asked = 0;
            jim_hal_disk_info(&disk.info);
            disk.next = os.now_ms;
            jim_hal_log(JIM_LOG_INFO, "settings", "disk mode");
        } else {
            jim_hal_log(JIM_LOG_WARN, "settings", "disk mode can't start now (the album recording, or the storage)");
        }
        return 1;
    }
    if (storage.open) { /* the storage page: orange scrolls its list, a blue click goes back to settings' */
        if (event->kind == JIM_INPUT_TURN && event->id == JIM_ENCODER_4) {
            storage.row = jim_ui_scroll(storage.row, event->delta, jim_storage_page_rows(&storage.view));
        }
        if (event->kind == JIM_INPUT_KEY_DOWN && event->id == JIM_KEY_ENC1) {
            storage.open = 0;
            jim_hal_log(JIM_LOG_INFO, "settings", "storage closed");
        }
        return event->kind == JIM_INPUT_TURN || event->id == JIM_KEY_ENC1 || event->id == JIM_KEY_ENC4 ||
               event->id == JIM_KEY_ENC2 || event->id == JIM_KEY_ENC3;
    }
    jim_unit units[8];
    const unsigned modules = setting_modules(units, 8u);
    const jim_module *m = os.setting >= SETTINGS && (unsigned)(os.setting - SETTINGS) < modules
                              ? jim_os_slot_module(units[os.setting - SETTINGS], 0) : 0;
    if (!m) {
        os.setting_col = 0;
    }
    if (m && os.setting_col) { /* in a module's settings: orange scrolls them, white changes one, a blue click back */
        const jim_unit unit = units[os.setting - SETTINGS];
        if (event->kind == JIM_INPUT_TURN && event->id == JIM_ENCODER_4) {
            os.setting_row2 = (uint8_t)jim_ui_scroll(os.setting_row2, event->delta, (int)settings_of(m));
        } else if (event->kind == JIM_INPUT_TURN && event->id == JIM_ENCODER_3 && os.setting_row2 < settings_of(m)) {
            const void *st = jim_audio_slot_state(unit, 0);
            const int k = (int)choices_of(m->settings[os.setting_row2].choices);
            const uint32_t now = st ? jim_module_call_setting(m, st, os.setting_row2) & ~(JIM_SETTING_BUSY | JIM_SETTING_ACTION)
                                    : 0u;
            const int v = clamp((int)now + event->delta, 0, k - 1);
            const jim_event ev = { 0, JIM_EVENT_SETTING, 0, 0, os.setting_row2, (q15)v };
            to_module(unit, 0, &ev);
            jim_hal_log(JIM_LOG_INFO, "settings", m->settings[os.setting_row2].choices[v]);
        } else if (event->kind == JIM_INPUT_KEY_DOWN && event->id == JIM_KEY_ENC3 && os.setting_row2 < settings_of(m)) {
            const jim_event ev = { 0, JIM_EVENT_SETTING_PRESS, 0, 0, os.setting_row2, 0 }; /* issue #78: an action */
            to_module(unit, 0, &ev);
            jim_hal_log(JIM_LOG_INFO, "settings", m->settings[os.setting_row2].name);
        } else if (event->kind == JIM_INPUT_KEY_DOWN && event->id == JIM_KEY_ENC1) {
            os.setting_col = 0;
        }
        return event->kind == JIM_INPUT_TURN || (event->id >= JIM_KEY_ENC1 && event->id <= JIM_KEY_ENC4);
    }
    if (event->kind == JIM_INPUT_TURN) {
        if (event->id == JIM_ENCODER_4) { /* the owner, 2026-12-02: orange scrolls every list; white changes the row */
            os.setting = jim_ui_scroll(os.setting, event->delta, SETTINGS + (int)modules);
            os.setting_row2 = 0;
        } else if (event->id == JIM_ENCODER_3 && os.setting == 0) {
            os.timeout = clamp(os.timeout + event->delta, 0, TIMEOUTS - 1);
            jim_hal_log(JIM_LOG_INFO, "settings", timeout_names[os.timeout]);
        } else if (event->id == JIM_ENCODER_3 && os.setting == 1) {
            os.force_simple = event->delta > 0;
            jim_hal_log(JIM_LOG_INFO, "settings", os.force_simple ? "force simple synth view: on"
                                                                    : "force simple synth view: off");
        } else if (event->id == JIM_ENCODER_3 && os.setting == ROW_USB_OUT) {
            usb_out_turn(event->delta);
        }
        return 1; /* every encoder belongs to the page while it is open */
    }
    if (event->id == JIM_KEY_ENC1) {
        return 1; /* the owner: settings' top page has nothing to go back to; a mode key leaves it */
    }
    if (event->kind == JIM_INPUT_KEY_DOWN && event->id == JIM_KEY_ENC4) {
        if (os.setting == ROW_UTILITIES) { /* orange click on a row that opens something: open it */
            os.utilities = 1;
            os.utility_row = 0;
            jim_hal_log(JIM_LOG_INFO, "settings", "utilities");
            return 1;
        }
        if (m) { /* a module's row: into its settings */
            os.setting_col = 1;
            os.setting_row2 = 0;
            return 1;
        }
        if (os.setting == ROW_STORAGE) {
            storage.open = 1;
            storage.view.state = -1; /* whatever it shows now is new */
            storage.row = 0;
            storage_refresh(1);
            jim_hal_log(JIM_LOG_INFO, "settings", "storage");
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

/* ADR 0012: the input as the core's state has it (the source, monitoring): the shell asks, like any module. */
static jim_input_state input_now(void)
{
    jim_input_state in;
    jim_audio_input(&in);
    return in;
}

/* ADR 0017: the input's signals fed from it. Its own frame, out of jim_os_tick's (the stack's worst case runs through
 * that one). */
__attribute__((noinline)) JIM_COLD static void input_signals(void)
{
    /* The input in use is kept as its row of the inputs list (E212), and the list is by name: a module installed
     * or removed may move the row of the input in its place. The state's row follows it. */
    static uint32_t listed_seen MAIN_LOOP_DATA;
    if (listed_seen != jim_audio_listed_generation()) {
        listed_seen = jim_audio_listed_generation();
        const int row = source_in_place();
        if (jim_os_slot_module(JIM_UNIT_INPUT, 0) && row != (int)input_now().source) {
            jim_audio_request(JIM_ACTION_HOST_INPUT_SOURCE, row);
        }
    }
    const jim_input_state in = input_now();
    jim_signal_set(JIM_SIGNAL_INPUT_SOURCE, in.source);
    jim_signal_set(JIM_SIGNAL_INPUT_MONITOR, in.monitor);
    jim_signal_set(JIM_SIGNAL_INPUT_GAIN, (int32_t)((uint32_t)(uint16_t)in.gain_applied |
                                                    (uint32_t)(uint16_t)in.gain_half_db << 16));
    jim_signal_set(JIM_SIGNAL_INPUT_ROUTE, in.route);
}

/* M7: a message for outside (the ring drops the newest when full; E313: counted in the midi service's state). */
static void midi_send(uint8_t status, uint8_t data1, uint8_t data2)
{
    if ((uint8_t)(os.midi_out_head - os.midi_out_tail) >= 32u) {
        jim_services_midi_counted(0, 1);
        return;
    }
    uint8_t *m = os.midi_out[os.midi_out_head & 31u];
    m[0] = status, m[1] = data1, m[2] = data2;
    os.midi_out_head++;
}

int jim_os_midi_out(uint8_t message[3])
{
    if (os.midi_out_head == os.midi_out_tail) {
        /* E313: then what modules asked to send (the midi service's requests, through the reducer) */
        const int got = jim_services_midi_out(message);
        jim_services_midi_counted((uint32_t)got, 0);
        return got;
    }
    const uint8_t *m = os.midi_out[os.midi_out_tail & 31u];
    message[0] = m[0], message[1] = m[1], message[2] = m[2];
    os.midi_out_tail++;
    jim_services_midi_counted(1, 0);
    return 1;
}

/* A MIDI note off for the note MIDI started, wherever it went; `velocity`: its release velocity (E313). */
static void midi_note_off(uint8_t note, uint8_t velocity)
{
    const uint8_t at = os.midi_slot[note];
    if (!at) {
        return;
    }
    const jim_slot slot = (jim_slot)((at & 0x7Fu) - 1u);
    const jim_event ev = { 0, JIM_EVENT_NOTE_OFF, note, velocity, 0, 0 };
    if (at & 0x80u) {
        jim_audio_send_to(slot == JIM_SLOT_DRUM ? JIM_UNIT_DRUM : JIM_UNIT_SYNTH, JIM_NOTE_PLACE, &ev);
    } else {
        jim_audio_send(slot, &ev);
    }
    os.midi_slot[note] = 0;
}

/* E314: the notes with an id (MPE's member channels) that MIDI started: each its own, so the same number may sound
 * twice. Sixteen at most; one more ends the oldest. And the stream's state (mpe.h). Main loop's. */
#define MPE_NOTES 16u
static struct {
    jim_mpe mpe;
    jim_mpe_result result;
    uint8_t ready;
    uint8_t count;
    struct {
        uint8_t note, id, at; /* at: as os.midi_slot's */
    } note[MPE_NOTES];
} midi_in MAIN_LOOP_DATA;

/* Where a note MIDI starts goes now, as os.midi_slot keeps it; the note on sent there. */
JIM_COLD static uint8_t midi_note_start(const jim_event *ev)
{
    const jim_unit channel = keyboard_channel();
    const jim_slot slot = channel == JIM_UNIT_DRUM ? JIM_SLOT_DRUM : JIM_SLOT_SYNTH;
    const int via_effect = jim_os_note_is_on(channel);
    if (via_effect) {
        jim_audio_send_to(channel, JIM_NOTE_PLACE, ev);
    } else {
        jim_audio_send(slot, ev);
    }
    return (uint8_t)((slot + 1u) | (via_effect ? 0x80u : 0u));
}

/* The note off for a note with an id, wherever its note on went; `velocity`: its release velocity. */
JIM_COLD static void midi_id_off(uint8_t note, uint8_t id, uint8_t velocity)
{
    for (unsigned i = 0; i < midi_in.count; i++) {
        if (midi_in.note[i].note != note || midi_in.note[i].id != id) {
            continue;
        }
        const uint8_t at = midi_in.note[i].at;
        const jim_slot slot = (jim_slot)((at & 0x7Fu) - 1u);
        const jim_event ev = { 0, JIM_EVENT_NOTE_OFF, note, velocity, 0, id };
        if (at & 0x80u) {
            jim_audio_send_to(slot == JIM_SLOT_DRUM ? JIM_UNIT_DRUM : JIM_UNIT_SYNTH, JIM_NOTE_PLACE, &ev);
        } else {
            jim_audio_send(slot, &ev);
        }
        for (unsigned k = i + 1u; k < midi_in.count; k++) {
            midi_in.note[k - 1u] = midi_in.note[k];
        }
        midi_in.count--;
        return;
    }
}

/* Every note MIDI started ends (controller 123, standby, a new zone). */
JIM_COLD static void midi_all_off(void)
{
    for (unsigned n = 0; n < 128u; n++) {
        midi_note_off((uint8_t)n, 0);
    }
    while (midi_in.count) {
        midi_id_off(midi_in.note[0].note, midi_in.note[0].id, 0);
    }
}

uint32_t jim_os_midi_now(void)
{
    return jim_service_midi.now;
}

void jim_os_midi(uint8_t status, uint8_t data1, uint8_t data2)
{
    jim_os_midi_at(status, data1, data2, jim_service_midi.now);
}

void jim_os_midi_at(uint8_t status, uint8_t data1, uint8_t data2, uint32_t frame)
{
    if (os.standby || os.splash) {
        return; /* the start screen: as the keyboard, nothing plays yet */
    }
    /* E313: every message, for the modules that read the midi service */
    jim_services_midi_in_at(status, data1, data2, frame);
    if (!midi_in.ready) {
        jim_mpe_init(&midi_in.mpe);
        midi_in.count = 0;
        midi_in.ready = 1;
    }
    /* E314: what the message is to the instrument the keyboard plays (mpe.h): a plain stream's notes and bend as
     * ever, a zone's member channels a note each */
    jim_mpe_result *const got = &midi_in.result;
    jim_mpe_take(&midi_in.mpe, status, data1, data2, got);
    if (got->all_off) {
        midi_all_off();
    }
    if (got->zone_changed) {
        jim_service_midi.mpe = midi_in.mpe.members;
    }
    if (got->note_range >= 0) { /* the notes' own bend range: the expression's, asked for as a page would */
        (void)jim_audio_request(JIM_ACTION_HOST_EXPRESSION,
                                JIM_EXPRESSION_ACTION(0, JIM_VOICE_NOTE_BEND_RANGE, got->note_range * Q15_MAX / 96));
    }
    for (unsigned i = 0; i < got->count; i++) {
        const jim_event *ev = &got->event[i];
        const uint8_t id = JIM_NOTE_ID(ev);
        if (ev->type == JIM_EVENT_NOTE_OFF) {
            if (id) {
                midi_id_off(ev->note, id, ev->velocity);
            } else {
                midi_note_off(ev->note, ev->velocity);
            }
        } else if (ev->type != JIM_EVENT_NOTE_ON) { /* a bend, a note's expression: to the instrument itself */
            jim_audio_send_to(keyboard_channel(), 0, ev);
        } else if (id) {
            midi_id_off(ev->note, id, 0); /* the same note again: the old one ends first */
            if (midi_in.count == MPE_NOTES) {
                midi_id_off(midi_in.note[0].note, midi_in.note[0].id, 0);
            }
            midi_in.note[midi_in.count].note = ev->note;
            midi_in.note[midi_in.count].id = id;
            midi_in.note[midi_in.count++].at = midi_note_start(ev);
        } else {
            midi_note_off(ev->note, 0); /* the same note again: the old one ends first */
            os.midi_slot[ev->note] = midi_note_start(ev);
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
        if (os.rec_held && !os.shift) {
            /* The owner (2026-12-04): rec held, then a key: recording starts with that note and carries on (until
             * stop), as rec + play does but at once. ADR 0012: asked of the state (RECORD), before the note goes, so
             * the note is on the take; the tape, seeing recording asked, records and rolls. */
            jim_audio_request(JIM_ACTION_RECORD, 1); /* already recording: nothing changes */
        }
        os.held[k] = (uint8_t)note;
        os.held_slot[k] = (uint8_t)(drums ? JIM_SLOT_DRUM : JIM_SLOT_SYNTH);
        /* ADR 0009: while the channel's note effect is on, the keyboard plays it (shift in `param`: endless records) */
        os.held_note[k] = (uint8_t)jim_os_note_is_on(keyboard_channel());
        const jim_event ev = { 0, JIM_EVENT_NOTE_ON, (uint8_t)note, KEY_VELOCITY, (uint8_t)(os.shift ? JIM_NOTE_SHIFT : 0), 0 };
        midi_send(0x90u, (uint8_t)note, KEY_VELOCITY); /* M7: for outside (USB MIDI) */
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

/* Back to the page of the mode's stack `s`: the one it shows. */
static void show_stack(int mode, int s)
{
    os.view = VIEW_PAGE;
    os.page[mode] = PAGE_EFFECTS + s; /* the master's too: its T1 is the mixer (ADR 0009) */
}

/* The stacks' keys (ADR 0008; the owner's design, E100; the modulators as the effects, the owner, 2026-12-03), in
 * synth, drum and master modes; 1 if `key` was one of them.
 *   T1: the source. T3: the effect last shown, or the first ("no effects" when there is none); T4 the modulators so.
 *   Shift + T3, shift + T4: the list: a row each in order, then "add new effect" ("add new modulator").
 *   On the list: orange click opens the row, or on "add new" enters what can be added beside it; shift + orange click
 *   asks to delete the row. There: orange click adds it at the end and opens it, blue click goes back.
 *   On the pop-up: orange click deletes, any other key keeps it.
 *   White's click, on a page or a row: that effect or modulator off, or on again. */
static int stack_key(jim_key key, int down)
{
    const int mode = os.mode;
    if (os.settings || !has_effects(mode)) {
        return 0;
    }
    const int encoder = key >= JIM_KEY_ENC1 && key <= JIM_KEY_ENC4;
    if (os.view == VIEW_CONFIRM) { /* every key answers the pop-up */
        const int s = page_stack(mode);
        const jim_unit unit = mode_unit(mode);
        if (down && key != JIM_KEY_SHIFT) {
            if (key == JIM_KEY_ENC4 && !os.shift && os.row < stack_count(s, unit) && stack_remove(s, unit, os.row) == 0) {
                const unsigned left = stack_count(s, unit);
                os.row = os.row > left ? left : os.row;
            }
            os.view = VIEW_LIST;
        }
        return key != JIM_KEY_SHIFT;
    }
    if (key == JIM_KEY_T1 || key == JIM_KEY_T3 || key == JIM_KEY_T4) {
        const int s = key == JIM_KEY_T4 ? STACK_MODS : STACK_EFFECTS;
        if (down) {
            jim_browser_close(); /* T1, T3 and T4 leave the browser */
        }
        if (down && key == JIM_KEY_T1 && os.shift && mode != MODE_MASTER) {
            /* Shift + T1 outside synth and drum (their engines: pages_key,
             * E335): the sound browser */
            os.view = VIEW_PAGE;
            os.page[mode] = PAGE_SOURCE;
            jim_browser_open(mode_unit(mode));
        } else if (down && key != JIM_KEY_T1 && os.shift) { /* the list, on the one shown (or "add new") */
            os.page[mode] = PAGE_EFFECTS + s;
            os.view = VIEW_LIST;
            const jim_unit unit = mode_unit(mode);
            const unsigned count = stack_count(s, unit);
            os.row = count ? stack_shown(s, unit) : 0u;
            os.browse = 0;
        } else if (down && key != JIM_KEY_T1) {
            show_stack(mode, s);
        } else if (down && (mode != MODE_MASTER || jim_os_slot_module(JIM_UNIT_MIXER, 0))) {
            os.view = VIEW_PAGE; /* the source; the mixer key's T1, the mixer (ADR 0009) */
            os.page[mode] = PAGE_SOURCE;
        }
        return 1;
    }
    if (key == JIM_KEY_ENC3 && !os.shift && os.view != VIEW_ADD) {
        /* white's click: the effect or modulator on the page, or the list's row, off or on again (the owner,
         * 2026-12-03); it takes the white tap of a module on a stack's page */
        const int s = page_stack(mode);
        const jim_unit unit = mode_unit(mode);
        const unsigned count = s >= 0 ? stack_count(s, unit) : 0u;
        const unsigned i = os.view == VIEW_PAGE ? stack_shown(s, unit) : os.row;
        if (s < 0 || (os.view == VIEW_PAGE && on_stack(mode) < 0)) {
            return 0;
        }
        if (down && i < count) {
            const unsigned place = stack_place(s, unit, i);
            jim_os_set_off(unit, place, !jim_os_is_off(unit, place));
        }
        return 1;
    }
    if (os.view == VIEW_PAGE || !encoder) {
        return 0; /* the other keys, and a stack's page, as before */
    }
    if (!down) {
        return 1;
    }
    const int s = page_stack(mode);
    const jim_unit unit = mode_unit(mode);
    const unsigned count = stack_count(s, unit);
    if (os.view == VIEW_ADD) {
        if (key == JIM_KEY_ENC4) {
            const jim_module *const *list;
            const unsigned n = stack_catalogue(s, &list);
            if (os.browse < n && stack_add(s, unit, list[os.browse]) == 0) {
                os.shown[s][unit] = (uint8_t)count; /* straight to its page */
                show_stack(mode, s);
            } else if (os.browse < n) { /* refused (the log says why: over budget, no memory, a full chain) */
                jim_str_copy(os.notice, sizeof os.notice, "can't add ");
                jim_str_append(os.notice, sizeof os.notice, list[os.browse]->name);
                os.notice_until = os.now_ms + 4000u;
            }
        } else if (key == JIM_KEY_ENC1) {
            os.view = VIEW_LIST; /* blue click: back to the list */
        }
        return 1;
    }
    /* the list */
    if (key == JIM_KEY_ENC1) { /* blue click: back to the one shown */
        show_stack(mode, s);
    } else if (key == JIM_KEY_ENC4 && os.row > count) { /* E357: a send's row: its page (shift: choose its effect) */
        send_open((int)(os.row - count - 1u), os.shift);
    } else if (key == JIM_KEY_ENC4 && os.shift) {
        if (os.row < count) {
            os.view = VIEW_CONFIRM;
        }
    } else if (key == JIM_KEY_ENC4) {
        if (os.row >= count) {
            os.view = VIEW_ADD; /* into what can be added */
        } else {
            os.shown[s][unit] = (uint8_t)os.row;
            show_stack(mode, s);
        }
    }
    return 1;
}

/* ADR 0009's pages over a mode; 1 if `key` was theirs.
 *   T2 (synth, drum): the channel's expression, the page of the expression module at its place (E283; shift: the
 *   expressions installed); for an instrument that doesn't declare "expression", a page saying so.
 *   The sequencer key (synth, drum): the channel's note effect on, and its page; on, from another page: its page; on
 *   its page: off (the owner, 2026-12-07). Shift + it, or
 *   it with none chosen: the list. On the list: orange click plays the row's, blue click goes back. From tape or mixer
 *   mode: the sequencer of the instrument the keyboard plays, its page, on or off as it is (the owner, 2026-12-04).
 *   The tempo key: the clock's page; again: leaves it (unless its module takes it: tap tempo).
 *   The COM key: the recorder's page (album); again: leaves it. Shift + COM is reserved.
 *   T1 and T3 leave a page for the mode's own. */
static int pages_key(jim_key key, int down)
{
    if (os.settings || os.help) {
        return 0;
    }
    const int channel_mode = os.mode == MODE_SYNTH || os.mode == MODE_DRUM;
    const jim_unit ch = mode_channel(os.mode);
    if (os.over == OVER_NOTE_LIST && key >= JIM_KEY_ENC1 && key <= JIM_KEY_ENC4) {
        if (down && key == JIM_KEY_ENC4) {
            const jim_module *const *list;
            const unsigned n = note_effects(&list);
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
        if (down && os.shift && os.mode == MODE_MASTER) { /* E280: shift + T1 in mixer mode, the mixers */
            open_slot_list(OVER_MIXER_LIST);
            return 1;
        }
        if (down && os.shift && channel_mode) { /* E335: shift + T1 in synth and drum mode, the channel's engines */
            open_slot_list(OVER_ENGINE_LIST);
            return 1;
        }
        /* fallthrough */
    case JIM_KEY_T3:
        if (down && !os.shift && SEND_PAGE(os.over) >= 0) { /* E357: from a send's page, back to the list's row */
            send_row_back(SEND_PAGE(os.over));
            return 1;
        }
        /* fallthrough */
    case JIM_KEY_T4:
        if (down && os.over) {
            os.over = OVER_NONE; /* and the effects keys go on to show the mode's page */
        }
        return 0;
    case JIM_KEY_T2: {
        if (os.mode == MODE_MASTER) { /* E300: the mixer key's T2, the master module; shift: which, or none */
            if (down && os.shift) {
                open_slot_list(OVER_MASTER_LIST);
            } else if (down) {
                jim_browser_close();
                os.view = VIEW_PAGE;
                os.over = OVER_MASTER; /* none there: "no masters installed", or "none chosen" */
            }
            return 1;
        }
        /* E283: the channel's expression: the page of the module at its place (or why there is none); shift: the
         * expressions to choose from */
        if (down && channel_mode && os.shift && uses_style(ch)) {
            open_slot_list(OVER_STYLE_LIST);
        } else if (down && channel_mode && !os.shift && jim_os_slot_module(ch, 0)) {
            jim_browser_close();
            os.view = VIEW_PAGE;
            os.over = OVER_STYLE;
        }
        return channel_mode;
    }
    case JIM_KEY_SEQ:
        if (down) {
            /* the owner (2026-12-03, 12-04): from tape or mixer, the sequencer of the instrument the keyboard plays (not
             * the one seen last), its page as it is, on or off; in synth or drum mode, that channel's */
            if (!channel_mode) {
                switch_mode(keyboard_channel() == JIM_UNIT_DRUM ? MODE_DRUM : MODE_SYNTH);
            }
            const jim_unit c = mode_channel(os.mode);
            jim_browser_close();
            os.view = VIEW_PAGE;
            const jim_module *const *list;
            const unsigned n = note_effects(&list);
            if (os.shift) { /* shift + it: which sequencer (the list) */
                os.note_row = 0;
                for (unsigned i = 0; i < n; i++) {
                    os.note_row = list[i] == jim_os_slot_module(c, JIM_NOTE_PLACE) ? i : os.note_row;
                }
                os.over = OVER_NOTE_LIST;
            } else if (!jim_os_slot_module(c, JIM_NOTE_PLACE)) { /* none chosen yet: the first, on */
                if (!n || jim_os_put(c, JIM_NOTE_PLACE, list[0]) == 0) {
                    os.over = OVER_NOTE; /* none installed: "no sequencers installed" */
                }
            } else if (!channel_mode) { /* come from elsewhere: just its page */
                os.over = OVER_NOTE;
            } else { /* the owner (2026-12-07): on, from another page, it opens its page; on its page, off; off, on */
                if (os.over == OVER_NOTE || !jim_os_note_is_on(c)) {
                    jim_os_note_on(c, !jim_os_note_is_on(c));
                }
                os.over = OVER_NOTE;
            }
        }
        return 1;
    case JIM_KEY_TEMPO:
        if (down) {
            jim_browser_close();
            os.over = os.over == OVER_TEMPO ? OVER_NONE : OVER_TEMPO; /* none there: "no clock installed" */
        }
        return 1;
    case JIM_KEY_USB:
        if (down) {
            jim_browser_close();
            os.over = os.over == OVER_ALBUM ? OVER_NONE : OVER_ALBUM; /* none there: "no recorder installed" */
        }
        return 1;
    default:
        return 0;
    }
}

/* Turns on a stack's list and what can be added (E100); 1 if it was one. Orange: the row (shift: moves it); blue,
 * green and white: the row's listed parameters. */
static int stack_turn(const jim_input *event)
{
    if (!has_effects(os.mode) || os.view == VIEW_PAGE || os.settings) {
        return 0;
    }
    const int s = page_stack(os.mode);
    const jim_unit unit = mode_unit(os.mode);
    const unsigned count = stack_count(s, unit);
    if (os.view == VIEW_ADD) {
        const jim_module *const *list;
        const unsigned n = stack_catalogue(s, &list);
        if (event->id == JIM_ENCODER_4) {
            os.browse = (unsigned)jim_ui_scroll((int)os.browse, event->delta, (int)n);
        }
    } else if (os.view == VIEW_LIST && event->id == JIM_ENCODER_4 && os.shift) {
        for (int d = event->delta; d != 0 && os.row < count; d += d > 0 ? -1 : 1) {
            if (stack_move(s, unit, os.row, d > 0 ? 1 : -1) != 0) {
                break;
            }
            os.row = d > 0 ? os.row + 1u : os.row - 1u;
            os.shown[s][unit] = (uint8_t)os.row;
        }
    } else if (os.view == VIEW_LIST && event->id == JIM_ENCODER_4) {
        os.row = (unsigned)jim_ui_scroll((int)os.row, event->delta, (int)(count + 1u + send_rows(s, unit)));
    } else if (os.view == VIEW_LIST && os.row < count) { /* blue, green, white: the row's listed controls */
        const unsigned place = stack_place(s, unit, os.row);
        const jim_module *m = jim_os_slot_module(unit, place);
        uint16_t *values = jim_audio_values(unit, place);
        const int lp = listed_param(m, (unsigned)(event->id - JIM_ENCODER_1));
        if (values && lp >= 0) { /* a list's row has no click on blue, green and white: held, they turn finely */
            const int fine = (os.enc_held >> (event->id - JIM_ENCODER_1)) & 1;
            const uint16_t before = values[lp];
            values[lp] = (uint16_t)step(values[lp], event->delta, m->choices[lp], fine);
            send_param(unit, place, lp);
            if (values[lp] != before) { /* issue #127: as on its page */
                jim_history_param(m, unit, place, (unsigned)lp, before, values[lp], os.last_input, m->name,
                                  m->params[lp].name);
            }
        }
    }
    os.dirty = 1;
    return 1;
}

/* E104 (the owner): a mode key opens the mode's main page, and the mode left forgets where it was (its page, the
 * effect T3 showed, the list's row), as the OP-1 does: a fresh start each time. */
static void switch_mode(int mode)
{
    os.over = OVER_NONE;
    const jim_unit left = mode_unit(os.mode);
    os.page[os.mode] = PAGE_SOURCE;
    os.shown[STACK_EFFECTS][left] = 0;
    os.shown[STACK_MODS][left] = 0;
    os.mode = mode;
    os.page[os.mode] = PAGE_SOURCE;
    os.view = VIEW_PAGE;
    if (os.mode == MODE_SYNTH || os.mode == MODE_DRUM) {
        os.drums = os.mode == MODE_DRUM; /* E98: the keyboard's instrument, kept through tape and mixer */
    }
}

/* E358: what a scene lets be heard: its tracks, or every track while it has none. */
static void scene_heard(void)
{
    const uint16_t mask = os.scene_held ? os.scene[os.scene_held - 1u] : 0u;
    jim_audio_heard_tracks(mask ? mask : 0xFFFFu);
}

/* E358: the scene held, in the bottom bar: "scene 2: 1 4 6", or "scene 2: all" while it has no tracks. */
static void scene_notice(void)
{
    const unsigned k = os.scene_held - 1u;
    char n[4];
    jim_str_copy(os.notice, sizeof os.notice, "scene ");
    jim_decimal(n, (int32_t)os.scene_held);
    jim_str_append(os.notice, sizeof os.notice, n);
    jim_str_append(os.notice, sizeof os.notice, ":");
    for (unsigned t = 0; t < 16u; t++) {
        if ((os.scene[k] >> t) & 1u) {
            jim_decimal(n, (int32_t)t + 1);
            jim_str_append(os.notice, sizeof os.notice, " ");
            jim_str_append(os.notice, sizeof os.notice, n);
        }
    }
    if (!os.scene[k]) {
        jim_str_append(os.notice, sizeof os.notice, " all");
    }
    os.notice_until = os.now_ms + 1500u;
}

/* E358, mute scenes (the owner, 2026-12-10): in mixer mode, shift and a T key held (T1-T4: scenes 1-4) plays only that
 * scene's tape tracks until the T key is let go; the number keys 1-8 meanwhile add tracks 1-8 to it (again: take them
 * out). A quick tap (let go within SCENE_TAP_MS, no number key) is still shift + that T key: its list. 1 if `key` was
 * the scenes'. */
#define SCENE_TAP_MS 250u
static int pages_key(jim_key key, int down);
static int stack_key(jim_key key, int down);
static int scene_key(jim_key key, int down)
{
    if (os.settings || os.help) {
        return 0;
    }
    const unsigned t = key >= JIM_KEY_T1 && key <= JIM_KEY_T4 ? (unsigned)(key - JIM_KEY_T1) + 1u : 0u;
    if (!os.scene_held) {
        if (!t || !down || !os.shift || os.mode != MODE_MASTER) {
            return 0;
        }
        os.scene_held = (uint8_t)t;
        os.scene_at = os.now_ms;
        os.scene_edited = 0;
        scene_heard();
        if (os.scene[t - 1u]) {
            scene_notice();
        }
        return 1;
    }
    if (t == os.scene_held && !down) {
        const int tap = !os.scene_edited && os.now_ms - os.scene_at < SCENE_TAP_MS;
        os.scene_held = 0;
        scene_heard();
        if (tap) { /* the key as it was: shift + T, down and up, through the T keys' own handlers (as below) */
            const int shift = os.shift;
            os.shift = 1;
            for (int d = 1; d >= 0; d--) {
                if (!pages_key(key, d)) {
                    (void)stack_key(key, d);
                }
            }
            os.shift = shift;
        }
        return 1;
    }
    if (key >= JIM_KEY_S1 && key <= JIM_KEY_S8) {
        if (down) {
            os.scene[os.scene_held - 1u] ^= (uint16_t)(1u << (key - JIM_KEY_S1));
            os.scene_edited = 1;
            scene_heard();
            scene_notice();
        }
        return 1;
    }
    if (t && t != os.scene_held) {
        return 1; /* another T key while one is held: nothing */
    }
    return 0;
}

void jim_os_scenes(uint16_t out[JIM_OS_SCENES])
{
    for (unsigned k = 0; k < JIM_OS_SCENES; k++) {
        out[k] = os.scene[k];
    }
}

void jim_os_set_scenes(const uint16_t in[JIM_OS_SCENES])
{
    for (unsigned k = 0; k < JIM_OS_SCENES; k++) {
        os.scene[k] = in[k];
    }
}

/* Every key the OS takes, in the log ("c4 down"), before anything may use it up: the one that wakes the screen, closes
 * the crash page or undoes counts too. `jimos watch` lights the keys from these lines and `jimos record` makes a
 * session of them (issue #106), so a key missing here is missing from a replay. The encoders' turns are the
 * platform's to log (summed: a turn a line). */
static void log_key(const jim_input *event)
{
    const char *name = jim_key_name((jim_key)event->id);
    if ((event->kind != JIM_INPUT_KEY_DOWN && event->kind != JIM_INPUT_KEY_UP) || !name[0]) {
        return;
    }
    char line[JIM_UI_VALUE_MAX];
    jim_str_copy(line, sizeof line, name);
    jim_str_append(line, sizeof line, event->kind == JIM_INPUT_KEY_DOWN ? " down" : " up");
    jim_hal_log(JIM_LOG_DEBUG, "input", line);
}

void jim_os_input(const jim_input *event, uint32_t now_ms)
{
    if (os.standby) {
        return; /* the switch is off: nothing plays */
    }
    if (os.splash) {
        return; /* the start screen: nothing plays until the setup is back, so nothing changes under the player */
    }
    log_key(event);
    os.last_input = now_ms;
    if ((event->kind == JIM_INPUT_KEY_DOWN || event->kind == JIM_INPUT_KEY_UP) && event->id >= JIM_KEY_ENC1 &&
        event->id < JIM_KEY_ENC1 + (int)JIM_ENCODERS) { /* held encoders turn finely (fine_turn) */
        const uint8_t bit = (uint8_t)(1u << (event->id - JIM_KEY_ENC1));
        os.enc_held = event->kind == JIM_INPUT_KEY_DOWN ? (uint8_t)(os.enc_held | bit) : (uint8_t)(os.enc_held & ~bit);
    }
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
    if (disk.on) { /* disk mode: a mode key leaves (asked again if the computer hasn't ejected); help shows its notes */
        if (event->kind == JIM_INPUT_KEY_DOWN && event->id == JIM_KEY_HELP) {
            os.help = !os.help;
        } else if (event->kind == JIM_INPUT_KEY_DOWN && event->id >= JIM_KEY_SYNTH && event->id <= JIM_KEY_MIXER) {
            if (disk.info.state == JIM_DISK_MODE_FAILED || disk.info.state == JIM_DISK_MODE_STARTING ||
                (disk.info.state == JIM_DISK_MODE_ON && (!disk.info.connected || disk.info.ejected || disk.asked))) {
                (void)jim_hal_disk_mode(0);
                jim_hal_log(JIM_LOG_INFO, "settings", "disk mode left");
            } else if (disk.info.state == JIM_DISK_MODE_ON) {
                disk.asked = 1;
            }
            disk.next = os.now_ms;
        }
        os.dirty = 1;
        return;
    }
    if (event->kind == JIM_INPUT_TURN && event->id >= JIM_ENCODER_COUNT) {
        return;
    }
    if (undo_input(event, now_ms)) { /* issue #127: shift + stop, from any page */
        os.dirty = 1;
        return;
    }
    if (event->kind == JIM_INPUT_KEY_DOWN && event->id != JIM_KEY_SHIFT) {
        jim_history_close(); /* anything touched ends a turn's step */
    }
    if (os.help && event->kind == JIM_INPUT_TURN && event->id == JIM_ENCODER_4 && jim_ui_hints_scroll_max() > 0) {
        os.help_scroll = clamp(os.help_scroll + event->delta, 0, jim_ui_hints_scroll_max()); /* E104 */
        os.dirty = 1;
        return;
    }
    if (os.settings && event->kind == JIM_INPUT_KEY_DOWN && top_key(event->id)) {
        leave_settings(); /* the owner (2026-12-20): every top-level key works from settings, as from anywhere */
        if (event->id >= JIM_KEY_SYNTH && event->id <= JIM_KEY_MIXER) { /* the mode's page, nothing more (not its
                                                                          * MODE key, not the master's flip) */
            jim_browser_close();
            switch_mode(event->id - JIM_KEY_SYNTH);
            jim_hal_log(JIM_LOG_INFO, "os", mode_names[os.mode]);
            os.dirty = 1;
            return;
        }
    }
    if (os.settings && settings_input(event)) {
        os.dirty = 1;
        return;
    }
    if (jim_browser_is_open() && !os.help && jim_browser_input(event, os.shift)) {
        os.dirty = 1;
        return;
    }
    if (jim_album_name_is_open() && os.over != OVER_ALBUM) {
        jim_album_name_close(); /* E360: the album's page left: its name's entry with it */
    }
    if (jim_album_name_is_open() && !os.help && jim_album_name_input(event, os.shift)) { /* E360: the album's name */
        os.dirty = 1;
        return;
    }
    if (event->kind == JIM_INPUT_TURN) {
        if (stack_turn(event)) { /* E100: the stacks' lists' turns */
            return;
        }
        if (IS_SLOT_LIST(os.over)) {
            const int l = slot_list_of(os.over);
            const jim_module *const *list;
            const unsigned n = slot_modules(l, &list), rows = slot_fixed(l, n) + n;
            if (event->id == JIM_ENCODER_4) {
                os.list_row = (uint8_t)jim_ui_scroll((int)os.list_row, event->delta, (int)rows);
            }
            os.dirty = 1;
            return;
        }
        if (os.over == OVER_NOTE_LIST) {
            over_turn(event);
            return;
        }
        if (on_stack(os.mode) == STACK_MODS && !os.shift && (event->id == JIM_ENCODER_3 || event->id == JIM_ENCODER_4)) {
            mod_target_turn(event); /* the host's half of a modulator's page: its target */
            os.dirty = 1;
            return;
        }
        page_now();
        page_turn(event);
        return;
    }
    const jim_key key = (jim_key)event->id;
    if (!jim_key_name(key)[0]) {
        return;
    }
    const int down = event->kind == JIM_INPUT_KEY_DOWN;
    if (scene_key(key, down)) { /* E358: the mute scenes, shift + a held T key in mixer mode */
        os.dirty = 1;
        return;
    }
    const jim_module *shown = os.settings || os.help ? 0 : mode_module(os.mode);
    if (key >= JIM_KEY_S1 && key <= JIM_KEY_S8 && !os.settings &&
        !(shown && (shown->keys & JIM_MKEY_BIT(module_key(key))))) {
        /* Sounds 1-8 (ADR 0009; the owner, 2026-12-03: from any mode, for the synth or drum page shown last, unless a
         * module on screen takes the number keys, as the tape does); shift + a number key: that sound, in the
         * browser (the OP-1's way) */
        if (!down) {
            if (os.sound_held == 1u + (unsigned)(key - JIM_KEY_S1)) {
                os.sound_held = 0; /* let go before the count ran out: nothing saved */
                if (os.sound_counting) {
                    os.sound_counting = 0;
                    os.popup = 0;
                    os.dirty = 1;
                }
            }
        } else {
            const jim_unit unit = os.drums ? JIM_UNIT_DRUM : JIM_UNIT_SYNTH;
            const int was_open = jim_browser_is_open(), was_sound = jim_sounds_current(unit);
            /* The guide (5.8, 6.7): held for five seconds, the sound is saved (jim_os_tick); not with shift, not over
             * the browser */
            os.sound_held = os.shift || was_open ? 0u : (uint8_t)(1u + (unsigned)(key - JIM_KEY_S1));
            os.sound_held_at = os.now_ms;
            jim_sounds_select(unit, key - JIM_KEY_S1);
            if (jim_sounds_current(unit) != was_sound) {
                sound_changed_unit = unit;
                jim_history_prune(step_of_sound);
            }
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
    if ((key == JIM_KEY_REC || key == JIM_KEY_PLAY || key == JIM_KEY_STOP) && !os.settings) {
        /* The owner (2026-12-03): the transport works from every page. ADR 0012: the key reaches every loaded module
         * that asks for it (by its `keys`, not by its slot), then the transport's action is posted, so a module hearing
         * the key reads the state from before it (stop with the transport stopped: a second stop). Shift + stop is
         * the undo (issue #127), taken before this (undo_input): no stop, and no module hears it; shift + rec still holds rec. The module on screen gets the key below. */
        if (key == JIM_KEY_REC) {
            os.rec_held = down;
        }
        const jim_event ev = { 0, JIM_EVENT_KEY, (uint8_t)(os.shift ? 1 : 0), (uint8_t)(down ? 1 : 0),
                               (uint8_t)module_key(key), 0 };
        for (unsigned u = 0; u < JIM_UNITS; u++) {
            for (unsigned p = 0; p <= jim_os_chain_length((jim_unit)u); p++) {
                const jim_module *m = jim_os_slot_module((jim_unit)u, p);
                if (m && m != shown && (m->keys & JIM_MKEY_BIT(module_key(key)))) {
                    to_module((jim_unit)u, p, &ev);
                }
            }
        }
        if (key == JIM_KEY_REC) {
            jim_audio_request(JIM_ACTION_ARM, down);
        } else if (key == JIM_KEY_PLAY && down) {
            jim_audio_request(JIM_ACTION_START, 0);
        } else if (key == JIM_KEY_STOP && down && !os.shift) {
            jim_audio_request(JIM_ACTION_STOP, 0);
        }
        if (!(shown && (shown->keys & JIM_MKEY_BIT(module_key(key))))) {
            os.dirty = 1;
            return;
        }
    }
    if (os.shift && down && !os.settings && !os.help &&
        (key == JIM_KEY_TAPE || key == JIM_KEY_MIC || key == JIM_KEY_USB || key == JIM_KEY_TEMPO)) {
        /* The slot lists (the owner, 2026-12-03 and 2026-12-04), from any mode: shift + tape the multitracks (in tape
         * mode), shift + mic the inputs, shift + COM the recorders, shift + tempo the clocks (E336; the clock's own
         * tap stays the tempo key alone), over the page shown. Again: closed. */
        if (key == JIM_KEY_TAPE && os.mode != MODE_MULTITRACK) {
            switch_mode(MODE_MULTITRACK);
        }
        open_slot_list(key == JIM_KEY_TAPE    ? OVER_TAPE_LIST
                       : key == JIM_KEY_MIC   ? OVER_INPUT_LIST
                       : key == JIM_KEY_TEMPO ? OVER_CLOCK_LIST
                                              : OVER_RECORDER_LIST);
        os.dirty = 1;
        return;
    }
    if (IS_SLOT_LIST(os.over) && key >= JIM_KEY_ENC1 && key <= JIM_KEY_ENC4 && !os.help) {
        if (down && key == JIM_KEY_ENC4) {
            slot_list_choose();
        } else if (down && key == JIM_KEY_ENC1) {
            os.over = os.list_from;
        }
        os.dirty = 1;
        return;
    }
    const jim_module *keyed = os.settings || os.help || jim_browser_is_open() ? 0 : mode_module(os.mode);
    /* the mode's own key, pressed again, is the module's MODE key (shift + tape: erase); on the tempo page, the tempo
     * key (tap tempo). The keys that open and leave pages, and shift + mic (the source: ADR 0009), stay the core's. */
    jim_module_key mkey = module_key(key);
    if (!os.over && (int)key == (int)JIM_KEY_SYNTH + os.mode) {
        mkey = JIM_MKEY_MODE;
    } else if (os.over == OVER_TEMPO && key == JIM_KEY_TEMPO) {
        mkey = JIM_MKEY_MODE;
    }
    if ((key == JIM_KEY_MIC && os.over == OVER_INPUT) || (key == JIM_KEY_SEQ && os.over == OVER_NOTE)) {
        mkey = JIM_MKEY_COUNT;
    }
    /* the owner (2026-12-05): a sampler's mic with an input making its own sound (the library) opens that module's
     * page (below), not the sampler's "hold a key to sample", which is for a platform's input (a route: E212) */
    const int sampler_module_input = key == JIM_KEY_MIC && !os.over && sampling_instrument() &&
                                     input_now().route == JIM_ROUTE_NONE;
    if (sampler_module_input) {
        mkey = JIM_MKEY_COUNT;
    }
    if (os.over == OVER_NOTE_LIST || IS_SLOT_LIST(os.over)) {
        keyed = 0;
    }
    page_now();
    if (keyed && page_key(mkey, down)) {
        /* a key the mode's module asked for */
    } else if (pages_key(key, down)) {
        /* ADR 0009's pages over a mode */
    } else if (stack_key(key, down)) {
        /* T1, T3, T4 and the stacks' lists' keys in synth, drum and master modes (ADR 0008, E100) */
    } else if (key >= JIM_KEY_ENC1 && key < JIM_KEY_ENC1 + (int)JIM_ENCODERS && down) {
        page_now(); /* pages_key and stack_key looked at it: the page as it is now */
        page_tap(key - JIM_KEY_ENC1);
    } else if (key >= JIM_KEY_NOTE_0 && key <= JIM_KEY_NOTE_LAST) {
        play(key, down); /* the keyboard plays in every mode, as on the OP-1 */
    } else if ((key == JIM_KEY_LEFT || key == JIM_KEY_RIGHT) && ((down && os.shift) || (!down && os.bend))) {
        /* ADR 0009: shift + an arrow bends the keyboard's channel, springing back on release (the guide, p. 45) */
        os.bend = down ? (key == JIM_KEY_RIGHT ? 1 : -1) : 0;
        const jim_event ev = { 0, JIM_EVENT_BEND, 0, 0, 0, (q15)(os.bend * Q15_MAX) };
        jim_audio_send_to(keyboard_channel(), 0, &ev);
    } else if (down && (key == JIM_KEY_LEFT || key == JIM_KEY_RIGHT)) {
        os.octave = clamp(os.octave + (key == JIM_KEY_RIGHT ? 1 : -1), -OCTAVES, OCTAVES);
        char n[4];
        jim_decimal(n, os.octave);
        flash("octave", n); /* shown big for a second (the OP-1's) */
    } else if (key == JIM_KEY_SHIFT) {
        os.shift = down;
        if (keyed && (keyed->keys & JIM_MKEY_BIT(JIM_MKEY_SHIFT))) { /* a module showing what shift does (the tape) */
            const jim_event ev = { 0, JIM_EVENT_KEY, (uint8_t)down, (uint8_t)down, (uint8_t)JIM_MKEY_SHIFT, 0 };
            to_module(mode_unit(os.mode), mode_place(os.mode), &ev);
            os.shift_told = keyed;
            os.shift_told_down = (uint8_t)down;
        }
    } else if (key == JIM_KEY_HELP && down && os.shift && !os.settings) {
        os.settings = 1; /* shift + help: the settings page (the owner, 2026-12-01) */
        storage.open = 0;
        os.help = 0;
        jim_hal_log(JIM_LOG_INFO, "os", "settings");
    } else if (key == JIM_KEY_HELP) {
        os.help = down;
        os.help_scroll = 0; /* E104: help opens at its top */
    } else if (key == JIM_KEY_MIC && down) {
        /* mic, as the sequencer key (the owner, 2026-12-08; E212): off, monitoring on and the input's page; on, from
         * another page, its page; on its page, monitoring off (the page stays, its top row says so). Monitored, the
         * input is heard and so recorded (tape.md T8). Which input: shift + mic */
        const int on = input_now().monitor;
        if (!jim_os_slot_module(JIM_UNIT_INPUT, 0)) {
            /* no input installed: nothing to monitor; the page says so */
        } else if (on && os.over == OVER_INPUT) {
            jim_audio_request(JIM_ACTION_HOST_INPUT_MONITOR, 0); /* ADR 0012 */
            jim_hal_log(JIM_LOG_INFO, "os", "input off");
        } else if (!on) {
            jim_audio_request(JIM_ACTION_HOST_INPUT_MONITOR, 1);
            jim_hal_log(JIM_LOG_INFO, "os", "input on");
        }
        jim_browser_close(); /* ADR 0009: its module's page ("no inputs installed" with none) */
        os.over = OVER_INPUT;
    } else if (down && key == JIM_KEY_MIXER && os.mode == MODE_MASTER && !os.over && !os.settings &&
               !jim_browser_is_open() && !os.shift && os.view == VIEW_PAGE && os.page[MODE_MASTER] == PAGE_SOURCE) {
        /* E359 (the owner, 2026-12-10): the mixer key again on the mixer's page (T1) flips the master between its two snapshots,
         * M1 and M2 (its effects and modulators, as the tempo key again taps the tempo) */
        const int now = jim_live_master_flip();
        if (now >= 0) {
            jim_str_copy(os.notice, sizeof os.notice, now ? "master M2" : "master M1");
            os.notice_until = os.now_ms + 1500u;
        }
        jim_hal_log(now < 0 ? JIM_LOG_WARN : JIM_LOG_INFO, "os",
                    now < 0 ? "the master's snapshot doesn't fit: not flipped" : now ? "master M2" : "master M1");
    } else if (down && key >= JIM_KEY_SYNTH && key <= JIM_KEY_MIXER) {
        jim_browser_close(); /* A mode key leaves the browser */
        os.over = OVER_NONE; /* and any page over the mode */
        switch_mode(key - JIM_KEY_SYNTH);
        char line[JIM_UI_VALUE_MAX];
        jim_str_copy(line, sizeof line, "mode ");
        jim_str_append(line, sizeof line, mode_names[os.mode]);
        jim_hal_log(JIM_LOG_INFO, "os", line);
    }
    os.dirty = 1;
}

/* One step of the logo: a pixel along each axis; at an edge of the safe area it turns back and changes colour. */
static void saver_step(void)
{
    const jim_rect a = jim_ui_safe();
    const int w = JIM_UI_LOGO_W, h = JIM_UI_LOGO_H;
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
    os.dirty = 1; /* the whole frame: the list and the block checksums send only where the logo was and is */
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

/* What the CPU meter shows of a load: its fill and its colour, as one number (or -1: no meter). */
static int shown_load(int load)
{
    const int v = load > 1000 ? 1000 : load;
    return load < 0 ? -1 : (JIM_UI_LOAD_W - 2) * v / 1000 * 4 + (v >= JIM_UI_LOAD_HIGH) * 2 + (v >= JIM_UI_LOAD_BUSY);
}

static void loading_notice(uint32_t now_ms);

/* The start screen (splash.h): its frames while it animates, then a frame each time its dots move; down once the setup
 * is back (live.c) and any sample it named has loaded (E147's settling), or at SPLASH_CAP_MS whatever happened (a
 * store that doesn't mount: the defaults, as before). The player's last mode was put back by the restore. */
#define SPLASH_CAP_MS 8000u
static void splash_tick(uint32_t now_ms)
{
    if (!os.splash) {
        return;
    }
    const uint32_t ms = now_ms - os.splash_from;
    const int ready = jim_live_restored() && !jim_audio_settling();
    if ((ready && ms >= JIM_SPLASH_ANIMATION_MS) || ms >= SPLASH_CAP_MS) {
        os.splash = 0;
        os.last_input = now_ms; /* the screensaver counts from here */
        os.dirty = 1;
        char line[48] = "start screen down at ";
        char n[12];
        jim_decimal(n, (int32_t)ms);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, ready ? " ms: the setup is back" : " ms: gave up waiting for the setup");
        jim_hal_log(ready ? JIM_LOG_INFO : JIM_LOG_WARN, "os", line);
        return;
    }
    if (ms < JIM_SPLASH_ANIMATION_MS || ms / 150u != os.splash_drawn / 150u) {
        os.dirty = 1; /* a frame every FRAME_MS while it animates; after, as the dots move */
    }
}

void jim_os_splash(int on)
{
    os.splash_wanted = on != 0;
    os.splash = os.splash_wanted; /* up from now (jim_os_start puts it up again at the start) */
    os.splash_from = os.now_ms;
    os.splash_drawn = 0;
    os.dirty = 1;
}

int jim_os_mode_now(void)
{
    return os.mode;
}

void jim_os_restore_mode(int mode)
{
    if (mode >= 0 && mode < MODE_COUNT && mode != os.mode) {
        switch_mode(mode);
        os.dirty = 1;
    }
}

void jim_os_tick(uint32_t now_ms)
{
    os.now_ms = now_ms;
    undo_tick(now_ms);
    { /* the setup kept across restarts (live.c): restored once the store is ready, saved when it settles */
        int held = 0;
        for (int k = 0; k < 24; k++) {
            held |= os.held[k] != 0;
        }
        jim_modules_tick(); /* module files (ADR 0018): the modules folder read before the setup is restored */
        jim_os_pass_mark("modules");
        if (jim_modules_ready()) {
            jim_live_tick(now_ms, held);
        }
    }
    jim_os_pass_mark("live");
    if (os.sound_held && now_ms - os.sound_held_at >= SOUND_HOLD_MS) { /* a number key held: the countdown */
        const uint32_t counted = (now_ms - os.sound_held_at - SOUND_HOLD_MS) / SOUND_COUNT_MS;
        if (counted >= SOUND_COUNT) { /* run out: its name asked, then saved (the browser's naming) */
            os.sound_held = 0;
            os.sound_counting = 0;
            os.popup = 0;
            os.dirty = 1;
            const jim_unit unit = os.drums ? JIM_UNIT_DRUM : JIM_UNIT_SYNTH;
            if (jim_browser_name_new(unit) == 0) { /* its name asked, as "save new preset" asks it */
                os.mode = unit == JIM_UNIT_DRUM ? MODE_DRUM : MODE_SYNTH;
                os.over = OVER_NONE;
                os.view = VIEW_PAGE;
                os.page[os.mode] = PAGE_SOURCE;
            }
        } else {
            const uint8_t n = (uint8_t)(SOUND_COUNT - counted);
            const char number[2] = { (char)('0' + n), 0 };
            flash("saving preset", number); /* kept up while the key is held: each pass puts it up again */
            jim_str_copy(popup_text.record, sizeof popup_text.record, "saving");
            os.dirty |= n != os.sound_counting;
            os.sound_counting = n;
        }
    }
    if (os.usb_out_module && jim_os_slot_module(os.usb_out_unit, os.usb_out_place) != os.usb_out_module) {
        usb_out_choose(0, JIM_UNITS, 0, " (the sender left its place)"); /* issue #124 */
    }
    jim_log_tick(now_ms); /* ADR 0020: module lines the audio path queued */
    splash_tick(now_ms);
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
    if (disk.on && (int32_t)(now_ms - disk.next) >= 0) { /* disk mode: the platform's numbers, a few times a second */
        disk.next = now_ms + 250u;
        jim_disk_info was = disk.info;
        jim_hal_disk_info(&disk.info);
        if (disk.info.state == JIM_DISK_MODE_OFF) {
            disk.on = 0; /* saved (or left): back to the storage page, its numbers fresh */
            os.help = 0;
            storage.view.state = -1;
            storage_refresh(1);
        }
        const uint8_t *a = (const uint8_t *)&was, *b = (const uint8_t *)&disk.info;
        for (unsigned i = 0; i < sizeof was; i++) {
            os.dirty |= a[i] != b[i];
        }
        os.last_input = now_ms; /* no screensaver over it */
    }
    if (os.settings && !storage.open && !os.asleep && (int32_t)(now_ms - os.next_setting) >= 0) {
        os.next_setting = now_ms + 100u; /* issue #78: a module's settings changing by themselves, followed */
        const uint32_t h = settings_shown();
        os.dirty |= h != os.settings_seen;
        os.settings_seen = h;
    }
    if (os.settings && storage.open && !os.asleep && (int32_t)(now_ms - storage.next) >= 0) {
        storage_refresh(0); /* "reading storage" until the platform's is ready, then its numbers as they change */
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
        /* the owner (2026-12-03): the audio's load as a small bar by the battery, red when it's too much; drawn again
         * when what it shows changes (its fill, its colour) */
        os.load = jim_os_cpu_metered() ? (int)jim_os_cpu_total() : -1;
        jim_signal_set(JIM_SIGNAL_LOAD_SHOWN, shown_load(os.load));
        jim_signal_set(JIM_SIGNAL_BATTERY, jim_hal_battery_percent()); /* E70: the header follows the battery */
        jim_signal_set(JIM_SIGNAL_CHARGING, charging_shown());
    }
    jim_os_pass_mark("os");
    jim_audio_collect(); /* ADR 0008: memory of removed effects, once the audio path has let go */
    if (jim_services_album_name_asked() && os.over == OVER_ALBUM && !os.settings) {
        jim_album_name_open(); /* E360: the recorder asked (from its background(), just now) */
        os.dirty = 1;
    }
    { /* ADR 0017: the signals fed (the shared state, ADR 0012, and the platform's jacks), their effects run, and the
       * screen drawn again if any changed: a view follows what it reads, whoever changed it */
        jim_transport_status st;
        jim_audio_state(&st);
        const jim_transport_status *t = &st;
        jim_signal_set(JIM_SIGNAL_TEMPO, (int32_t)(t->tempo_x100 | (uint32_t)t->clock.bpm_x100 << 16));
        jim_signal_set(JIM_SIGNAL_RATE, (int32_t)t->rate_q16);
        jim_signal_set(JIM_SIGNAL_TRANSPORT, (int32_t)(t->clock.running | t->clock.beats_per_bar << 1 | t->armed << 6 |
                                                       t->recording << 7));
        input_signals();
        jim_services_tick(now_ms); /* ADR 0020: the services' states and signals (the radio's), their requests */
        const int jacks = jim_hal_jacks();
        if (jacks >= 0 && jim_live_restored()) { /* after the restore: a cable in at start wins over the setup's mic */
            jim_signal_set(JIM_SIGNAL_JACKS, jacks);
        }
        if (jim_signals_revision() != os.signals_seen) {
            os.signals_seen = jim_signals_revision();
            os.dirty |= !os.asleep;
        }
    }
    { /* JIM_EVENT_SHOWN: a module's page came or went (the tape previews its record level while shown) */
        const jim_module *m = os.asleep || os.standby || os.settings ? 0 : mode_module(os.mode);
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
    jim_os_pass_mark("state");
    jim_audio_album();
    jim_os_pass_mark("album");
    { /* E302: the multitrack's song on the storage: a step, into and out of its big memory */
        uint32_t bytes = 0;
        const void *bulk = jim_os_slot_bulk(JIM_UNIT_TAPE, 0, &bytes);
        jim_song_memory((uint8_t *)(uintptr_t)bulk, bulk ? bytes : 0u);
        jim_song_step(now_ms);
    }
    jim_os_pass_mark("song");
    jim_samples_step(now_ms); /* E139: the sample library walks the drive, a step a pass */
    jim_os_pass_mark("library");
    follow_input();
    loading_notice(now_ms);
    { /* a module that shows what shift does missed shift going down or up (a list or help was over its page then):
       * told now, so its page never shows a layer shift isn't holding */
        const jim_module *m = os.settings || os.help || jim_browser_is_open() ? 0 : mode_module(os.mode);
        if (m && (m->keys & JIM_MKEY_BIT(JIM_MKEY_SHIFT))) {
            if (m != os.shift_told) {
                os.shift_told = m;
                os.shift_told_down = 0; /* as it starts */
            }
            if (os.shift_told_down != (uint8_t)(os.shift != 0)) {
                const uint8_t down = (uint8_t)(os.shift != 0);
                const jim_event ev = { 0, JIM_EVENT_KEY, down, down, (uint8_t)JIM_MKEY_SHIFT, 0 };
                to_module(mode_unit(os.mode), mode_place(os.mode), &ev);
                os.shift_told_down = down;
            }
        }
    }
    { /* the page's module changed under it (a module file arrived in an empty place, or left): its page follows.
       * (Until E283 the voice bank sent to a new source did this by the way.) */
        const jim_module *on_screen = mode_module(os.mode);
        if (on_screen != os.module_shown) {
            os.module_shown = on_screen;
            os.dirty |= !os.asleep;
        }
    }
    for (unsigned ch = 0; ch < 2u; ch++) { /* E283: an expression asked for whole (a sound loaded) */
        if ((os.style_pending & (1u << ch)) && style_post(ch) == 0) {
            os.style_pending &= (uint8_t)~(1u << ch);
        }
        if ((os.style_waiting & (1u << ch)) && !(os.style_pending & (1u << ch)) &&
            jim_service_expression[ch].serial != os.style_serial[ch]) {
            os.style_waiting &= (uint8_t)~(1u << ch); /* the state shows it now */
            os.dirty |= !os.asleep;
        }
        if (jim_service_expression[ch].serial != os.style_shown[ch]) { /* a setting changed: its page shows it */
            os.style_shown[ch] = jim_service_expression[ch].serial;
            os.dirty |= os.over == OVER_STYLE && !os.asleep;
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
    if (os.popup && (int32_t)(now_ms - os.popup_until) >= 0) {
        os.popup = 0; /* the pop-up's moment is over: redraw without it */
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
    if (os.bolt && os.bolt != 1 + (int)(now_ms / JIM_UI_BOLT_MS & 0xFFFFu)) {
        os.dirty = 1; /* E483: the bar's bolt, charging: at most eight frames a second on a page that is otherwise still */
    }
    { /* a module whose screen moves by itself (a rolling tape): a frame every FRAME_MS while it is shown, and one
       * more when it stops saying so: that frame shows what it came to rest at (a meter at zero, a transport that
       * reached its end and stopped). Without it the page kept the last frame it was still moving in until a key
       * was pressed: process() changes the state between the last `animating` that said yes and the next, and
       * nothing else tells the core */
        page_now();
        const jim_module *module = pg.module;
        const int awake = !os.asleep && !os.standby && !os.crash_lines;
        const int moving = awake && module && module->animating && (module->draw || module->visual || module->show) &&
                           jim_module_call_animating(module, pg.state);
        if (moving || (os.moving && awake)) {
            os.dirty = 1;
        }
        os.moving = moving;
    }
    if (os.dirty) {
        uint32_t period_us;
        const uint32_t refreshes = jim_hal_refreshes(&period_us);
        if (period_us ? refreshes - lock.last < lock.every
                      : now_ms - os.last_present < (os.frame_ms ? os.frame_ms : FRAME_MS)) {
            return; /* the frame clock: drawn at the next frame (E179: at the refresh it is locked to) */
        }
        lock.last = refreshes; /* E179: the next frame counts its refreshes from this one's start */
    }
    jim_os_pass_mark("shell");
    if (os.dirty) {
        const uint32_t frame_start = jim_hal_cycles(); /* E179: the frame's whole time, for the lock */
        const jim_module *module = pg.module; /* its main-loop work, once before each frame (the page as above) */
        /* its screen: its own draw(), or the kit's blocks with its visual() and show() (E340: idle() before either);
         * E104: not under help, where its screen isn't drawn */
        if (module && module->idle && (module->draw || module->visual || module->show) && !os.asleep &&
            !os.standby && !os.crash_lines && !os.help) {
            void *state = pg.loose ? utility_state : jim_audio_slot_state_idle(pg.unit, pg.place);
            if (state) {
                jim_ui_set_time(now_ms); /* its motion goes by the frame's time (jim_ui_time) */
                jim_services_calling(pg.loose ? JIM_UNITS : pg.unit, pg.place); /* issue #127: whose a step is */
                jim_module_call_idle(module, state);
                jim_services_calling(JIM_UNITS, 0);
            }
        }
        jim_services_asked(); /* E270: what an idle() asked of the storage */
        jim_os_pass_mark("idle");
        present();
        jim_os_pass_mark("draw");
        os.last_present = now_ms;
        uint32_t period_us;
        (void)jim_hal_refreshes(&period_us);
        const uint32_t per_us = jim_hal_cycles_hz() / 1000000u;
        if (period_us && per_us) {
            /* E179: the lock follows the frame's whole wall time, start to shown (the module's idle(), drawing, the
             * keys read between strips, the wait for the panel to take the last frame), and a millisecond for the
             * start's lag after the refresh: the present's own cost left those out, and 60 was chosen where it
             * didn't fit (the unit, Gears: 15.6 ms of drawing, 21-24 ms a frame, frames 1 and 2 refreshes apart) */
            lock_paced((jim_hal_cycles() - frame_start) / per_us + 1000u, period_us);
        }
    }
}

void jim_os_power(int on, uint32_t now_ms)
{
    if (on == !os.standby) {
        return;
    }
    os.standby = !on;
    if (os.standby) {
        jim_live_save(); /* the power switch off: the setup kept now */
        for (int k = 0; k < 24; k++) {
            play((jim_key)(JIM_KEY_NOTE_0 + k), 0); /* every held note released */
        }
        midi_all_off(); /* M7: and MIDI's */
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
    os.crash_stopped = 0;
    os.help = 0;
    os.dirty = 1;
}

void jim_os_module_stopped(const char *const *lines, int count)
{
    jim_os_crash(lines, count);
    os.crash_stopped = 1;
}

int jim_os_standby(void)
{
    return os.standby;
}

/* E483 (the owner, 2026-12-29): a LED for each fifth of the battery. Charging, they fill from the bottom one to that
 * fifth, hold, go dark and start again; plugged in and not charging (full), they stand still. */
#define LED_STEP_MS 350u
#define LED_HOLD 3u /* steps */
int jim_os_charge_leds(uint32_t now_ms)
{
    const int32_t percent = jim_signal_get(JIM_SIGNAL_BATTERY);
    if ((!os.standby && !os.asleep) || percent < 0 || !plugged_in()) {
        return JIM_OS_LEDS_METER;
    }
    const uint32_t lit = percent >= 80 ? 5u : (uint32_t)percent / 20u + 1u;
    if (jim_signal_get(JIM_SIGNAL_CHARGING) != 1) {
        return (int)lit;
    }
    const uint32_t step = now_ms / LED_STEP_MS % (lit + 1u + LED_HOLD); /* 0 dark, 1..lit filling, then the hold */
    return (int)(step < lit ? step : lit);
}

int jim_os_pending(void)
{
    return os.dirty || os.awaiting; /* E90: or a module has events still to handle */
}

uint32_t jim_os_frames(void)
{
    return os.frames;
}

/* A sample's name as shown: its file's name without the extension ("content/audio/drum/kick.raw": "kick"). */
static void sample_title(const char *path, char *out, int max)
{
    const char *name = path;
    for (const char *p = path; *p; p++) {
        name = *p == '/' ? p + 1 : name;
    }
    int n = 0, dot = -1;
    for (; name[n]; n++) {
        dot = name[n] == '.' ? n : dot;
    }
    const int keep = dot > 0 ? dot : n;
    jim_str_copy(out, keep + 1 < max ? keep + 1 : max, name);
}

/* The library's sample at `path` (jim/store.h's jim_samples_*) into the keyboard's sampler (a source with bulk_used),
 * its controls kept: what the input service's take_sample asks (ADR 0020; the shell does it, from the sample's id). A
 * long sample is read a piece a pass, the old sampler playing meanwhile ("loading" in the bar; E139). 0, or -1. */
static int take_sample(const char *path)
{
    const jim_unit u = keyboard_channel();
    const jim_module *m = jim_os_slot_module(u, 0);
    const uint16_t *shown = jim_audio_values(u, 0);
    if (!m || !m->bulk_used || !shown || !path || !path[0]) {
        return -1;
    }
    int16_t values[JIM_PARAM_COUNT]; /* it keeps its controls */
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        values[p] = (int16_t)(shown[p] * Q15_MAX / VALUE_MAX);
    }
    if (jim_os_set_source(u, m, values, 0, 0, 0, path) != 0) {
        return -1;
    }
    if (jim_audio_loading(u, 0) < 0) { /* read whole already (else "loading" until it is: loading_notice) */
        sample_title(path, os.notice, sizeof os.notice);
        os.notice_until = os.now_ms + 3000u;
    }
    os.dirty = 1;
    return 0;
}

/* ADR 0012, the owner (2026-12-05): an input module's page follows the state. The input heard (monitor on) with an
 * input making its own sound (the library), whoever asked (a sampler wanting a sample): its page over the mode. Not
 * heard, the page stays (E212: the mic key, as the sequencer key: its top row says it's off). A sample asked for
 * (the input service's take_sample, the library's orange click) goes into the instrument on screen, and from a synth or drum page
 * the input closes: back to the instrument, its sample in it. */
static void follow_input(void)
{
    const jim_input_state in = input_now();
    if (in.monitor != os.seen_monitor) {
        os.seen_monitor = in.monitor;
        if (in.monitor && in.route == JIM_ROUTE_NONE && jim_os_slot_module(JIM_UNIT_INPUT, 0) &&
            os.over != OVER_INPUT && !os.settings && !IS_SLOT_LIST(os.over)) {
            jim_browser_close();
            os.over = OVER_INPUT;
            os.dirty = 1;
        }
    }
    if (os.input_choice && in.source == os.input_choice - 1u) { /* chosen from the library's page over a sampler */
        os.input_choice = 0;
        const jim_module *sampling = sampling_instrument();
        if (in.route == JIM_ROUTE_NONE || !sampling || os.over != OVER_INPUT) {
            jim_audio_request(JIM_ACTION_HOST_INPUT_MONITOR, 1); /* the library again: its page, heard */
        } else { /* a platform's input: the sampler's own sampling page, as its mic key */
            jim_audio_request(JIM_ACTION_HOST_INPUT_MONITOR, 0);
            os.over = OVER_NONE;
            if (sampling->keys & JIM_MKEY_BIT(JIM_MKEY_MIC)) {
                const jim_event ev = { 0, JIM_EVENT_KEY, 0, 1, (uint8_t)JIM_MKEY_MIC, 0 };
                to_module(mode_unit(os.mode), mode_place(os.mode), &ev);
            }
        }
        os.dirty = 1;
    }
    int32_t id;
    int32_t safe_value;
    if (jim_audio_safe_area(&safe_value)) {
        apply_safe_area(safe_value);
    }
    if (jim_audio_take(&id)) {
        char path[JIM_SAMPLE_PATH_MAX + 1u];
        if (jim_samples_path(id, path, sizeof path) != 0) { /* the drive was walked again since: it may be another */
            jim_str_copy(os.notice, sizeof os.notice, "choose it again");
            os.notice_until = os.now_ms + 3000u;
            os.dirty = 1;
            jim_hal_log(JIM_LOG_WARN, "library", "a sample from an older index: refused");
        } else if (take_sample(path) != 0) {
            jim_hal_log(JIM_LOG_WARN, "library", "no sampler to take it");
        } else if (os.over == OVER_INPUT && (os.mode == MODE_SYNTH || os.mode == MODE_DRUM)) {
            jim_audio_request(JIM_ACTION_HOST_INPUT_MONITOR, 0); /* back to the instrument, its sample in it */
            os.over = OVER_NONE;
            os.dirty = 1;
        }
    }
}

/* E139: a sample still loading into a new source: "loading 40%" in the bar, then its name for 3 s. */
static void loading_notice(uint32_t now_ms)
{
    int percent = -1;
    unsigned u = 0;
    for (; u < JIM_UNITS && percent < 0; u++) {
        percent = jim_audio_loading((jim_unit)u, 0);
    }
    if (percent >= 0) {
        char text[JIM_UI_VALUE_MAX], n[12];
        jim_str_copy(text, sizeof text, "loading ");
        jim_decimal(n, percent);
        jim_str_append(text, sizeof text, n);
        jim_str_append(text, sizeof text, "%");
        os.loading = (uint8_t)u; /* (u is one past it) */
        if (!jim_str_equal(text, os.notice) || (int32_t)(now_ms - os.notice_until) >= 0) {
            jim_str_copy(os.notice, sizeof os.notice, text);
            os.dirty |= !os.asleep;
        }
        os.notice_until = now_ms + 1000u;
    } else if (os.loading) {
        sample_title(jim_os_slot_sample((jim_unit)(os.loading - 1u), 0), os.notice, sizeof os.notice);
        os.loading = 0;
        os.notice_until = now_ms + 3000u;
        os.dirty |= !os.asleep;
    }
}

/* E283: a channel's expression as the main loop knows it: the state's, or what was asked whole and the state doesn't
 * show yet. */
static void style_now(unsigned ch, int16_t *out, unsigned count)
{
    const int asked = ((os.style_pending | os.style_waiting) >> ch) & 1u;
    for (unsigned p = 0; p < count; p++) {
        out[p] = asked ? os.style_asked[ch][p] : jim_service_expression[ch].setting[p];
    }
}

void jim_os_voice_bank(jim_unit channel, int16_t out[JIM_EXPRESSION_MAX], jim_curve *curve, jim_tuning *tuning)
{
    for (unsigned p = 0; p < JIM_EXPRESSION_MAX; p++) {
        out[p] = 0; /* the drum channel has no voice bank (E283: its expression is the dynamic envelope) */
    }
    if (channel == JIM_UNIT_SYNTH) {
        style_now(0, out, JIM_EXPRESSION_SYNTH_SETTINGS);
    }
    /* E292: the shapes as the main loop knows them: asked whole and not shown yet, or the state's (written only by
     * the audio path before a chunk; a copy torn by one is caught by the serial) */
    const int asked = (os.style_pending | os.style_waiting) & 1u;
    for (int again = 0; again < 4; again++) {
        const uint32_t serial = jim_service_expression[0].serial;
        const jim_play_shapes *from = asked ? &os.shapes_asked : &jim_service_play_shapes;
        if (curve) {
            *curve = from->curve;
        }
        if (tuning) {
            *tuning = from->tuning;
        }
        if (asked || serial == jim_service_expression[0].serial) {
            break;
        }
    }
}

void jim_os_drum_env(int16_t out[JIM_DRUM_ENV_SETTINGS])
{
    style_now(1, out, JIM_EXPRESSION_DRUM_SETTINGS);
}

/* A whole row asked of the reducer (a sound loaded): each value on the pages' grid of 101, as the page would have left
 * it (a choice on its nearest), so a sound plays as it did before the expression was a service. Posted now if the
 * actions' queue has room, else at a later pass (jim_os_tick). */
static void style_ask(unsigned ch, const int16_t *in, const jim_curve *curve, const jim_tuning *tuning)
{
    static const char *const modes[] = { "poly", "mono", "legato", "unison", 0 }; /* the play mode: four choices */
    const unsigned count = jim_state_style_count(ch);
    for (unsigned p = 0; p < JIM_EXPRESSION_MAX; p++) {
        if (p >= count) { /* past the channel's row */
            os.style_asked[ch][p] = 0;
            continue;
        }
        const int v = in[p] < 0 ? 0 : in[p];
        const int on_grid = (v * VALUE_MAX + Q15_MAX / 2) / Q15_MAX;
        os.style_asked[ch][p] = p < JIM_PARAM_COUNT ? jim_audio_value_q15(ch == 0 && p == JIM_VOICE_MODE ? modes : 0, on_grid)
                                                    : (q15)v; /* E293: the settings since are kept as they are */
    }
    if (ch == 0) { /* E292: its shapes (the reducer takes each only if it is one the voices can play) */
        os.shapes_asked = (jim_play_shapes){ .curve = *curve, .tuning = *tuning };
    }
    os.style_pending |= (uint8_t)(1u << ch);
    os.style_waiting |= (uint8_t)(1u << ch);
    if (style_post(ch) == 0) {
        os.style_pending &= (uint8_t)~(1u << ch);
    }
    os.dirty = 1;
}

void jim_os_set_drum_env(const int16_t in[JIM_DRUM_ENV_SETTINGS])
{
    style_ask(1, in, 0, 0);
}

void jim_os_set_voice_bank(jim_unit channel, const int16_t *in, const jim_curve *curve, const jim_tuning *tuning)
{
    if (channel == JIM_UNIT_SYNTH && curve && tuning) {
        style_ask(0, in, curve, tuning);
    }
}
