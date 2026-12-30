/* The services (services.h; ADR 0020, section 2; the list is jim/module.h's jim_module_config), each a state the
 * core keeps current, requests the core checks and carries out, and a signal that follows its state. The requests
 * of two of them are capabilities of their own: screen-set, time-set.
 *
 * Who may ask: a privileged module is called directly and holds the core's own table, whose requests post at once; an
 * isolated module holds the isolated table, whose requests only write its call's queue (isolate.c), and the core posts
 * them after the call if that module's file declared the capability (jim_services_request). Either way the request is
 * one of state.h's actions: the reducer decides, the main loop carries out what needs the platform.
 *
 * Some services' tables are a module's own (E257, E259, E270): the transport's carries who asks (`who`, the
 * transport's changed_by), the system's the module's id and version, the storage's is its own folder. They are kept
 * here, one set a module (given_t), from its first config until it is unloaded.
 *
 * Storage (E270) and an isolated module's sample library (E272) are requests the core carries out itself, in the main
 * loop only: a privileged module's at once, inside its call (refused on the audio path); an isolated module's left in
 * its call's queue of asks (isolate.c) and carried out right after the call (jim_services_ask): its capability
 * checked, every pointer checked to be the module's own memory, every size bounded. */
#include "services.h"

#include <stddef.h>

#include "memory.h"
#include "modstore.h"
#include "song.h"
#include "jim/store.h"
#include "jim/ui.h"

#include "albumname.h"
#include "history.h" /* issue #127 */
#include "audio.h"
#include "bytes.h"
#include "signal.h"
#include "state.h"
#include "jim/date.h"
#include "jim/hal.h"
#include "jim/isolate.h"
#include "jim/modfile.h"
#include "jim/os.h"

#include "sdram.h"

#define RADIO_POLL_MS 100u  /* how often the receiver is asked while it is the input */
#define POWER_POLL_MS 1000u /* the platform's battery facts the signals don't carry (low, USB power) */
#define TIME_POLL_MS 200u   /* the real-time clock: a second is never shown more than this late */
#define OUTPUT_POLL_MS 100u /* the volume knob and the load meter */
#define SYSTEM_POLL_MS 1000u /* the free memory */

/* No initialisers (.sdram is zeroed at start; L1's data is nearly full): starting_values sets them before the first
 * module is given one. */
jim_radio_status jim_service_radio MAIN_LOOP_DATA;
jim_power_status jim_service_power MAIN_LOOP_DATA;
jim_time_status jim_service_time MAIN_LOOP_DATA;
/* The audio path writes this one every chunk (audio.c): fast memory, and the audio path's to start. */
jim_input_status jim_service_input;
jim_output_status jim_service_output; /* its peak is the audio path's */
jim_transport_status jim_service_transport; /* E257: the audio path's, published before each chunk (audio.c) */
/* E285: read a few times a chunk, by two modules: in the core's write-back page (L1 bank A has no room) */
jim_tracks_status jim_service_tracks MAIN_LOOP_DATA, jim_service_tracks_lent MAIN_LOOP_DATA;
/* E357: the send buses, read by the modules that send, a few times a chunk */
jim_sends_status jim_service_sends MAIN_LOOP_DATA, jim_service_sends_lent MAIN_LOOP_DATA;
/* issue #124: the USB out's streams, lent by the audio path to the chosen module (audio.c); isolated, its exchange's */
jim_usb_out_status jim_service_usb_out MAIN_LOOP_DATA, jim_service_usb_out_lent MAIN_LOOP_DATA;
jim_album_status jim_service_album MAIN_LOOP_DATA;
/* E356: written once a chunk by the audio path, read by a modulator a chunk: in the write-back page, as the tracks' */
jim_levels_status jim_service_levels MAIN_LOOP_DATA;
jim_expression_status jim_service_expression[2]; /* E283: the audio path's, published when a setting changes */
jim_play_shapes jim_service_play_shapes MAIN_LOOP_DATA; /* E292: read when it changes: not in fast memory */
jim_screen_status jim_service_screen MAIN_LOOP_DATA;
jim_system_status jim_service_system MAIN_LOOP_DATA;
/* E313: MIDI's: read by a module now and then, written by the main loop but `now` (the audio path's, once a block) */
jim_midi_status jim_service_midi MAIN_LOOP_DATA;
jim_midi_out jim_service_midi_out MAIN_LOOP_DATA;

/* E257, E259: the tables that are a module's own, a set for each module given one: `who` is its place here + 1. A
 * module's set is its own from its first config until it is unloaded (jim_services_forget), and a freed one is taken
 * again as late as possible (the next free after the last taken), so a module still running out its last chunks reads
 * its own. As many as the loader holds, and some for modules the platform linked in. */
#define GIVEN 72u
typedef struct {
    const jim_module *m;
    jim_transport_service transport;
    jim_system_service system;
    jim_storage_service storage;      /* E270: its own folder */
    jim_storage_status storage_state;
    jim_samples samples;              /* E272: an isolated module's sample library, asked through its call's queue */
    jim_ask_status samples_state;
} given_t;
static given_t given[GIVEN] MAIN_LOOP_DATA;
#define MOTION 8u
static const jim_module *motion_given[MOTION] MAIN_LOOP_DATA; /* E272: the modules given the unit's motion */
static uint32_t motion_count MAIN_LOOP_DATA;

static struct {
    uint8_t ready;       /* the states hold their starting values */
    uint32_t radio_next; /* ms: when to ask the receiver again while the route is the radio */
    uint8_t radio_poll;  /* ask it now (a request was handed to it, or it became the input) */
    uint32_t power_next; /* ms: when to ask the platform about the battery again */
    uint8_t low, usb, computer; /* what it said */
    uint32_t time_next;  /* ms: when to read the clock again */
    uint8_t clock_asked;   /* E278: a time for the clock waits to be handed to the platform (`clock_value`) */
    uint8_t clock_landing; /* the platform took one and hasn't said how it went */
    uint32_t clock_value;  /* jim/date.h's packed time, as of `clock_ms` */
    uint32_t clock_ms;
    uint32_t up_last_ms; /* the time since start, counted from the passes' own clock (which wraps: 49 days) */
    uint32_t up_ms;      /* milliseconds of it not yet a second */
    uint32_t output_next; /* ms: when to read the volume knob and the load again */
    uint32_t system_next; /* ms: when to ask how much memory is free again */
    uint32_t given_last;  /* the set taken last (given_for) */
    uint32_t midi_asked;  /* E313: the midi service's requests taken this main-loop pass */
    uint32_t midi_dropped; /* the core's own messages that found no room (jim_services_midi_counted) */
} sv MAIN_LOOP_DATA;

/* The states before the platform has said anything: the band's limits, a battery not known yet, no date. */
JIM_COLD static void starting_values(void)
{
    jim_service_radio = (jim_radio_status){ 0, JIM_RADIO_FREQ_MIN, JIM_RADIO_FREQ_MAX, 0, 0, 0,
                                            JIM_RADIO_DEEMPHASIS_75 }; /* the receiver's own until asked (hal.h) */
    jim_service_power = (jim_power_status){ .percent = -1 };
    jim_service_time = (jim_time_status){ 0 };
    jim_service_output.speaker = 1;
    jim_service_output.volume = -1;
    jim_service_output.load = -1;
    jim_service_screen = (jim_screen_status){ 0 };
    const char *version = JIM_OS_VERSION;
    jim_service_system = (jim_system_status){ .os_version = JIM_OS_VERSION,
                                              .os_version_number = jim_version_at(&version),
                                              .abi = JIM_MODULE_ABI_VERSION };
    jim_service_midi.listen = 0xFFFFu; /* E313: every channel is taken; the keys send on channel 1 */
    jim_service_midi.send_channel = 0;
    sv.ready = 1;
}

/* ---- requests: checked here (so the asker hears a refusal), again by the reducer ---- */

static int radio_tune_ok(uint32_t freq)
{
    return freq >= JIM_RADIO_FREQ_MIN && freq <= JIM_RADIO_FREQ_MAX;
}

JIM_COLD static int radio_tune(const jim_radio_service *radio, uint32_t freq)
{
    (void)radio;
    return radio_tune_ok(freq) ? jim_audio_request(JIM_ACTION_HOST_RADIO_TUNE, (int32_t)freq) : -1;
}

JIM_COLD static int radio_seek(const jim_radio_service *radio, int direction)
{
    (void)radio;
    return direction ? jim_audio_request(JIM_ACTION_HOST_RADIO_SEEK, direction > 0 ? 1 : -1) : -1;
}

static int radio_deemphasis_ok(uint32_t us)
{
    return us == JIM_RADIO_DEEMPHASIS_50 || us == JIM_RADIO_DEEMPHASIS_75;
}

JIM_COLD static int radio_deemphasis(const jim_radio_service *radio, uint32_t us)
{
    (void)radio;
    return radio_deemphasis_ok(us) ? jim_audio_request(JIM_ACTION_HOST_RADIO_DEEMPHASIS, (int32_t)us) : -1;
}

/* The isolated tables' requests run in the module's user mode: they write only its call's queue. */
static int iso_radio_tune(const jim_radio_service *radio, uint32_t freq)
{
    (void)radio;
    return radio_tune_ok(freq) ? jim_isolate_request(JIM_ACTION_HOST_RADIO_TUNE, (int32_t)freq) : -1;
}

static int iso_radio_seek(const jim_radio_service *radio, int direction)
{
    (void)radio;
    return direction ? jim_isolate_request(JIM_ACTION_HOST_RADIO_SEEK, direction > 0 ? 1 : -1) : -1;
}

static int iso_radio_deemphasis(const jim_radio_service *radio, uint32_t us)
{
    (void)radio;
    return radio_deemphasis_ok(us) ? jim_isolate_request(JIM_ACTION_HOST_RADIO_DEEMPHASIS, (int32_t)us) : -1;
}

/* The input's (E246). A gain outside the range is kept within it by the reducer, as it always was. */
static int input_route_ok(uint32_t route)
{
    return route < JIM_ROUTES;
}

static int input_set_route(const jim_input_service *input, uint32_t route)
{
    (void)input;
    return input_route_ok(route) ? jim_audio_request(JIM_ACTION_HOST_INPUT_ROUTE, (int32_t)route) : -1;
}

static int input_set_gain(const jim_input_service *input, int32_t half_db)
{
    (void)input;
    return jim_audio_request(JIM_ACTION_HOST_INPUT_GAIN, half_db);
}

