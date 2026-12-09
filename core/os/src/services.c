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

#define RADIO_POLL_MS 100u /* how often the receiver is asked while it is the input */

jim_radio_status jim_service_radio = { 0, JIM_RADIO_FREQ_MIN, JIM_RADIO_FREQ_MAX, 0, 0, 0 };

static struct {
    uint32_t radio_next; /* ms: when to ask the receiver again while the route is the radio */
    uint8_t radio_poll;  /* ask it now (a request was handed to it, or it became the input) */
} sv;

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

static const jim_radio_service radio_table = { &jim_service_radio, radio_tune, radio_seek };
static const jim_radio_service iso_radio_table = { &jim_service_radio, iso_radio_tune, iso_radio_seek };

/* The capability a request needs (jim/modfile.h's bit), or 0: not a service's request. */
static uint32_t capability_of(uint8_t type)
{
    switch (type) {
    case JIM_ACTION_HOST_RADIO_TUNE:
    case JIM_ACTION_HOST_RADIO_SEEK:
        return JIM_MODFILE_CAP_RADIO;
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
    config->radio = (caps & JIM_MODFILE_CAP_RADIO) && has_radio() ? &radio_table : 0;
}

JIM_COLD void jim_services_isolated(jim_module_config *config)
{
    config->radio = config->radio ? &iso_radio_table : 0;
}

/* ---- the main loop ---- */

JIM_COLD void jim_services_init(uint32_t now_ms)
{
    jim_service_radio = (jim_radio_status){ 0, JIM_RADIO_FREQ_MIN, JIM_RADIO_FREQ_MAX, 0, 0, 0 };
    sv.radio_poll = 0;
    sv.radio_next = now_ms;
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

JIM_COLD void jim_services_tick(uint32_t now_ms)
{
    radio_step(now_ms);
}
