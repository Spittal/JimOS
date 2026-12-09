/* The services (ADR 0020, E243-E247; core/os/src/services.c): each given only with its capability and where the
 * platform has it, its state kept current from the platform and the signals, its requests checked and posted as the
 * host's actions (a privileged module's at once, an isolated module's after its call and only with the capability),
 * its signal moving when its state does. services.c compiled here alone, with what it asks of the rest of the core
 * (the audio path's queue, the isolation's, the loader's capabilities) and the platform stubbed; the signals are the
 * core's own (signal.c). */
#include "../core/os/src/services.c"

#include "support/test.h"

/* ---- the rest of the core, stubbed ---- */

static uint32_t caps;
uint32_t jim_os_module_capabilities(const jim_module *m)
{
    (void)m;
    return caps;
}

static jim_action posted[16], queued[16]; /* jim_audio_request's, and an isolated call's queue */
static unsigned posts, queue_used;
static int queue_full;

int jim_audio_request(uint8_t type, int32_t value)
{
    if (posts >= 16u || queue_full || type < JIM_ACTION_COUNT || type >= JIM_ACTION_HOST_COUNT) {
        return -1;
    }
    posted[posts++] = (jim_action){ type, 0, 0, value };
    return 0;
}

int jim_isolate_request(uint8_t type, int32_t value)
{
    if (queue_used >= 16u) {
        return -1;
    }
    queued[queue_used++] = (jim_action){ type, 0, 0, value };
    return 0;
}

/* After an isolated call: its queue handed to the services, as isolate.c's end() does. */
static void call_ended(const jim_module *who)
{
    for (unsigned i = 0; i < queue_used; i++) {
        (void)jim_services_request(who, &queued[i]);
    }
    queue_used = 0;
}

static uint8_t radio_type; /* the reducer's answer for the main loop (jim_audio_radio_request): one waiting, or 0 */
static int32_t radio_value;
int jim_audio_radio_request(uint8_t *type, int32_t *value)
{
    if (!radio_type) {
        return 0;
    }
    *type = radio_type;
    *value = radio_value;
    radio_type = 0;
    return 1;
}

/* ---- the platform ---- */

typedef struct {
    int has;
    uint16_t freq;
    uint8_t rssi, snr, busy;
    unsigned tunes, seeks, asked;
    int seek_up;
} hal_radio_t;
static hal_radio_t hal_radio;

int jim_hal_radio_tune(uint16_t freq)
{
    hal_radio.tunes++;
    hal_radio.freq = freq;
    return hal_radio.has ? 0 : -1;
}

int jim_hal_radio_seek(int up)
{
    hal_radio.seeks++;
    hal_radio.seek_up = up;
    return hal_radio.has ? 0 : -1;
}

int jim_hal_radio_status(uint16_t *freq, uint8_t *rssi, uint8_t *snr, uint8_t *busy)
{
    if (!hal_radio.has) {
        return -1;
    }
    hal_radio.asked++;
    *freq = hal_radio.freq;
    *rssi = hal_radio.rssi;
    *snr = hal_radio.snr;
    *busy = hal_radio.busy;
    return 0;
}

static const jim_module hum = { .abi_version = JIM_MODULE_ABI_VERSION, .kind = JIM_MODULE_INPUT, .id = "com.example.hum",
                                .name = "hum" };

static void fresh(void)
{
    jim_signals_init();
    jim_services_init(0);
    posts = queue_used = 0;
    queue_full = 0;
    radio_type = 0;
    hal_radio = (hal_radio_t){ .has = 1, .freq = 8750, .rssi = 8, .snr = 2 };
}

/* ---- the radio (E243) ---- */