static int input_set_monitor(const jim_input_service *input, int on)
{
    (void)input;
    return jim_audio_request(JIM_ACTION_HOST_INPUT_MONITOR, on != 0);
}

static int input_take_sample(const jim_input_service *input, int32_t id)
{
    (void)input;
    return id >= 0 ? jim_audio_request(JIM_ACTION_HOST_INPUT_TAKE, id) : -1;
}

static int iso_input_set_route(const jim_input_service *input, uint32_t route)
{
    (void)input;
    return input_route_ok(route) ? jim_isolate_request(JIM_ACTION_HOST_INPUT_ROUTE, (int32_t)route) : -1;
}

static int iso_input_set_gain(const jim_input_service *input, int32_t half_db)
{
    (void)input;
    return jim_isolate_request(JIM_ACTION_HOST_INPUT_GAIN, half_db);
}

static int iso_input_set_monitor(const jim_input_service *input, int on)
{
    (void)input;
    return jim_isolate_request(JIM_ACTION_HOST_INPUT_MONITOR, on != 0);
}

static int iso_input_take_sample(const jim_input_service *input, int32_t id)
{
    (void)input;
    return id >= 0 ? jim_isolate_request(JIM_ACTION_HOST_INPUT_TAKE, id) : -1;
}

/* The transport's (E257): each request checked, then the reducer's action, from the module the table was given to. A
 * tempo or a rate out of range is kept within it by the reducer, as it always was. Each twice: the core's own table's,
 * which posts at once, and the isolated table's, which writes the call's queue (who asked is found after the call). */
#define TRANSPORT_REQUEST(name, params, ok, type, value)                                                               \
    static int transport_##name params                                                                                 \
    {                                                                                                                  \
        return (ok) ? jim_audio_request_from(type, (int32_t)(value), t->who) : -1;                                     \
    }                                                                                                                  \
    static int iso_transport_##name params                                                                             \
    {                                                                                                                  \
        (void)t;                                                                                                       \
        return (ok) ? jim_isolate_request(type, (int32_t)(value)) : -1;                                                \
    }
#define T const jim_transport_service *t
TRANSPORT_REQUEST(set_tempo, (T, uint32_t bpm_x100), bpm_x100 <= 0x7FFFFFFFu, JIM_ACTION_SET_TEMPO, bpm_x100)
TRANSPORT_REQUEST(set_meter, (T, uint32_t beats), beats >= 1u && beats <= 16u, JIM_ACTION_SET_METER, beats)
TRANSPORT_REQUEST(set_rate, (T, uint32_t rate_q16), rate_q16 >= 1u && rate_q16 <= 0x7FFFFFFFu, JIM_ACTION_SET_RATE,
                  rate_q16)
TRANSPORT_REQUEST(start, (T), 1, JIM_ACTION_START, 0)
TRANSPORT_REQUEST(stop, (T), 1, JIM_ACTION_STOP, 0)
TRANSPORT_REQUEST(arm, (T, int on), 1, JIM_ACTION_ARM, on != 0)
TRANSPORT_REQUEST(record, (T, int on), 1, JIM_ACTION_RECORD, on != 0)
TRANSPORT_REQUEST(locate, (T, uint32_t frames), frames <= 0x7FFFFFFFu, JIM_ACTION_LOCATE, frames)
TRANSPORT_REQUEST(set_groove, (T, uint32_t type, int amount), type < JIM_GROOVE_TYPES && amount >= -100 && amount <= 100,
                  JIM_ACTION_SET_GROOVE, JIM_GROOVE_ACTION(type, amount))
#undef T
#undef TRANSPORT_REQUEST

static const jim_transport_service transport_table = {
    &jim_service_transport, 0, transport_set_tempo, transport_set_meter, transport_set_rate, transport_start,
    transport_stop, transport_arm, transport_record, transport_locate, transport_set_groove };
static const jim_transport_service iso_transport_table = {
    &jim_service_transport, 0, iso_transport_set_tempo, iso_transport_set_meter, iso_transport_set_rate,
    iso_transport_start, iso_transport_stop, iso_transport_arm, iso_transport_record, iso_transport_locate,
    iso_transport_set_groove };

/* The screen's one request (E258; the capability "screen-set"): the pixels hidden on each side. One that leaves less
 * than half the screen either way is refused (the shell checks it again when it applies it). */
JIM_COLD static int safe_area_ok(uint32_t left, uint32_t top, uint32_t right, uint32_t bottom)
{
    const uint32_t w = jim_service_screen.width, h = jim_service_screen.height;
    return left <= 255u && top <= 255u && right <= 255u && bottom <= 255u &&
           (!w || (left + right <= w && w - left - right >= w / 2u)) &&
           (!h || (top + bottom <= h && h - top - bottom >= h / 2u));
}

JIM_COLD static int screen_set_safe_area(const jim_screen_set_service *set, uint32_t left, uint32_t top,
                                         uint32_t right, uint32_t bottom)
{
    (void)set;
    return safe_area_ok(left, top, right, bottom)
               ? jim_audio_request(JIM_ACTION_SET_SAFE_AREA, JIM_SAFE_AREA_ACTION(left, top, right, bottom)) : -1;
}

static int iso_screen_set_safe_area(const jim_screen_set_service *set, uint32_t left, uint32_t top, uint32_t right,
                                    uint32_t bottom)
{
    (void)set;
    return left <= 255u && top <= 255u && right <= 255u && bottom <= 255u /* the rest after the call: the core's */
               ? jim_isolate_request(JIM_ACTION_SET_SAFE_AREA, JIM_SAFE_AREA_ACTION(left, top, right, bottom)) : -1;
}

/* The clock's one request (E278; the capability "time-set"): the date and the time of day now. Refused here unless it
 * is a real date the clock can hold (jim/date.h); the reducer checks the packed word again. */
JIM_COLD static int time_set(const jim_time_set_service *s, uint32_t year, uint32_t month, uint32_t day, uint32_t hour,
                             uint32_t minute, uint32_t second)
{
    const uint32_t word = jim_date_pack(year, month, day, hour, minute, second);
    (void)s;
    return word ? jim_audio_request(JIM_ACTION_HOST_TIME_SET, (int32_t)word) : -1;
}

JIM_COLD static int iso_time_set(const jim_time_set_service *s, uint32_t year, uint32_t month, uint32_t day,
                                 uint32_t hour, uint32_t minute, uint32_t second)
{
    const uint32_t word = jim_date_pack(year, month, day, hour, minute, second);
    (void)s;
    return word ? jim_isolate_request(JIM_ACTION_HOST_TIME_SET, (int32_t)word) : -1;
}

/* The same for the platform's own asker (`jimos clock set`: jim/os.h). Main loop. */
JIM_COLD int jim_os_clock_set(uint32_t year, uint32_t month, uint32_t day, uint32_t hour, uint32_t minute,
                              uint32_t second)
{
    jim_hal_datetime now;
    return jim_hal_clock(&now) == 0 ? time_set(0, year, month, day, hour, minute, second) : -1;
}

static const jim_time_set_service time_set_table = { time_set };
static const jim_time_set_service iso_time_set_table = { iso_time_set };

/* The expression's one request (E283; the capability "expression"): a setting of the table's own channel. A setting
 * the channel doesn't have is refused here; the reducer keeps the value in range. The isolated table's goes through
 * the call's queue, and the channel is set again from the asking module's type after the call (jim_services_request),
 * whatever it wrote. */
int jim_services_style_channel(uint32_t kind)
{
    return kind == JIM_MODULE_SYNTH || kind == JIM_MODULE_SYNTH_EXPRESSION ? 0
           : kind == JIM_MODULE_DRUM || kind == JIM_MODULE_DRUM_EXPRESSION ? 1 : -1;
}

static int style_ok(const jim_expression_service *style, uint32_t setting, int32_t value)
{
    return setting < style->state->count && value >= -32768 && value <= 32767;
}

static int expression_set(const jim_expression_service *style, uint32_t setting, int32_t value)
{
    return style_ok(style, setting, value)
               ? jim_audio_request(JIM_ACTION_HOST_EXPRESSION,
                                   JIM_EXPRESSION_ACTION(style->state->channel, setting, value)) : -1;
}

static int iso_expression_set(const jim_expression_service *style, uint32_t setting, int32_t value)
{
    return style_ok(style, setting, value)
               ? jim_isolate_request(JIM_ACTION_HOST_EXPRESSION,
                                     JIM_EXPRESSION_ACTION(style->state->channel, setting, value)) : -1;
}

/* E292: a shape asked for (the synth channel's alone): checked here, staged and posted by the audio module. From
 * the main loop only. */
JIM_COLD static int expression_set_curve(const jim_expression_service *style, const jim_curve *curve)
{
    return style->state == &jim_service_expression[0] && !jim_audio_in_path() && jim_curve_ok(curve)
               ? jim_audio_play_curve(curve) : -1;
}

JIM_COLD static int expression_set_tuning(const jim_expression_service *style, const jim_tuning *tuning)
{
    return style->state == &jim_service_expression[0] && !jim_audio_in_path() && jim_tuning_ok(tuning)
               ? jim_audio_play_tuning(tuning) : -1;
}

/* An isolated module's: in its user mode, checked there (so its answer says whether the shape is valid) and written
 * into the call's queue of asks; the core checks the memory and the shape again after the call (jim_services_ask). */
JIM_COLD static int iso_expression_set_curve(const jim_expression_service *style, const jim_curve *curve)
{
    return style->state == &jim_service_expression[0] && jim_curve_ok(curve) &&
                   jim_isolate_ask(JIM_ASK_PLAY_CURVE, 0, (void *)(uintptr_t)curve, 0, 0) == JIM_ASKED ? 0 : -1;
}

JIM_COLD static int iso_expression_set_tuning(const jim_expression_service *style, const jim_tuning *tuning)
{
    return style->state == &jim_service_expression[0] && jim_tuning_ok(tuning) &&
                   jim_isolate_ask(JIM_ASK_PLAY_TUNING, 0, (void *)(uintptr_t)tuning, 0, 0) == JIM_ASKED ? 0 : -1;
}

static const jim_expression_service expression_tables[2] = {
    { &jim_service_expression[0], expression_set, expression_set_curve, expression_set_tuning },
    { &jim_service_expression[1], expression_set, expression_set_curve, expression_set_tuning }
};
static const jim_expression_service iso_expression_tables[2] = {
    { &jim_service_expression[0], iso_expression_set, iso_expression_set_curve, iso_expression_set_tuning },
    { &jim_service_expression[1], iso_expression_set, iso_expression_set_curve, iso_expression_set_tuning }
};

