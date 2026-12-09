/* The services (services.h; ADR 0020, section 2): the radio, the power, the time, the input and the output, each a
 * state the core keeps current, requests the core checks and carries out, and a signal that follows its state.
 *
 * Who may ask: a privileged module is called directly and holds the core's own table, whose requests post at once; an
 * isolated module holds the isolated table, whose requests only write its call's queue (isolate.c), and the core posts
 * them after the call if that module's file declared the capability (jim_services_request). Either way the request is
 * one of state.h's host actions: the reducer decides, the main loop carries out what needs the platform. */
#include "services.h"

#include "audio.h"
#include "signal.h"
#include "state.h"
#include "jim/hal.h"
#include "jim/isolate.h"
#include "jim/modfile.h"
#include "jim/os.h"

#if defined(__bfin__)
#define MAIN_LOOP_DATA __attribute__((section(".sdram"))) /* written by the main loop, read now and then: SDRAM, zeroed */
#else
#define MAIN_LOOP_DATA
#endif

#define RADIO_POLL_MS 100u  /* how often the receiver is asked while it is the input */
#define POWER_POLL_MS 1000u /* the platform's battery facts the signals don't carry (low, USB power) */
#define TIME_POLL_MS 200u   /* the real-time clock: a second is never shown more than this late */
#define OUTPUT_POLL_MS 100u /* the volume knob and the load meter */

/* No initialisers (.sdram is zeroed at start; L1's data is nearly full): starting_values sets them before the first
 * module is given one. */
jim_radio_status jim_service_radio MAIN_LOOP_DATA;
jim_power_status jim_service_power MAIN_LOOP_DATA;
jim_time_status jim_service_time MAIN_LOOP_DATA;
/* The audio path writes this one every chunk (audio.c): fast memory, and the audio path's to start. */
jim_input_status jim_service_input;
jim_output_status jim_service_output; /* its peak is the audio path's */

static struct {
    uint8_t ready;       /* the states hold their starting values */
    uint32_t radio_next; /* ms: when to ask the receiver again while the route is the radio */
    uint8_t radio_poll;  /* ask it now (a request was handed to it, or it became the input) */
    uint32_t power_next; /* ms: when to ask the platform about the battery again */
    uint8_t low, usb;    /* what it said */
    uint32_t time_next;  /* ms: when to read the clock again */
    uint32_t up_last_ms; /* the time since start, counted from the passes' own clock (which wraps: 49 days) */
    uint32_t up_ms;      /* milliseconds of it not yet a second */
    uint32_t output_next; /* ms: when to read the volume knob and the load again */
} sv MAIN_LOOP_DATA;