static void radio_only_with_the_capability_and_a_receiver(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = 0;
    jim_services_config(&hum, &c);
    CHECK(c.radio == 0); /* not declared: null */
    CHECK_EQ_I(jim_radio_tune(c.radio, 9370), -1); /* the helpers check for null */
    CHECK_EQ_I(jim_radio_seek(c.radio, 1), -1);
    caps = JIM_MODFILE_CAP_RADIO;
    hal_radio.has = 0;
    jim_services_config(&hum, &c);
    CHECK(c.radio == 0); /* declared, but no receiver on this platform: null */
    hal_radio.has = 1;
    jim_services_config(&hum, &c);
    CHECK(c.radio != 0);
    CHECK_EQ_I(c.radio->state->freq_min, 6400);
    CHECK_EQ_I(c.radio->state->freq_max, 10800);
    CHECK_EQ_I(c.radio->state->freq, 0); /* not known until the receiver is asked */
    const jim_radio_service *direct = c.radio;
    jim_services_isolated(&c);
    CHECK(c.radio != 0 && c.radio != direct);  /* an isolated module's table: its own requests */
    CHECK(c.radio->state == direct->state);    /* the same state */
    c.radio = 0;
    jim_services_isolated(&c);
    CHECK(c.radio == 0); /* isolating gives nothing that wasn't given */
}

static void radio_requests_checked_and_posted(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAP_RADIO;
    jim_services_config(&hum, &c);
    CHECK_EQ_I(jim_radio_tune(c.radio, 9370), 0);
    CHECK_EQ_I(posts, 1);
    CHECK_EQ_I(posted[0].type, JIM_ACTION_HOST_RADIO_TUNE);
    CHECK_EQ_I(posted[0].value, 9370);
    CHECK_EQ_I(jim_radio_tune(c.radio, 6399), -1); /* outside the band: refused, nothing posted */
    CHECK_EQ_I(jim_radio_tune(c.radio, 10801), -1);
    CHECK_EQ_I(jim_radio_tune(c.radio, 6400), 0);
    CHECK_EQ_I(jim_radio_tune(c.radio, 10800), 0);
    CHECK_EQ_I(posts, 3);
    CHECK_EQ_I(jim_radio_seek(c.radio, 0), -1); /* neither way */
    CHECK_EQ_I(jim_radio_seek(c.radio, 5), 0);
    CHECK_EQ_I(jim_radio_seek(c.radio, -5), 0);
    CHECK_EQ_I(posted[3].type, JIM_ACTION_HOST_RADIO_SEEK);
    CHECK_EQ_I(posted[3].value, 1);
    CHECK_EQ_I(posted[4].value, -1);
    queue_full = 1;
    CHECK_EQ_I(jim_radio_tune(c.radio, 9370), -1); /* the core's queue full: said */
}

static void radio_isolated_requests_need_the_capability(void)
{
    fresh();
    jim_module_config c = { 0 };
    caps = JIM_MODFILE_CAP_RADIO;
    jim_services_config(&hum, &c);
    jim_services_isolated(&c);
    CHECK_EQ_I(jim_radio_tune(c.radio, 9370), 0);
    CHECK_EQ_I(jim_radio_tune(c.radio, 64), -1); /* checked in the module's own call too */
    CHECK_EQ_I(jim_radio_seek(c.radio, -1), 0);
    CHECK_EQ_I(posts, 0);      /* nothing reaches the core during the call */
    CHECK_EQ_I(queue_used, 2); /* only its queue is written */
    call_ended(&hum);
    CHECK_EQ_I(posts, 2);
    CHECK_EQ_I(posted[0].type, JIM_ACTION_HOST_RADIO_TUNE);
    CHECK_EQ_I(posted[0].value, 9370);
    CHECK_EQ_I(posted[1].type, JIM_ACTION_HOST_RADIO_SEEK);
    CHECK_EQ_I(posted[1].value, -1);
    /* a module that wrote a service's request into its queue without the capability: refused */
    caps = 0;
    const jim_action forged = { JIM_ACTION_HOST_RADIO_TUNE, 0, 0, 9000 };
    CHECK_EQ_I(jim_services_request(&hum, &forged), -1);
    caps = JIM_MODFILE_CAPS & ~JIM_MODFILE_CAP_RADIO; /* every capability but the radio's */
    CHECK_EQ_I(jim_services_request(&hum, &forged), -1);
    /* and no capability lets a module post what is the host's alone */
    caps = JIM_MODFILE_CAPS;
    const jim_action host_only = { JIM_ACTION_HOST_GAIN_APPLIED, 0, 0, 12 };
    CHECK_EQ_I(jim_services_request(&hum, &host_only), -1);
    const jim_action plain = { JIM_ACTION_SET_TEMPO, 0, 0, 12000 }; /* config.post's, not a service's */
    CHECK_EQ_I(jim_services_request(&hum, &plain), -1);
    CHECK_EQ_I(posts, 2);
}