/* ---- E313: MIDI (the capability "midi") ---- */

/* A message a module asks to send, as the reducer's action carries it (the wire's bytes), or -1: not one a module may
 * send. jim/module.h's table, read the other way. */
JIM_COLD static int32_t midi_word(uint32_t kind, uint32_t channel, uint32_t number, int32_t value)
{
    uint32_t d1 = number, d2 = (uint32_t)value;
    if (kind >= JIM_MIDI_CLOCK) { /* the clock, start, continue, stop: alone (the reducer refuses the others) */
        return kind <= 0xFFu ? JIM_MIDI_ACTION(kind, 0, 0) : -1;
    }
    if (kind < JIM_MIDI_NOTE_OFF || kind > JIM_MIDI_BEND || channel > 15u) {
        return -1;
    }
    if (kind == JIM_MIDI_BEND) {
        if (value < -8192 || value > 8191) {
            return -1;
        }
        d1 = (uint32_t)(value + 8192) & 0x7Fu;
        d2 = (uint32_t)(value + 8192) >> 7;
    } else if (kind == JIM_MIDI_PRESSURE) {
        d1 = (uint32_t)value;
        d2 = 0;
    } else if (kind == JIM_MIDI_PROGRAM) {
        d2 = 0;
    }
    if (d1 > 127u || d2 > 127u || value < -8192 || value > 8191) {
        return -1;
    }
    return JIM_MIDI_ACTION(kind << 4 | channel, d1, d2);
}

/* A privileged module's: posted at once. From the main loop JIM_MIDI_SENDS_A_PASS a pass, all modules together, so
 * the core's own requests keep their room in its queue; the audio path's queue is its own (16 a chunk). Not in fast
 * memory, though process() may call it: a message now and then. */
JIM_COLD static int midi_send(const jim_midi_service *midi, uint32_t kind, uint32_t channel, uint32_t number, int32_t value)
{
    const int32_t word = midi_word(kind, channel, number, value);
    (void)midi;
    if (word < 0 || !jim_state_midi_ok((uint32_t)word)) {
        return -1;
    }
    if (!jim_audio_in_path()) {
        if (sv.midi_asked >= JIM_MIDI_SENDS_A_PASS) {
            return -1;
        }
        sv.midi_asked++;
    }
    return jim_audio_request(JIM_ACTION_HOST_MIDI_SEND, word);
}

/* An isolated module's: in its user mode, into its call's queue; counted and checked again after the call
 * (jim_services_request). */
JIM_COLD static int iso_midi_send(const jim_midi_service *midi, uint32_t kind, uint32_t channel, uint32_t number, int32_t value)
{
    const int32_t word = midi_word(kind, channel, number, value);
    (void)midi;
    return word >= 0 && jim_state_midi_ok((uint32_t)word) ? jim_isolate_request(JIM_ACTION_HOST_MIDI_SEND, word) : -1;
}

static const jim_midi_service midi_table = { &jim_service_midi, midi_send };
static const jim_midi_service iso_midi_table = { &jim_service_midi, iso_midi_send };

JIM_COLD void jim_services_midi_in(uint8_t status, uint8_t data1, uint8_t data2)
{
    jim_services_midi_in_at(status, data1, data2, jim_service_midi.now);
}

JIM_COLD void jim_services_midi_in_at(uint8_t status, uint8_t data1, uint8_t data2, uint32_t frame)
{
    jim_midi_message m = { .frame = frame };
    if (status >= 0xF0u) {
        if (status == 0xF2u && data1 < 128u && data2 < 128u) {
            m.bend = (int16_t)(data1 | data2 << 7);
        } else if (status != 0xF8u && status != 0xFAu && status != 0xFBu && status != 0xFCu) {
            return; /* not carried: system exclusive, time code, song select, tune request, sensing, reset */
        }
        m.kind = status;
    } else {
        if (status < 0x80u || data1 > 127u || data2 > 127u) {
            return; /* not a message */
        }
        m.kind = status >> 4;
        m.channel = status & 0x0Fu;
        if (!(jim_service_midi.listen >> m.channel & 1u)) {
            return;
        }
        switch (m.kind) {
        case JIM_MIDI_NOTE_ON:
            if (!data2) {
                m.kind = JIM_MIDI_NOTE_OFF; /* the one thing folded: a note on with velocity 0 is a note off */
            }
            /* fallthrough */
        case JIM_MIDI_NOTE_OFF:
        case JIM_MIDI_POLY_PRESSURE:
        case JIM_MIDI_CONTROL:
            m.number = data1;
            m.value = data2;
            break;
        case JIM_MIDI_PROGRAM:
            m.number = data1;
            break;
        case JIM_MIDI_PRESSURE:
            m.value = data1;
            break;
        default: /* JIM_MIDI_BEND */
            m.bend = (int16_t)((int32_t)(data1 | data2 << 7) - 8192);
            break;
        }
    }
    const uint32_t n = jim_service_midi.received;
    jim_service_midi.queue[n % JIM_MIDI_QUEUE] = m;
    __asm__ volatile("" ::: "memory"); /* written before a reader on the audio path can see it */
    jim_service_midi.received = n + 1u;
}

JIM_COLD int jim_services_midi_out(uint8_t message[3])
{
    jim_midi_out *out = &jim_service_midi_out;
    const uint32_t tail = out->tail;
    if (out->head == tail) {
        return 0;
    }
    const uint32_t word = out->word[tail % JIM_MIDI_OUT];
    __asm__ volatile("" ::: "memory");
    out->tail = tail + 1u;
    message[0] = (uint8_t)word;
    message[1] = (uint8_t)(word >> 8);
    message[2] = (uint8_t)(word >> 16);
    return 1;
}

JIM_COLD void jim_services_midi_counted(uint32_t sent, uint32_t dropped)
{
    sv.midi_dropped += dropped;
    jim_service_midi.sent += sent;
    jim_service_midi.dropped = sv.midi_dropped + jim_service_midi_out.dropped;
}

static const jim_screen_service screen_table = { &jim_service_screen };
static const jim_screen_set_service screen_set_table = { screen_set_safe_area };
static const jim_screen_set_service iso_screen_set_table = { iso_screen_set_safe_area };

static const jim_input_service input_table = { &jim_service_input, input_set_route, input_set_gain, input_set_monitor,
                                               input_take_sample };
static const jim_input_service iso_input_table = { &jim_service_input, iso_input_set_route, iso_input_set_gain,
                                                   iso_input_set_monitor, iso_input_take_sample };
static const jim_radio_service radio_table = { &jim_service_radio, radio_tune, radio_seek, radio_deemphasis };
static const jim_radio_service iso_radio_table = { &jim_service_radio, iso_radio_tune, iso_radio_seek,
                                                   iso_radio_deemphasis };
/* Read only: one table for a privileged and an isolated module alike (its state is the core's, readable by both). */
static const jim_power_service power_table = { &jim_service_power };
static const jim_time_service time_table = { &jim_service_time };
static const jim_output_service output_table = { &jim_service_output };
static const jim_levels_service levels_table = { &jim_service_levels }; /* E356 */
/* E302: the song, the multitrack's alone: its chunks and table on the storage, moved to and from its own big memory
 * (song.c). A privileged multitrack's requests go straight to the song's queue; an isolated one's through its call's
 * queue of asks, where the core checks who asks (jim_services_ask). */
JIM_COLD static int song_fetch(const jim_tracks_service *t, uint32_t chunk, uint32_t at, uint32_t bytes, int urgent)
{
    return t->song && !jim_audio_in_path() ? jim_song_ask(JIM_SONG_FETCH, chunk, at, bytes, urgent != 0) : -1;
}

JIM_COLD static int song_keep(const jim_tracks_service *t, uint32_t chunk, uint32_t at, uint32_t bytes)
{
    return t->song && !jim_audio_in_path() ? jim_song_ask(JIM_SONG_KEEP, chunk, at, bytes, 0) : -1;
}

JIM_COLD static int song_commit(const jim_tracks_service *t, uint32_t at, uint32_t bytes, uint32_t used_at)
{
    return t->song && !jim_audio_in_path() ? jim_song_ask(JIM_SONG_COMMIT, 0, at, bytes, used_at) : -1;
}

JIM_COLD static int song_table(const jim_tracks_service *t, uint32_t at, uint32_t max)
{
    return t->song && !jim_audio_in_path() ? jim_song_ask(JIM_SONG_TABLE, 0, at, max, 0) : -1;
}

JIM_COLD static int iso_song_fetch(const jim_tracks_service *t, uint32_t chunk, uint32_t at, uint32_t bytes, int urgent)
{
    return t->song && chunk < JIM_SONG_CHUNKS &&
                   jim_isolate_ask(JIM_ASK_SONG_FETCH, 0, (void *)(uintptr_t)at, chunk | (urgent ? 1u << 31 : 0u),
                                   bytes) == JIM_ASKED ? 0 : -1;
}

JIM_COLD static int iso_song_keep(const jim_tracks_service *t, uint32_t chunk, uint32_t at, uint32_t bytes)
{
    return t->song && jim_isolate_ask(JIM_ASK_SONG_KEEP, 0, (void *)(uintptr_t)at, chunk, bytes) == JIM_ASKED ? 0 : -1;
}

JIM_COLD static int iso_song_commit(const jim_tracks_service *t, uint32_t at, uint32_t bytes, uint32_t used_at)
{
    return t->song && jim_isolate_ask(JIM_ASK_SONG_COMMIT, 0, (void *)(uintptr_t)at, used_at, bytes) == JIM_ASKED ? 0
                                                                                                                 : -1;
}

JIM_COLD static int iso_song_table(const jim_tracks_service *t, uint32_t at, uint32_t max)
{
    return t->song && jim_isolate_ask(JIM_ASK_SONG_TABLE, 0, (void *)(uintptr_t)at, 0, max) == JIM_ASKED ? 0 : -1;
}

/* E353: the multitrack's stereo pairs into the state everyone reads (a byte: one store), and the isolated multitrack's
 * own copy (jim_service_tracks_lent), so it sees its word taken. */
static void tracks_stereo(uint32_t stereo)
{
    jim_service_tracks.stereo = jim_service_tracks_lent.stereo = (uint8_t)stereo;
}

JIM_COLD static int tracks_link(const jim_tracks_service *t, uint32_t stereo)
{
    (void)t;
    if (stereo > 0xFFu) {
        return -1;
    }
    tracks_stereo(stereo);
    return 0;
}