/* The states before the platform has said anything: the band's limits, a battery not known yet, no date. */
JIM_COLD static void starting_values(void)
{
    jim_service_radio = (jim_radio_status){ 0, JIM_RADIO_FREQ_MIN, JIM_RADIO_FREQ_MAX, 0, 0, 0 };
    jim_service_power = (jim_power_status){ -1, 0, 0, 0 };
    jim_service_time = (jim_time_status){ 0 };
    jim_service_output.speaker = 1;
    jim_service_output.volume = -1;
    jim_service_output.load = -1;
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

static const jim_input_service input_table = { &jim_service_input, input_set_route, input_set_gain, input_set_monitor,
                                               input_take_sample };
static const jim_input_service iso_input_table = { &jim_service_input, iso_input_set_route, iso_input_set_gain,
                                                   iso_input_set_monitor, iso_input_take_sample };
static const jim_radio_service radio_table = { &jim_service_radio, radio_tune, radio_seek };
static const jim_radio_service iso_radio_table = { &jim_service_radio, iso_radio_tune, iso_radio_seek };
/* Read only: one table for a privileged and an isolated module alike (its state is the core's, readable by both). */
static const jim_power_service power_table = { &jim_service_power };
static const jim_time_service time_table = { &jim_service_time };
static const jim_output_service output_table = { &jim_service_output };

/* The capability a request needs (jim/modfile.h's bit), or 0: not a service's request. */
static uint32_t capability_of(uint8_t type)
{
    switch (type) {
    case JIM_ACTION_HOST_RADIO_TUNE:
    case JIM_ACTION_HOST_RADIO_SEEK:
        return JIM_MODFILE_CAP_RADIO;
    case JIM_ACTION_HOST_INPUT_ROUTE:
    case JIM_ACTION_HOST_INPUT_GAIN:
    case JIM_ACTION_HOST_INPUT_MONITOR:
    case JIM_ACTION_HOST_INPUT_TAKE:
        return JIM_MODFILE_CAP_INPUT;
    default:
        return 0;
    }
}

int jim_services_request(const jim_module *who, const jim_action *a)
{
    const uint32_t needs = capability_of(a->type);
    if (!needs || !(jim_os_module_capabilities(who) & needs)) {
        return -1;
    }
    return jim_audio_request(a->type, a->value);
}

/* ---- what a module is given ---- */

JIM_COLD static int has_radio(void)
{
    uint16_t freq;
    uint8_t rssi, snr, busy;
    return jim_hal_radio_status(&freq, &rssi, &snr, &busy) == 0;
}

JIM_COLD void jim_services_config(const jim_module *m, jim_module_config *config)
{
    const uint32_t caps = jim_os_module_capabilities(m);
    if (!sv.ready) { /* a module put before jim_os_start (the platform's modules folder) */
        starting_values();
    }
    config->radio = (caps & JIM_MODFILE_CAP_RADIO) && has_radio() ? &radio_table : 0;
    config->power = (caps & JIM_MODFILE_CAP_POWER) && jim_hal_battery_percent() != JIM_HAL_NO_BATTERY ? &power_table : 0;
    config->time = caps & JIM_MODFILE_CAP_TIME ? &time_table : 0; /* every platform counts the time since start */
    config->input = caps & JIM_MODFILE_CAP_INPUT ? &input_table : 0; /* every platform has the input channel */
    config->output = caps & JIM_MODFILE_CAP_OUTPUT ? &output_table : 0; /* and the master */
    if (config->output) {
        jim_audio_meter_output(); /* E247: the master's level is measured from the first module that may read it */
    }
}

JIM_COLD void jim_services_isolated(jim_module_config *config)
{
    config->radio = config->radio ? &iso_radio_table : 0;
    config->input = config->input ? &iso_input_table : 0;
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
    sv.up_last_ms = now_ms;
    sv.up_ms = 0;
    sv.output_next = now_ms;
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
 * is the radio. */
JIM_COLD static void radio_step(uint32_t now_ms)
{
    uint8_t type;
    int32_t value;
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
 * once a second) and what the platform says besides: low, and on USB power (a computer's traffic, or charging). */
JIM_COLD static void power_step(uint32_t now_ms)
{
    if ((int32_t)(now_ms - sv.power_next) >= 0) {
        sv.power_next = now_ms + POWER_POLL_MS;
        sv.low = jim_hal_battery_low() != 0;
        sv.usb = jim_hal_usb_power() == 1;
    }
    const int32_t percent = jim_signal_get(JIM_SIGNAL_BATTERY);
    const int charging = jim_signal_get(JIM_SIGNAL_CHARGING) == 1;
    jim_service_power.percent = (int8_t)(percent < 0 ? -1 : percent > 100 ? 100 : percent);
    jim_service_power.charging = (uint8_t)charging;
    jim_service_power.low = sv.low;
    jim_service_power.usb = (uint8_t)(sv.usb || charging);
    jim_signal_set(JIM_SIGNAL_POWER, jim_service_power.low | jim_service_power.usb << 1);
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

/* E245: the time service's state: the seconds since start counted from the passes' clock, the date and the time of day
 * from the platform's real-time clock (read only). The signal follows the minute. */
JIM_COLD static void time_step(uint32_t now_ms)
{
    sv.up_ms += now_ms - sv.up_last_ms;
    sv.up_last_ms = now_ms;
    if (sv.up_ms >= 1000u) {
        jim_service_time.uptime_s += sv.up_ms / 1000u;
        sv.up_ms %= 1000u;
    }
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

/* E247: the output service's state: the speaker, the jack and what USB carries from their signals; the volume knob and
 * the load meter asked ten times a second. The knob's position is a signal (it moves when a hand moves it); the load
 * and the peak are not. */
JIM_COLD static void output_step(uint32_t now_ms)
{
    const int32_t jacks = jim_signal_get(JIM_SIGNAL_JACKS);
    jim_output_status *o = &jim_service_output;
    o->speaker = jim_signal_get(JIM_SIGNAL_SPEAKER) != 0;
    o->cable = jacks > 0 && (jacks & JIM_JACK_OUT);
    o->usb_input = jim_signal_get(JIM_SIGNAL_USB_OUT) != 0;
    if ((int32_t)(now_ms - sv.output_next) < 0) {
        return;
    }
    sv.output_next = now_ms + OUTPUT_POLL_MS;
    const int volume = jim_hal_volume();
    o->volume = (int16_t)(volume < 0 ? -1 : volume > 1000 ? 1000 : volume);
    jim_signal_set(JIM_SIGNAL_VOLUME, o->volume);
    o->load = (int16_t)(jim_os_cpu_metered() ? (int32_t)jim_os_cpu_total() : -1);
}

JIM_COLD void jim_services_tick(uint32_t now_ms)
{
    input_step();
    output_step(now_ms);
    radio_step(now_ms);
    power_step(now_ms);
    time_step(now_ms);
}