static void radio_state_follows_the_receiver(void)
{
    fresh();
    const uint32_t rev = jim_signals_revision();
    jim_services_tick(10); /* the route isn't the radio: the receiver is left alone */
    CHECK_EQ_I(hal_radio.asked, 0);
    CHECK_EQ_I(jim_service_radio.freq, 0);
    jim_signal_set(JIM_SIGNAL_INPUT_ROUTE, JIM_ROUTE_RADIO);
    jim_services_radio_asked(); /* os.c's route effect */
    CHECK_EQ_I(hal_radio.tunes, 0); /* never tuned: nothing to tune it back to */
    jim_services_tick(20);
    CHECK_EQ_I(hal_radio.asked, 1);
    CHECK_EQ_I(jim_service_radio.freq, 8750);
    CHECK_EQ_I(jim_service_radio.rssi, 8);
    CHECK_EQ_I(jim_service_radio.snr, 2);
    CHECK_EQ_I(jim_service_radio.busy, 0);
    CHECK(jim_signals_revision() != rev); /* its page is drawn again */
    const uint32_t rev2 = jim_signals_revision();
    jim_services_tick(60); /* within 100 ms: not asked again */
    CHECK_EQ_I(hal_radio.asked, 1);
    jim_services_tick(120);
    CHECK_EQ_I(hal_radio.asked, 2);
    CHECK_EQ_I(jim_signals_revision(), rev2); /* the same report: nothing redrawn */
    /* a tune the reducer let through: handed to the platform, the receiver asked at once */
    radio_type = JIM_ACTION_HOST_RADIO_TUNE;
    radio_value = 9370;
    hal_radio.rssi = 45;
    hal_radio.snr = 24;
    jim_services_tick(130);
    CHECK_EQ_I(hal_radio.tunes, 1);
    CHECK_EQ_I(jim_service_radio.freq, 9370);
    CHECK_EQ_I(jim_service_radio.rssi, 45);
    CHECK(jim_signals_revision() != rev2);
    radio_type = JIM_ACTION_HOST_RADIO_SEEK;
    radio_value = -1;
    hal_radio.busy = 1;
    jim_services_tick(140);
    CHECK_EQ_I(hal_radio.seeks, 1);
    CHECK_EQ_I(hal_radio.seek_up, 0);
    CHECK_EQ_I(jim_service_radio.busy, 1);
    /* another input, then the radio again: tuned back where it was */
    jim_signal_set(JIM_SIGNAL_INPUT_ROUTE, JIM_ROUTE_MIC);
    jim_services_tick(1000);
    CHECK_EQ_I(hal_radio.asked, 4); /* not asked while it isn't the input */
    jim_signal_set(JIM_SIGNAL_INPUT_ROUTE, JIM_ROUTE_RADIO);
    jim_services_radio_asked();
    CHECK_EQ_I(hal_radio.tunes, 2);
    CHECK_EQ_I(hal_radio.freq, 9370);
}

int main(void)
{
    RUN(radio_only_with_the_capability_and_a_receiver);
    RUN(radio_requests_checked_and_posted);
    RUN(radio_isolated_requests_need_the_capability);
    RUN(radio_state_follows_the_receiver);
    return test_summary();
}