JIM_COLD static int iso_tracks_link(const jim_tracks_service *t, uint32_t stereo)
{
    (void)t;
    return stereo <= 0xFFu && jim_isolate_ask(JIM_ASK_TRACKS_LINK, 0, 0, stereo, 0) == JIM_ASKED ? 0 : -1;
}

/* Five tables: who only reads the tracks; the multitrack (which writes them) where there is no storage; the
 * multitrack with the song; and the multitrack isolated, the same two. */
static const jim_tracks_service tracks_table = { &jim_service_tracks, 0, 0, 0, 0, 0, 0 };
static const jim_tracks_service multitrack_table = { &jim_service_tracks, 0, 0, 0, 0, 0, tracks_link };
/* E357: the sends; isolated, the buses its call's exchange holds (isolate.c) */
static const jim_sends_service sends_table = { &jim_service_sends };
static const jim_sends_service iso_sends_table = { &jim_service_sends_lent };
static const jim_usb_out_service usb_out_table = { &jim_service_usb_out }; /* issue #124 */
static const jim_usb_out_service iso_usb_out_table = { &jim_service_usb_out_lent };
static const jim_tracks_service multitrack_song_table = { &jim_service_tracks, &jim_service_song, song_fetch, song_keep,
                                                          song_commit, song_table, tracks_link };
static const jim_tracks_service iso_multitrack_table = { &jim_service_tracks_lent, 0, 0, 0, 0, 0, iso_tracks_link };
static const jim_tracks_service iso_multitrack_song_table = { &jim_service_tracks_lent, &jim_service_song,
                                                              iso_song_fetch, iso_song_keep, iso_song_commit,
                                                              iso_song_table, iso_tracks_link };
/* E360: the album's name, asked for: the shell opens its entry over the album's page (albumname.c) when it takes the
 * ask (jim_services_album_name_asked). The core's own table asks at once; the isolated one leaves the ask in the
 * call's queue (jim_services_ask). */
static uint8_t album_name_asked MAIN_LOOP_DATA;

JIM_COLD int jim_services_album_name_asked(void)
{
    const int asked = album_name_asked;
    album_name_asked = 0;
    return asked;
}

JIM_COLD static int album_name(const jim_album_service *a)
{
    (void)a;
    if (jim_audio_in_path()) {
        return -1;
    }
    album_name_asked = 1;
    return 0;
}

JIM_COLD static int iso_album_name(const jim_album_service *a)
{
    (void)a;
    return jim_isolate_ask(JIM_ASK_ALBUM_NAME, 0, 0, 0, 0) == JIM_ASKED ? 0 : -1;
}

/* E362: the recorder's name, as it told it last (the album service's tell()): the core's copy for the WAV, cleaned
 * (albumname.h). `told` 0 until the recorder now put has told one. */
static struct {
    char name[JIM_ALBUM_NAME_MAX + 1u];
    uint8_t told;
} album_told MAIN_LOOP_DATA;

JIM_COLD const char *jim_services_album_told(void)
{
    return album_told.told ? album_told.name : 0;
}

JIM_COLD void jim_services_album_untold(void)
{
    album_told.told = 0;
    album_told.name[0] = 0;
}

JIM_COLD static void album_tell_now(const char *name)
{
    uint32_t bytes = 0;
    while (bytes < JIM_ASK_TEXT && name[bytes]) {
        bytes++;
    }
    jim_album_name_clean(album_told.name, name, bytes);
    album_told.told = 1;
}

JIM_COLD static int album_tell(const jim_album_service *a, const char *name)
{
    (void)a;
    if (jim_audio_in_path()) {
        return -1;
    }
    album_tell_now(name);
    return 0;
}

JIM_COLD static int iso_album_tell(const jim_album_service *a, const char *name)
{
    (void)a;
    return jim_isolate_ask(JIM_ASK_ALBUM_TELL, name, 0, 0, 0) == JIM_ASKED ? 0 : -1;
}

static const jim_album_service album_table = { &jim_service_album, album_name, album_tell };
static const jim_album_service iso_album_table = { &jim_service_album, iso_album_name, iso_album_tell };

/* Issue #127: the history service. A step is the calling place's: the core says which place it is calling, around
 * background() and the shown page's idle() (jim_services_calling), so one module in two places makes steps of each. */
static struct {
    uint8_t unit, place; /* JIM_UNITS: no place is being called */
} calling MAIN_LOOP_DATA = { JIM_UNITS, 0 };

JIM_COLD void jim_services_calling(unsigned unit, unsigned place)
{
    calling.unit = (uint8_t)(unit < JIM_UNITS ? unit : JIM_UNITS);
    calling.place = (uint8_t)place;
}

/* `who`'s step `id`, named `name`, if it is the module at the place being called and declared "history". */
JIM_COLD static int history_now(const jim_module *who, uint32_t id, const char *name)
{
    const jim_module *m = calling.unit < JIM_UNITS ? jim_os_slot_module((jim_unit)calling.unit, calling.place) : 0;
    if (!m || (who && m != who) || !(jim_os_module_capabilities(m) & JIM_MODFILE_CAP_HISTORY) || id > 0xFFFFu) {
        return -1;
    }
    jim_history_module(m, calling.unit, calling.place, (uint16_t)id, m->name, name);
    return 0;
}

JIM_COLD static int history_step(const jim_history_service *history, uint32_t id, const char *name)
{
    (void)history;
    return jim_audio_in_path() ? -1 : history_now(0, id, name ? name : "");
}

JIM_COLD static int iso_history_step(const jim_history_service *history, uint32_t id, const char *name)
{
    (void)history;
    return jim_isolate_ask(JIM_ASK_HISTORY_STEP, name ? name : "", 0, id, 0) == JIM_ASKED ? 0 : -1;
}

/* `who`'s steps all gone, if it is the module at the place being called and declared "history". */
JIM_COLD static int history_wipe_now(const jim_module *who)
{
    const jim_module *m = calling.unit < JIM_UNITS ? jim_os_slot_module((jim_unit)calling.unit, calling.place) : 0;
    if (!m || (who && m != who) || !(jim_os_module_capabilities(m) & JIM_MODFILE_CAP_HISTORY)) {
        return -1;
    }
    jim_history_forget(calling.unit, calling.place);
    return 0;
}

JIM_COLD static int history_wipe(const jim_history_service *history)
{
    (void)history;
    return jim_audio_in_path() ? -1 : history_wipe_now(0);
}

JIM_COLD static int iso_history_wipe(const jim_history_service *history)
{
    (void)history;
    return jim_isolate_ask(JIM_ASK_HISTORY_WIPE, "", 0, 0, 0) == JIM_ASKED ? 0 : -1;
}

static const jim_history_service history_table = { history_step, history_wipe };
static const jim_history_service iso_history_table = { iso_history_step, iso_history_wipe };

static given_t *given_of(const jim_module *m);

/* ---- E270: storage, a module's own folder (modstore.c does the files) ---- */

/* The set a storage table belongs to: the table a module was given is its set's own. Null: not one of them. */
JIM_COLD static given_t *storage_owner(const jim_storage_service *s)
{
    const uintptr_t at = (uintptr_t)s - offsetof(given_t, storage), first = (uintptr_t)given;
    if (!s || at < first || at >= first + sizeof given || (at - first) % sizeof(given_t)) {
        return 0;
    }
    given_t *g = (given_t *)at;
    return g->m ? g : 0;
}

JIM_COLD static int32_t storage_done(given_t *g, int32_t result)
{
    g->storage_state.result = result;
    g->storage_state.done++;
    return result;
}

/* Issue #78: the set whose module has a file open that is written as it grows (modstore's: one at a time). */
static given_t *grower MAIN_LOOP_DATA;

/* One request, carried out for the set's module: `op` a JIM_ASK_STORAGE_*. */
JIM_COLD static int32_t storage_do(given_t *g, uint32_t op, const char *name, void *p, uint32_t a, uint32_t b)
{
    const char *id = g->m->id;
    switch (op) {
    case JIM_ASK_STORAGE_LIST:
        return storage_done(g, jim_modstore_list(id, a, p, &g->storage_state));
    case JIM_ASK_STORAGE_READ:
        return storage_done(g, jim_modstore_read(id, name, a, p, b));
    case JIM_ASK_STORAGE_WRITE:
        return storage_done(g, jim_modstore_write(id, name, p, b, &g->storage_state));
    case JIM_ASK_STORAGE_OPEN: { /* issue #78: one at a time in all JimOS; whose it is, kept */
        const int32_t r = grower && grower != g ? JIM_STORAGE_BUSY : jim_modstore_open(id, name, a);
        grower = r == 0 ? g : grower;
        return storage_done(g, r);
    }
    case JIM_ASK_STORAGE_APPEND:
        return storage_done(g, grower == g ? jim_modstore_append(p, b) : JIM_STORAGE_REFUSED);
    case JIM_ASK_STORAGE_CLOSE: {
        if (grower != g) {
            return storage_done(g, JIM_STORAGE_REFUSED);
        }
        const int32_t r = jim_modstore_close(id, p, &g->storage_state);
        grower = r == 1 ? g : 0;
        return storage_done(g, r);
    }
    default:
        return storage_done(g, jim_modstore_remove(id, name, &g->storage_state));
    }
}

/* A privileged module's table: the request waits (two at most) and the main loop carries it out from its top, after
 * the modules' background() and idle() calls (jim_services_asked): a callback's own stack is too small for the
 * store's work (jim/modfile.h's JIM_MODFILE_STACKS; mkjmod counts it). Never on the audio path. */
#define WAITING 2u
static struct {
    given_t *g; /* null: dropped (its module was unloaded) */
    uint32_t op;
    char name[JIM_STORAGE_NAME_MAX + 2u]; /* one more than a name may have: a longer one stays too long */
    uint8_t named;
    void *p;
    uint32_t a, b;
} waiting[WAITING] MAIN_LOOP_DATA;
static uint32_t waiting_count MAIN_LOOP_DATA;

JIM_COLD static int32_t storage_now(const jim_storage_service *s, uint32_t op, const char *name, void *p, uint32_t a,
                                    uint32_t b)
{
    given_t *g = storage_owner(s);
    if (!g) {
        return JIM_STORAGE_REFUSED;
    }
    if (jim_audio_in_path() || waiting_count >= WAITING) {
        return JIM_STORAGE_NOT_NOW;
    }
    waiting[waiting_count].g = g;
    waiting[waiting_count].op = op;
    waiting[waiting_count].named = name != 0;
    uint32_t i = 0;
    for (; name && name[i] && i < JIM_STORAGE_NAME_MAX + 1u; i++) {
        waiting[waiting_count].name[i] = name[i];
    }
    waiting[waiting_count].name[i] = 0;
    waiting[waiting_count].p = p;
    waiting[waiting_count].a = a;
    waiting[waiting_count].b = b;
    waiting_count++;
    return JIM_ASKED;
}

JIM_COLD void jim_services_asked(void)
{
    const uint32_t n = waiting_count;
    waiting_count = 0;
    for (uint32_t i = 0; i < n; i++) {
        given_t *g = waiting[i].g;
        if (g && g->m) {
            (void)storage_do(g, waiting[i].op, waiting[i].named ? waiting[i].name : 0, waiting[i].p, waiting[i].a,
                             waiting[i].b);
        }
    }
}

JIM_COLD static int32_t storage_list(const jim_storage_service *s, uint32_t index, jim_storage_entry *out)
{
    return storage_now(s, JIM_ASK_STORAGE_LIST, 0, out, index, 0);
}

JIM_COLD static int32_t storage_read(const jim_storage_service *s, const char *name, uint32_t offset, void *into,
                                     uint32_t max)
{
    return storage_now(s, JIM_ASK_STORAGE_READ, name, into, offset, max);
}

JIM_COLD static int32_t storage_write(const jim_storage_service *s, const char *name, const void *data, uint32_t bytes)
{
    return storage_now(s, JIM_ASK_STORAGE_WRITE, name, (void *)(uintptr_t)data, 0, bytes);
}

JIM_COLD static int32_t storage_remove(const jim_storage_service *s, const char *name)
{
    return storage_now(s, JIM_ASK_STORAGE_REMOVE, name, 0, 0, 0);
}

JIM_COLD static int32_t storage_open(const jim_storage_service *s, const char *name, uint32_t head_bytes)
{
    return storage_now(s, JIM_ASK_STORAGE_OPEN, name, 0, head_bytes, 0);
}

JIM_COLD static int32_t storage_append(const jim_storage_service *s, const void *data, uint32_t bytes)
{
    return data ? storage_now(s, JIM_ASK_STORAGE_APPEND, 0, (void *)(uintptr_t)data, 0, bytes) : JIM_STORAGE_REFUSED;
}

JIM_COLD static int32_t storage_close(const jim_storage_service *s, const void *head)
{
    return storage_now(s, JIM_ASK_STORAGE_CLOSE, 0, (void *)(uintptr_t)head, 0, 0);
}

/* An isolated module's table: in its user mode, each only writes its call's queue of asks (isolate.c). */
JIM_COLD static int32_t iso_storage_list(const jim_storage_service *s, uint32_t index, jim_storage_entry *out)
{
    (void)s;
    return jim_isolate_ask(JIM_ASK_STORAGE_LIST, 0, out, index, 0);
}

JIM_COLD static int32_t iso_storage_read(const jim_storage_service *s, const char *name, uint32_t offset, void *into,
                                         uint32_t max)
{
    (void)s;
    return name ? jim_isolate_ask(JIM_ASK_STORAGE_READ, name, into, offset, max) : JIM_STORAGE_BAD_NAME;
}

JIM_COLD static int32_t iso_storage_write(const jim_storage_service *s, const char *name, const void *data,
                                          uint32_t bytes)
{
    (void)s;
    return name ? jim_isolate_ask(JIM_ASK_STORAGE_WRITE, name, (void *)(uintptr_t)data, 0, bytes) : JIM_STORAGE_BAD_NAME;
}

JIM_COLD static int32_t iso_storage_remove(const jim_storage_service *s, const char *name)
{
    (void)s;
    return name ? jim_isolate_ask(JIM_ASK_STORAGE_REMOVE, name, 0, 0, 0) : JIM_STORAGE_BAD_NAME;
}

JIM_COLD static int32_t iso_storage_open(const jim_storage_service *s, const char *name, uint32_t head_bytes)
{
    (void)s;
    return name ? jim_isolate_ask(JIM_ASK_STORAGE_OPEN, name, 0, head_bytes, 0) : JIM_STORAGE_BAD_NAME;
}

JIM_COLD static int32_t iso_storage_append(const jim_storage_service *s, const void *data, uint32_t bytes)
{
    (void)s;
    return data ? jim_isolate_ask(JIM_ASK_STORAGE_APPEND, 0, (void *)(uintptr_t)data, 0, bytes) : JIM_STORAGE_REFUSED;
}

JIM_COLD static int32_t iso_storage_close(const jim_storage_service *s, const void *head)
{
    (void)s;
    return jim_isolate_ask(JIM_ASK_STORAGE_CLOSE, 0, (void *)(uintptr_t)head, 0, 0);
}

/* ---- E272: the sample library for an isolated module: the same requests, through its call's queue of asks ---- */

JIM_COLD static int32_t iso_samples_count(const char *folder)
{
    const int32_t r = folder ? jim_isolate_ask(JIM_ASK_SAMPLES_COUNT, folder, 0, 0, 0) : -1;
    return r == JIM_ASKED ? r : -1;
}

JIM_COLD static int iso_samples_entry(const char *folder, uint32_t index, jim_sample_entry *out)
{
    const int32_t r = folder && out ? jim_isolate_ask(JIM_ASK_SAMPLES_ENTRY, folder, out, index, 0) : -1;
    return r == JIM_ASKED ? r : -1;
}

JIM_COLD static int32_t iso_samples_read(const char *path, uint32_t frame, void *into, uint32_t max_bytes)
{
    const int32_t r = path && into ? jim_isolate_ask(JIM_ASK_SAMPLES_READ, path, into, frame, max_bytes) : -1;
    return r == JIM_ASKED ? r : r == JIM_STORAGE_NOT_NOW ? -2 : -1;
}

JIM_COLD static int iso_samples_indexing(void)
{
    return jim_samples_indexing(); /* reads the core's own flag: nothing to ask */
}

/* Whether this platform has storage at all (mounted yet or not). */
JIM_COLD static int has_storage(void)
{
    jim_storage_info info;
    return jim_hal_storage_info(&info) == 0;
}

JIM_COLD void jim_services_ask(const jim_module *who, const jim_ask *ask)
{
    const uint32_t caps = jim_os_module_capabilities(who);
    void *const p = ask->p;
    if (ask->op == JIM_ASK_PLAY_CURVE || ask->op == JIM_ASK_PLAY_TUNING) { /* E292: a shape of its channel's expression */
        const int curve = ask->op == JIM_ASK_PLAY_CURVE;
        if (!(caps & JIM_MODFILE_CAP_EXPRESSION) || jim_services_style_channel(who->kind) != 0 ||
            !jim_isolate_owns(who, p, curve ? (uint32_t)sizeof(jim_curve) : (uint32_t)sizeof(jim_tuning))) {
            return; /* not declared, not the synth channel's, or not its own memory: nothing read */
        }
        if (curve ? jim_curve_ok(p) : jim_tuning_ok(p)) {
            (void)(curve ? jim_audio_play_curve(p) : jim_audio_play_tuning(p));
        }
        return;
    }
    if (ask->op == JIM_ASK_ALBUM_NAME) { /* E360: the album's name entry, for the recorder given the album */
        if ((caps & JIM_MODFILE_CAP_ALBUM) && who->kind == JIM_MODULE_RECORDER) {
            album_name_asked = 1;
        }
        return;
    }
    if (ask->op == JIM_ASK_HISTORY_STEP) { /* issue #127: a step of the place being called, if it is `who` */
        (void)history_now(who, ask->a, ask->text);
        return;
    }
    if (ask->op == JIM_ASK_HISTORY_WIPE) {
        (void)history_wipe_now(who);
        return;
    }
    if (ask->op == JIM_ASK_ALBUM_TELL) { /* E362: the recorder's name, for the WAV (the text ended by the core) */
        if ((caps & JIM_MODFILE_CAP_ALBUM) && who->kind == JIM_MODULE_RECORDER) {
            album_tell_now(ask->text);
        }
        return;
    }
    if (ask->op == JIM_ASK_TRACKS_LINK) { /* E353: the multitrack's stereo pairs */
        if ((caps & JIM_MODFILE_CAP_TRACKS) && who->kind == JIM_MODULE_MULTITRACK && ask->a <= 0xFFu) {
            tracks_stereo(ask->a);
        }
        return;
    }
    if (ask->op >= JIM_ASK_SONG_FETCH && ask->op <= JIM_ASK_SONG_TABLE) { /* E302: the multitrack's song */
        if (!(caps & JIM_MODFILE_CAP_TRACKS) || who->kind != JIM_MODULE_MULTITRACK || !has_storage()) {
            return; /* not the multitrack's, or it was given no song: the queue forged */
        }
        /* The place is an offset into the multitrack's big memory, which song.c holds and checks against: nothing
         * of the module's is trusted as a pointer. */
        const uint32_t at = (uint32_t)(uintptr_t)p;
        if (ask->op == JIM_ASK_SONG_FETCH) {
            (void)jim_song_ask(JIM_SONG_FETCH, ask->a & 0x7FFFFFFFu, at, ask->b, ask->a >> 31);
        } else if (ask->op == JIM_ASK_SONG_KEEP) {
            (void)jim_song_ask(JIM_SONG_KEEP, ask->a, at, ask->b, 0);
        } else if (ask->op == JIM_ASK_SONG_COMMIT) {
            (void)jim_song_ask(JIM_SONG_COMMIT, 0, at, ask->b, ask->a);
        } else {
            (void)jim_song_ask(JIM_SONG_TABLE, 0, at, ask->b, 0);
        }
        return;
    }
    given_t *g = given_of(who);
    if (!g) {
        return; /* never given a table that asks: its queue wasn't written by one */
    }
    if ((ask->op >= JIM_ASK_STORAGE_LIST && ask->op <= JIM_ASK_STORAGE_REMOVE) ||
        (ask->op >= JIM_ASK_STORAGE_OPEN && ask->op <= JIM_ASK_STORAGE_CLOSE)) {
        uint32_t bytes = 0; /* of the module's memory the request reads or writes */
        if (ask->op == JIM_ASK_STORAGE_LIST) {
            bytes = (uint32_t)sizeof(jim_storage_entry);
        } else if (ask->op == JIM_ASK_STORAGE_READ || ask->op == JIM_ASK_STORAGE_APPEND) {
            bytes = ask->b < JIM_STORAGE_READ_MAX ? ask->b : JIM_STORAGE_READ_MAX;
        } else if (ask->op == JIM_ASK_STORAGE_WRITE) {
            bytes = ask->b;
        } else if (ask->op == JIM_ASK_STORAGE_CLOSE && p) {
            bytes = jim_modstore_head_bytes(); /* the header: as long as open said */
        }
        if (!(caps & JIM_MODFILE_CAP_STORAGE) || !has_storage() || !jim_modstore_id_ok(who->id)) {
            /* not declared, or it was given no table (no storage here, an id that names no folder): its table was
             * null, the queue forged */
            (void)storage_done(g, JIM_STORAGE_REFUSED);
        } else if (bytes && !jim_isolate_owns(who, p, bytes)) {
            (void)storage_done(g, JIM_STORAGE_REFUSED); /* not its own memory: nothing read from it or written there */
        } else {
            const int with_p = bytes || ask->op == JIM_ASK_STORAGE_WRITE;
            (void)storage_do(g, ask->op, ask->op == JIM_ASK_STORAGE_APPEND || ask->op == JIM_ASK_STORAGE_CLOSE ? 0 : ask->text,
                             with_p ? p : 0, ask->a, bytes);
        }
        return;
    }
    int32_t r = -1;
    if (!(caps & JIM_MODFILE_CAP_SAMPLES)) {
        r = -1;
    } else if (ask->op == JIM_ASK_SAMPLES_COUNT) {
        r = jim_samples_count(ask->text);
    } else if (ask->op == JIM_ASK_SAMPLES_ENTRY) {
        r = jim_isolate_owns(who, p, (uint32_t)sizeof(jim_sample_entry)) ? jim_samples_entry(ask->text, ask->a, p) : -1;
    } else if (ask->op == JIM_ASK_SAMPLES_READ) {
        const uint32_t max = ask->b < JIM_SAMPLES_READ_MAX ? ask->b : JIM_SAMPLES_READ_MAX;
        r = max && jim_isolate_owns(who, p, max) ? jim_samples_read(ask->text, ask->a, p, max) : -1;
    } else {
        return; /* no such request */
    }
    g->samples_state.result = r;
    g->samples_state.done++;
}

/* E271, E288: the system service's list of what is installed, for a utility that lists it (the stack): copies the
 * core makes each time a utility is given the table (its page opens: one utility is open at a time), so the utility
 * holds no pointer into another module's file and reads the list isolated as it does privileged. */
#define SYSTEM_INSTALLED (JIM_AUDIO_LISTED + JIM_UNITS) /* every module installed (audio.c's INSTALLED) */
static jim_system_installed system_installed[SYSTEM_INSTALLED] MAIN_LOOP_DATA;

JIM_COLD static uint32_t system_installed_fill(void)
{
    const jim_module *const *list = 0;
    uint32_t n = jim_audio_installed(&list);
    n = n < SYSTEM_INSTALLED ? n : SYSTEM_INSTALLED;
    for (uint32_t i = 0; i < n; i++) {
        const jim_module *m = list[i];
        jim_system_installed *out = &system_installed[i];
        /* -1: not a loaded module file (one a host linked in and added, a test's): the core's own code, privileged */
        const int privileged = jim_os_module_privileged(m);
        const uint32_t declared = privileged < 0 ? 0u : jim_os_module_capabilities(m); /* E276: declared is given */
        *out = (jim_system_installed){ .kind = (uint8_t)m->kind,
                                       .runs = (uint8_t)(privileged ? JIM_SYSTEM_PRIVILEGED : JIM_SYSTEM_ISOLATED),
                                       .state_size = m->state_size,
                                       .declared = declared,
                                       .changes = declared & JIM_MODFILE_CAPS_CHANGING };
        jim_str_copy(out->name, (int)sizeof out->name, m->name ? m->name : "");
    }
    return n;
}

JIM_COLD int jim_services_motion(const jim_module *m)
{
    for (uint32_t i = 0; i < motion_count; i++) {
        if (motion_given[i] == m) {
            return 1;
        }
    }
    return 0;
}

JIM_COLD int jim_services_motion_any(void)
{
    return motion_count != 0;
}

/* The capability a request needs (jim/modfile.h's bit), or 0: not a service's request. */
static uint32_t capability_of(uint8_t type)
{
    switch (type) {
    case JIM_ACTION_HOST_RADIO_TUNE:
    case JIM_ACTION_HOST_RADIO_SEEK:
    case JIM_ACTION_HOST_RADIO_DEEMPHASIS:
        return JIM_MODFILE_CAP_RADIO;
    case JIM_ACTION_HOST_INPUT_ROUTE:
    case JIM_ACTION_HOST_INPUT_GAIN:
    case JIM_ACTION_HOST_INPUT_MONITOR:
    case JIM_ACTION_HOST_INPUT_TAKE:
        return JIM_MODFILE_CAP_INPUT;
    case JIM_ACTION_SET_TEMPO:
    case JIM_ACTION_SET_METER:
    case JIM_ACTION_SET_RATE:
    case JIM_ACTION_START:
    case JIM_ACTION_STOP:
    case JIM_ACTION_ARM:
    case JIM_ACTION_RECORD:
    case JIM_ACTION_LOCATE:
    case JIM_ACTION_SET_GROOVE:
        return JIM_MODFILE_CAP_TRANSPORT;
    case JIM_ACTION_SET_SAFE_AREA:
        return JIM_MODFILE_CAP_SCREEN_SET;
    case JIM_ACTION_HOST_TIME_SET:
        return JIM_MODFILE_CAP_TIME_SET;
    case JIM_ACTION_HOST_EXPRESSION: /* (the whole row at once, _ALL, is the core's alone) */
        return JIM_MODFILE_CAP_EXPRESSION;
    case JIM_ACTION_HOST_MIDI_SEND:
        return JIM_MODFILE_CAP_MIDI;
    default:
        return 0;
    }
}

/* The set of tables that is `m`'s (given_for's), or null. From the audio path too (an isolated call's requests). */
static given_t *given_of(const jim_module *m)
{
    for (unsigned i = 0; m && i < GIVEN; i++) {
        if (given[i].m == m) {
            return &given[i];
        }
    }
    return 0;
}

int jim_services_request(const jim_module *who, const jim_action *a)
{
    const uint32_t needs = capability_of(a->type);
    if (!needs || !(jim_os_module_capabilities(who) & needs)) {
        return -1;
    }
    uint8_t from = 0;
    if (needs == JIM_MODFILE_CAP_TRANSPORT) { /* who asked: the module whose call it was, whatever it wrote */
        const given_t *g = given_of(who);
        if (!g) {
            return -1;
        }
        from = g->transport.who;
    } else if (needs == JIM_MODFILE_CAP_SCREEN_SET) {
        const uint32_t v = (uint32_t)a->value;
        if (!safe_area_ok(v & 0xFFu, (v >> 8) & 0xFFu, (v >> 16) & 0xFFu, v >> 24)) {
            return -1;
        }
    } else if (needs == JIM_MODFILE_CAP_TIME_SET && !jim_date_packed_ok((uint32_t)a->value)) {
        return -1; /* E278: a queue written by hand: not a time the clock may be set to */
    }
    if (needs == JIM_MODFILE_CAP_MIDI) { /* E313: a queue written by hand: only a message a module may send, and
                                           * from the main loop only so many a pass, as a privileged module's */
        if (!jim_state_midi_ok((uint32_t)a->value)) {
            return -1;
        }
        if (!jim_audio_in_path()) {
            if (sv.midi_asked >= JIM_MIDI_SENDS_A_PASS) {
                return -1;
            }
            sv.midi_asked++;
        }
        return jim_audio_request(a->type, a->value);
    }
    if (needs == JIM_MODFILE_CAP_EXPRESSION) { /* E283: its own channel's, by its type, whatever it wrote */
        const int channel = jim_services_style_channel(who->kind);
        if (channel < 0) {
            return -1;
        }
        return jim_audio_request(a->type, (int32_t)(((uint32_t)a->value & 0x00FFFFFFu) | ((uint32_t)channel << 24)));
    }
    return jim_audio_request_from(a->type, a->value, from);
}

/* ---- what a module is given ---- */

JIM_COLD static int has_radio(void)
{
    uint16_t freq;
    uint8_t rssi, snr, busy;
    return jim_hal_radio_status(&freq, &rssi, &snr, &busy) == 0;
}

JIM_COLD static int has_clock(void)
{
    jim_hal_datetime now;
    return jim_hal_clock(&now) == 0;
}

/* `m`'s own set of tables: the one it has, or the next free one after the last taken, filled in. Null: none is free. */
JIM_COLD static given_t *given_for(const jim_module *m)
{
    given_t *g = given_of(m);
    for (unsigned n = 1; !g && m && n <= GIVEN; n++) {
        const unsigned i = (sv.given_last + n) % GIVEN;
        if (!given[i].m) {
            g = &given[i];
            sv.given_last = i;
            g->m = m;
        }
    }
    if (g) {
        g->transport = transport_table;
        g->transport.who = (uint8_t)(1u + (unsigned)(g - given));
        g->system = (jim_system_service){ &jim_service_system, m->id, jim_os_module_version(m), 0, 0, 0 };
        g->storage = (jim_storage_service){ &g->storage_state, storage_list, storage_read, storage_write,
                                            storage_remove, storage_open, storage_append, storage_close };
        g->samples = (jim_samples){ iso_samples_count, iso_samples_entry, iso_samples_read, iso_samples_indexing,
                                    &g->samples_state };
    }
    return g;
}

JIM_COLD void jim_services_forget(const jim_module *m)
{
    given_t *g = given_of(m);
    if (g) {
        g->m = 0; /* its tables stay as they are until another module takes the set */
        if (grower == g) { /* issue #78: the file it was writing as it grew, dropped: the old one stays */
            jim_modstore_drop();
            grower = 0;
        }
    }
    for (uint32_t i = 0; i < motion_count; i++) {
        if (motion_given[i] == m) {
            motion_given[i] = motion_given[--motion_count];
            break;
        }
    }
}

JIM_COLD void jim_services_config(const jim_module *m, jim_module_config *config)
{
    const uint32_t caps = jim_os_module_capabilities(m);
    if (!sv.ready) { /* a module put before jim_os_start (the platform's modules folder) */
        starting_values();
    }
    given_t *g = caps & (JIM_MODFILE_CAP_TRANSPORT | JIM_MODFILE_CAP_SYSTEM | JIM_MODFILE_CAP_STORAGE |
                         JIM_MODFILE_CAP_SAMPLES)
                     ? given_for(m) : 0;
    config->transport = g && (caps & JIM_MODFILE_CAP_TRANSPORT) ? &g->transport : 0; /* every platform has the song */
    config->system = g && (caps & JIM_MODFILE_CAP_SYSTEM) ? &g->system : 0;
    if (config->system && m->kind == JIM_MODULE_UTILITY) { /* what is installed: a utility's to list (the stack) */
        g->system.installed_count = system_installed_fill(); /* E271: and how each runs, what it declares */
        g->system.installed = system_installed;
        g->system.capability = jim_os_capability_name;
    }
    /* E283: its channel's expression: an instrument's to read, an expression module's to show and ask of */
    const int style = caps & JIM_MODFILE_CAP_EXPRESSION ? jim_services_style_channel(m->kind) : -1;
    config->expression = style >= 0 ? &expression_tables[style] : 0;
    config->screen = caps & JIM_MODFILE_CAP_SCREEN ? &screen_table : 0; /* and a screen */
    /* E258: its only request is the safe area, and the core refuses one leaving less than half the screen (os.c) */
    config->screen_set = caps & JIM_MODFILE_CAP_SCREEN_SET ? &screen_set_table : 0;
    config->radio = (caps & JIM_MODFILE_CAP_RADIO) && has_radio() ? &radio_table : 0;
    config->power = (caps & JIM_MODFILE_CAP_POWER) && jim_hal_battery_percent() != JIM_HAL_NO_BATTERY ? &power_table : 0;
    config->time = caps & JIM_MODFILE_CAP_TIME ? &time_table : 0; /* every platform counts the time since start */
    /* E278: its only request is a date and a time, which the core checks; only where there is a clock to set */
    config->time_set = (caps & JIM_MODFILE_CAP_TIME_SET) && has_clock() ? &time_set_table : 0;
    config->input = caps & JIM_MODFILE_CAP_INPUT ? &input_table : 0; /* every platform has the input channel */
    config->output = caps & JIM_MODFILE_CAP_OUTPUT ? &output_table : 0; /* and the master */
    if (config->output) {
        jim_audio_meter_output(); /* E247: the master's level is measured from the first module that may read it */
    }
    /* E270: its own folder, data/<id>/, on a platform with storage, for an id that can name a folder. E276: no
     * grant stands before it, and JimOS sets no size limit and no ration of writes (the owner, 2026-12-09). What
     * holds: the folder and the names (modstore.c: nothing outside data/<id>/ is reached), an isolated module's
     * pointers (jim_services_ask: its own memory only), and where a request may come from (idle, background). */
    config->storage = g && (caps & JIM_MODFILE_CAP_STORAGE) && has_storage() && jim_modstore_id_ok(m->id) ? &g->storage
                                                                                                          : 0;
    /* E272: the sample library and the unit's motion, by capability as every service (they were given to every
     * module, and by flag) */
    config->samples = caps & JIM_MODFILE_CAP_SAMPLES ? &jim_samples_library : 0;
    config->motion = caps & JIM_MODFILE_CAP_MOTION ? jim_audio_motion() : 0;
    /* E285: the multitrack's tracks, to whoever declares them (the multitrack writes them, the others read); the
     * album's ring to a recorder (its big memory is the ring: audio.c) */
    config->tracks = !(caps & JIM_MODFILE_CAP_TRACKS) ? 0
                     : m->kind != JIM_MODULE_MULTITRACK ? &tracks_table
                     : has_storage()                    ? &multitrack_song_table
                                                        : &multitrack_table;
    config->album = (caps & JIM_MODFILE_CAP_ALBUM) && m->kind == JIM_MODULE_RECORDER ? &album_table : 0;
    /* E313: USB MIDI: what arrives and messages out. Every platform has the ring (the simulator's `midi` command
     * fills it); where no USB MIDI is, nothing arrives and what is sent goes nowhere */
    config->midi = caps & JIM_MODFILE_CAP_MIDI ? &midi_table : 0;
    config->sends = caps & JIM_MODFILE_CAP_SENDS ? &sends_table : 0; /* E357 */
    config->usb_out = caps & JIM_MODFILE_CAP_USB_OUT ? &usb_out_table : 0; /* issue #124 */
    config->history = caps & JIM_MODFILE_CAP_HISTORY ? &history_table : 0; /* issue #127 */
    /* E356: the live sound's and the tracks' levels, measured from the first module given them (as the master's) */
    config->levels = caps & JIM_MODFILE_CAP_LEVELS ? &levels_table : 0;
    if (config->levels) {
        jim_audio_meter_levels();
    }
    if (config->motion && !jim_services_motion(m) && motion_count < MOTION) {
        motion_given[motion_count++] = m;
    }
}

JIM_COLD void jim_services_isolated(const jim_module *m, jim_module_config *config)
{
    given_t *own = given_of(m);
    if (own && config->storage) { /* E270: its requests through its call's queue of asks */
        own->storage = (jim_storage_service){ &own->storage_state, iso_storage_list, iso_storage_read,
                                              iso_storage_write, iso_storage_remove, iso_storage_open,
                                              iso_storage_append, iso_storage_close };
    }
    config->samples = own && config->samples ? &own->samples : 0; /* E272: the library, asked the same way */
    if (config->tracks && m->kind == JIM_MODULE_MULTITRACK) {
        /* E285: the one that writes them: lent in its call's exchange */
        config->tracks = config->tracks->song ? &iso_multitrack_song_table : &iso_multitrack_table;
    }
    config->radio = config->radio ? &iso_radio_table : 0;
    config->input = config->input ? &iso_input_table : 0;
    config->screen_set = config->screen_set ? &iso_screen_set_table : 0;
    config->time_set = config->time_set ? &iso_time_set_table : 0;
    config->expression = config->expression ? &iso_expression_tables[config->expression->state->channel] : 0;
    config->midi = config->midi ? &iso_midi_table : 0;
    config->sends = config->sends ? &iso_sends_table : 0;
    config->usb_out = config->usb_out ? &iso_usb_out_table : 0;
    config->album = config->album ? &iso_album_table : 0; /* E360: its name asked through the call's queue */
    config->history = config->history ? &iso_history_table : 0; /* issue #127: its steps, the same way */
    for (unsigned i = 0; i < GIVEN; i++) { /* its own set: the transport's requests through the queue. The system's
                                             * list of what is installed stays (E288): the core's copies, and a
                                             * function that reads the core's constants, nothing of another module's */
        if ((config->transport == &given[i].transport || config->system == &given[i].system) && given[i].m) {
            const uint8_t who = given[i].transport.who;
            given[i].transport = iso_transport_table;
            given[i].transport.who = who;
        }
    }
}

/* ---- the main loop ---- */

JIM_COLD void jim_services_init(uint32_t now_ms)
{
    starting_values();
    sv.radio_poll = 0;
    sv.radio_next = now_ms;
    sv.power_next = now_ms;
    sv.low = sv.usb = 0;
    sv.time_next = now_ms;
    sv.clock_asked = sv.clock_landing = 0;
    sv.up_last_ms = now_ms;
    sv.up_ms = 0;
    sv.output_next = now_ms;
    sv.system_next = now_ms;
    jim_services_tick(now_ms); /* the states as the platform has them now, before any module reads one */
}

JIM_COLD void jim_services_radio_asked(void)
{
    if (jim_service_radio.freq) {
        (void)jim_hal_radio_tune(jim_service_radio.freq); /* powered up again: tuned where it was */
    }
    sv.radio_poll = 1;
}

/* E212, E243: the receiver's requests (the radio service's tune and seek, through the reducer) handed to the platform,
 * and what it reports into the service's state: asked right after a request, and every 100 ms while the input's route
 * is the radio. Issue #66: a de-emphasis, handed on whatever the route (the receiver keeps it for its next power-up),
 * is the state's once the platform has taken it. */
JIM_COLD static void radio_step(uint32_t now_ms)
{
    uint8_t type, us;
    int32_t value;
    if (jim_audio_radio_deemphasis(&us) && us != jim_service_radio.deemphasis) {
        if (jim_hal_radio_deemphasis(us) == 0) {
            jim_service_radio.deemphasis = us;
            jim_hal_log(JIM_LOG_INFO, "radio", us == JIM_RADIO_DEEMPHASIS_50 ? "de-emphasis 50 us" : "de-emphasis 75 us");
        }
    }
    if (jim_audio_radio_request(&type, &value)) {
        if (type == JIM_ACTION_HOST_RADIO_TUNE) {
            (void)jim_hal_radio_tune((uint16_t)value);
        } else {
            (void)jim_hal_radio_seek(value > 0);
        }
        sv.radio_poll = 1;
    }
    if (!sv.radio_poll &&
        (jim_signal_get(JIM_SIGNAL_INPUT_ROUTE) != (int32_t)JIM_ROUTE_RADIO || (int32_t)(now_ms - sv.radio_next) < 0)) {
        return;
    }
    sv.radio_poll = 0;
    sv.radio_next = now_ms + RADIO_POLL_MS;
    uint16_t freq;
    uint8_t rssi, snr, busy;
    if (jim_hal_radio_status(&freq, &rssi, &snr, &busy) == 0) {
        jim_service_radio.freq = freq; /* each field whole: a reader on the audio path sees the old or the new */
        jim_service_radio.rssi = rssi;
        jim_service_radio.snr = snr;
        jim_service_radio.busy = busy != 0;
        jim_signal_set(JIM_SIGNAL_RADIO, (int32_t)((uint32_t)freq | (uint32_t)rssi << 16 | ((uint32_t)snr & 0x7Fu) << 24 |
                                                   (busy ? 0x80000000u : 0u)));
    }
}

/* E244: the power service's state, from the core's battery and charging signals (os.c feeds them from the platform
 * once a second) and what the platform says besides: low, and the USB cable (E277: power on it, a computer talking on
 * it). A battery that charges is on cable power whatever the platform reads, and that is all there is to go by where
 * the platform can't tell. */
JIM_COLD static void power_step(uint32_t now_ms)
{
    if ((int32_t)(now_ms - sv.power_next) >= 0) {
        const int usb = jim_hal_usb_power();
        sv.power_next = now_ms + POWER_POLL_MS;
        sv.low = jim_hal_battery_low() != 0;
        jim_hal_battery b; /* E483: what the gauge counts */
        if (jim_hal_battery_charge(&b) != 0) {
            b = (jim_hal_battery){ 0, 0, 0 };
        }
        const int32_t ma = b.current_ma;
        jim_service_power.current_ma = (int16_t)(ma > 32767 ? 32767 : ma < -32767 ? -32767 : ma);
        jim_service_power.charge_mah = (uint16_t)(b.charge_mah < 0 ? 0 : b.charge_mah > 8191 ? 8191 : b.charge_mah);
        jim_service_power.capacity_mah = (uint16_t)(b.capacity_mah < 0      ? 0
                                                    : b.capacity_mah > 8191 ? 8191
                                                                            : b.capacity_mah);
        sv.computer = usb > 0 && (usb & JIM_HAL_USB_COMPUTER) != 0;
        sv.usb = sv.computer || (usb > 0 && (usb & JIM_HAL_USB_POWER) != 0);
    }
    const int32_t percent = jim_signal_get(JIM_SIGNAL_BATTERY);
    const int charging = jim_signal_get(JIM_SIGNAL_CHARGING) == 1;
    jim_service_power.percent = (int8_t)(percent < 0 ? -1 : percent > 100 ? 100 : percent);
    jim_service_power.charging = (uint8_t)charging;
    jim_service_power.low = sv.low;
    jim_service_power.usb = (uint8_t)(sv.usb || charging);
    jim_service_power.computer = sv.computer;
    jim_signal_set(JIM_SIGNAL_POWER,
                   (int32_t)((uint32_t)jim_service_power.low | (uint32_t)jim_service_power.usb << 1 |
                             (uint32_t)jim_service_power.computer << 2 | (uint32_t)jim_service_power.charge_mah << 3 |
                             (uint32_t)(uint16_t)jim_service_power.current_ma << 16));
}

/* 0 Monday .. 6 Sunday (Sakamoto's method; main loop: its divisions are by constants). */
JIM_COLD static uint8_t weekday_of(uint32_t y, uint32_t m, uint32_t d)
{
    static const uint8_t t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 1u || m > 12u) {
        return 0;
    }
    y -= m < 3u;
    return (uint8_t)((y + y / 4u - y / 100u + y / 400u + t[m - 1u] + d + 6u) % 7u);
}

/* E278: a time for the clock that the reducer let through (the time-set service's request, or the platform's own
 * asker), handed to the platform. Its clock takes it over later passes (jim/hal.h): while an earlier one is still
 * landing this one waits, and the whole seconds it waited are added before it is handed over. When the platform says
 * how it went, the clock is read at once: the time service's state and its signal follow. */
JIM_COLD static void clock_step(uint32_t now_ms)
{
    int32_t value;
    if (jim_audio_time_set(&value)) { /* the last one asked wins */
        sv.clock_value = (uint32_t)value;
        sv.clock_ms = now_ms;
        sv.clock_asked = 1;
    }
    if (sv.clock_landing && jim_hal_clock_set(0) != JIM_CLOCK_SET_PENDING) {
        sv.clock_landing = 0;
        sv.time_next = now_ms;
        if (jim_hal_clock_set(0) != JIM_CLOCK_SET_ACCEPTED) {
            jim_hal_log(JIM_LOG_WARN, "time", "the clock wasn't set: the platform's clock didn't take it");
        }
    }
    if (!sv.clock_asked || sv.clock_landing) {
        return;
    }
    const uint32_t v = sv.clock_value, waited = (now_ms - sv.clock_ms + 500u) / 1000u;
    const uint32_t seconds = ((v >> 12) & 31u) * 3600u + ((v >> 6) & 63u) * 60u + (v & 63u) + waited;
    jim_hal_datetime to = { .hour = (uint8_t)(seconds / 3600u % 24u), .minute = (uint8_t)(seconds / 60u % 60u),
                            .second = (uint8_t)(seconds % 60u) };
    jim_date_from_days((v >> 17) + seconds / 86400u, &to.year, &to.month, &to.day);
    const int r = jim_hal_clock_set(&to);
    if (r == JIM_CLOCK_SET_PENDING) {
        return; /* asked again next pass */
    }
    sv.clock_asked = 0;
    if (r != JIM_CLOCK_SET_ACCEPTED) {
        jim_hal_log(JIM_LOG_WARN, "time", "the clock wasn't set: the platform refused the time");
        return;
    }
    sv.clock_landing = 1;
    char line[64], n[12];
    const uint32_t parts[6] = { to.year, to.month, to.day, to.hour, to.minute, to.second };
    jim_str_copy(line, sizeof line, "the clock set to ");
    for (unsigned i = 0; i < 6u; i++) {
        jim_decimal(n, (int32_t)parts[i]);
        jim_str_append(line, sizeof line, parts[i] < 10u ? "0" : "");
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, i < 2u ? "-" : i == 2u ? " " : i < 5u ? ":" : "");
    }
    jim_hal_log(JIM_LOG_INFO, "time", line);
}

/* E245: the time service's state: the seconds since start counted from the passes' clock, the date and the time of day
 * from the platform's real-time clock. The signal follows the minute. */
JIM_COLD static void time_step(uint32_t now_ms)
{
    sv.up_ms += now_ms - sv.up_last_ms;
    sv.up_last_ms = now_ms;
    if (sv.up_ms >= 1000u) {
        jim_service_time.uptime_s += sv.up_ms / 1000u;
        sv.up_ms %= 1000u;
    }
    clock_step(now_ms);
    if ((int32_t)(now_ms - sv.time_next) < 0) {
        return;
    }
    sv.time_next = now_ms + TIME_POLL_MS;
    jim_hal_datetime d;
    jim_time_status *t = &jim_service_time;
    if (jim_hal_clock(&d) != 0) { /* no clock here: the year 0, never set; only the time since start */
        t->year = 0;
        t->month = t->day = t->hour = t->minute = t->second = t->weekday = t->set = 0;
        t->day_seconds = 0;
        jim_signal_set(JIM_SIGNAL_TIME, 0);
        return;
    }
    t->year = d.year;
    t->month = d.month;
    t->day = d.day;
    t->hour = d.hour;
    t->minute = d.minute;
    t->second = d.second;
    t->weekday = weekday_of(d.year, d.month, d.day);
    t->set = d.set != 0;
    t->day_seconds = (uint32_t)d.hour * 3600u + (uint32_t)d.minute * 60u + d.second;
    jim_signal_set(JIM_SIGNAL_TIME, (int32_t)((uint32_t)d.hour * 60u + d.minute) | (int32_t)d.day << 11 |
                                        (int32_t)d.month << 16 | (int32_t)((d.year - 2000u) & 0xFFu) << 20 |
                                        (int32_t)(d.set != 0) << 28);
}

/* E246: the input service's cable, from the jacks' signal (the rest of its state is the audio path's: audio.c). */
JIM_COLD static void input_step(void)
{
    const int32_t jacks = jim_signal_get(JIM_SIGNAL_JACKS);
    jim_service_input.cable = jacks > 0 && (jacks & JIM_JACK_IN);
}

/* E247: the output service's state: the speaker and the jack from their signals; the volume knob and
 * the load meter asked ten times a second. The knob's position is a signal (it moves when a hand moves it); the load
 * and the peak are not. */
JIM_COLD static void output_step(uint32_t now_ms)
{
    const int32_t jacks = jim_signal_get(JIM_SIGNAL_JACKS);
    jim_output_status *o = &jim_service_output;
    o->speaker = jim_signal_get(JIM_SIGNAL_SPEAKER) != 0;
    o->cable = jacks > 0 && (jacks & JIM_JACK_OUT);
    if ((int32_t)(now_ms - sv.output_next) < 0) {
        return;
    }
    sv.output_next = now_ms + OUTPUT_POLL_MS;
    const int volume = jim_hal_volume();
    o->volume = (int16_t)(volume < 0 ? -1 : volume > 1000 ? 1000 : volume);
    jim_signal_set(JIM_SIGNAL_VOLUME, o->volume);
    o->load = (int16_t)(jim_os_cpu_metered() ? (int32_t)jim_os_cpu_total() : -1);
}

/* E258: the screen service's state: the screen and its safe area as the UI kit has them (the shell sets both: at start
 * from the platform, then whatever a screen-set request asked), and the panel's refreshes. The safe area is the
 * signal; the refreshes count all the time and aren't one. */
JIM_COLD static void screen_step(void)
{
    const jim_rect screen = jim_ui_screen(), safe = jim_ui_safe();
    jim_screen_status *s = &jim_service_screen;
    const int w = screen.x1 > 0 ? screen.x1 : 0, h = screen.y1 > 0 ? screen.y1 : 0;
    const int x0 = safe.x0 < 0 ? 0 : safe.x0 > w ? w : safe.x0, y0 = safe.y0 < 0 ? 0 : safe.y0 > h ? h : safe.y0;
    const int x1 = safe.x1 > w ? w : safe.x1 < x0 ? x0 : safe.x1, y1 = safe.y1 > h ? h : safe.y1 < y0 ? y0 : safe.y1;
    s->width = (uint16_t)w;
    s->height = (uint16_t)h;
    s->safe_x0 = (uint16_t)x0;
    s->safe_y0 = (uint16_t)y0;
    s->safe_x1 = (uint16_t)x1;
    s->safe_y1 = (uint16_t)y1;
    uint32_t period = 0;
    s->refreshes = jim_hal_refreshes(&period);
    s->refresh_us = period;
    jim_signal_set(JIM_SIGNAL_SCREEN, (int32_t)((uint32_t)x0 | (uint32_t)y0 << 8 | (uint32_t)(w - x1) << 16 |
                                                (uint32_t)(h - y1) << 24));
}

/* E259: the system service's state: the memory still free, asked once a second. Not a signal: it moves with every
 * module put or taken away, which is not a reason to draw every page again (a page showing it says `animating`). */
JIM_COLD static void system_step(uint32_t now_ms)
{
    if ((int32_t)(now_ms - sv.system_next) < 0) {
        return;
    }
    sv.system_next = now_ms + SYSTEM_POLL_MS;
    jim_system_status *s = &jim_service_system;
    uint32_t free_bytes = 0, size = 0;
    jim_mem_fast_free(&free_bytes, &size);
    s->fast_free = free_bytes;
    s->fast_bytes = size;
    s->big_free = jim_mem_big_largest();
}

JIM_COLD void jim_services_tick(uint32_t now_ms)
{
    sv.midi_asked = 0; /* E313: a new pass, a new ration of sends */
    jim_services_midi_counted(0, 0); /* and what the reducer dropped since */
    input_step();
    output_step(now_ms);
    screen_step();
    system_step(now_ms);
    radio_step(now_ms);
    power_step(now_ms);
    time_step(now_ms);
}
