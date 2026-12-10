/* Status (ADR 0020's example utility): each row is one service's state, in words; a service it wasn't given reads
 * "none". The services here are the test's own tables, as the core's are shaped. */
#include "jim/engines/status.h"

#include "jim/gfx.h"
#include "jim/ui.h"
#include "support/test.h"
#include "support/transport_quiet.h"

static jim_rgb565 pixels[320 * 160];
static _Alignas(16) uint8_t state[256];

static jim_power_status power;
static jim_time_status now;
static const jim_power_service power_service = { &power };
static const jim_time_service time_service = { &now };
static jim_input_status input;
static const jim_input_service input_service = { &input, 0, 0, 0, 0 }; /* the page asks for nothing */
static jim_output_status output;
static const jim_output_service output_service = { &output };

static void put(const jim_module_config *config)
{
    CHECK(jim_engine_status.state_size <= sizeof state);
    for (unsigned i = 0; i < sizeof state; i++) {
        state[i] = 0;
    }
    jim_ui_set_screen(320, 160);
    jim_ui_set_safe((jim_rect){ 0, 0, 320, 160 });
    jim_engine_status.init(state, config);
}

static int shows(const char *name, const char *want)
{
    const jim_canvas c = { pixels, 320, 160, 320, 0, 0, 0 };
    jim_ui_begin();
    jim_engine_status.draw(state, &c);
    const jim_ui_item *item = jim_ui_find(name);
    if (!item || !jim_str_equal(item->value, want)) {
        test_print("     ");
        test_print(name);
        test_print(": got ");
        test_print(item ? item->value : "(nothing)");
        test_print(", wanted ");
        test_print(want);
        test_print("\n");
        return 0;
    }
    return 1;
}

/* E257-E259: the second page (orange turned): the transport, the screen and the system. */
static jim_transport_status song;
static const jim_transport_service transport_service = JIM_TRANSPORT_QUIET(&song); /* its `who` is 1 */
static jim_screen_status screen_status;
static const jim_screen_service screen_service = { &screen_status };
static jim_system_status system_status;
static const jim_system_service system_service = { &system_status, "org.jimos.status", 1u << 16 | 1u << 8, 0, 0, 0, 0 };

static void second_page(void)
{
    const jim_event turn = { .type = JIM_EVENT_TURN, .param = 3, .value = 1 };
    jim_engine_status.handle_event(state, &turn);
}

static void the_song_the_screen_and_the_system(void)
{
    jim_module_config config = { 0 };
    put(&config);
    second_page();
    CHECK(shows("status.transport", "none"));
    CHECK(shows("status.song", "none"));
    CHECK(shows("status.screen", "none"));
    CHECK(shows("status.jimos", "none"));
    CHECK(shows("status.module", "none"));
    CHECK(shows("status.memory", "none"));
    CHECK(!jim_engine_status.animating(state));
    config.transport = &transport_service;
    config.screen = &screen_service;
    config.system = &system_service;
    song = (jim_transport_status){ .clock = { .tick = 0, .beats_per_bar = 4 }, .rate_q16 = 65536, .tempo_x100 = 12000 };
    screen_status = (jim_screen_status){ 320, 160, 0, 0, 317, 147, 23810, 0 };
    system_status = (jim_system_status){ .os_version = "0.1.4", .abi = 1, .fast_free = 9216, .fast_bytes = 16384,
                                         .big_free = 12u << 20 };
    put(&config);
    CHECK(shows("status.time", "none")); /* the first page until orange is turned */
    second_page();
    CHECK(shows("status.transport", "120.00 bpm  4/4  stopped"));
    CHECK(shows("status.song", "bar 1 beat 1  rate 1.00  by the core"));
    song.clock.tick = 96u * (2u * 3u + 1u); /* the third bar's second beat in 3/4 */
    song.clock.beats_per_bar = 3;
    song.clock.running = 1;
    song.tempo_x100 = 9050;
    song.rate_q16 = 98304;
    song.armed = 1;
    song.changed_by = 1; /* this module's own `who` */
    CHECK(shows("status.transport", "90.50 bpm  3/4  playing  armed"));
    CHECK(shows("status.song", "bar 3 beat 2  rate 1.50  by this"));
    song.recording = 1;
    song.armed = 0;
    song.changed_by = 9;
    CHECK(shows("status.transport", "90.50 bpm  3/4  recording"));
    CHECK(shows("status.song", "bar 3 beat 2  rate 1.50  by module 9"));
    CHECK(shows("status.screen", "320x160  safe 0,0,317,147  42.0 hz"));
    screen_status.refresh_us = 0;
    CHECK(shows("status.screen", "320x160  safe 0,0,317,147")); /* a platform with no refresh to lock to */
    CHECK(shows("status.jimos", "0.1.4  abi 1"));
    CHECK(shows("status.module", "org.jimos.status  1.1.0"));
    CHECK(shows("status.memory", "fast 9.0 kb of 16.0 kb  big 12.0 mb"));
    CHECK(jim_engine_status.animating(state)); /* the song moves */
    const jim_event back = { .type = JIM_EVENT_TURN, .param = 3, .value = -1 };
    jim_engine_status.handle_event(state, &back);
    CHECK(shows("status.time", "none"));
}

static void without_services(void)
{
    const jim_module_config none = { 0 };
    put(&none);
    CHECK(shows("status.time", "none"));
    CHECK(shows("status.up", "none"));
    CHECK(shows("status.battery", "none"));
    CHECK(shows("status.input", "none"));
    CHECK(shows("status.output", "none"));
    CHECK(!jim_engine_status.animating(state)); /* nothing moves */
}

static void the_time(void)
{
    jim_module_config config = { 0 };
    config.time = &time_service;
    now = (jim_time_status){ 0 };
    now.uptime_s = 3 * 3600 + 7 * 60 + 9;
    put(&config);
    CHECK(shows("status.time", "no clock")); /* a platform without a clock: the year is 0 */
    CHECK(shows("status.up", "3:07:09"));
    now.year = 2026;
    now.month = 12;
    now.day = 9;
    now.hour = 14;
    now.minute = 5;
    now.second = 3;
    now.weekday = 2;
    now.set = 1;
    CHECK(shows("status.time", "14:05:03  wed 2026-12-09"));
    now.set = 0;
    CHECK(shows("status.time", "14:05:03  wed 2026-12-09  not set"));
    CHECK(jim_engine_status.animating(state)); /* the seconds move */
    CHECK(shows("status.battery", "none"));    /* a service not given stays "none" beside one that is */
}

static void the_battery(void)
{
    jim_module_config config = { 0 };
    config.power = &power_service;
    power = (jim_power_status){ -1, 0, 0, 0, 0 };
    put(&config);
    CHECK(shows("status.battery", "not known yet"));
    power.percent = 62;
    CHECK(shows("status.battery", "62 %"));
    power.charging = power.usb = 1;
    CHECK(shows("status.battery", "62 %  charging  usb: power")); /* a charger */
    power.charging = 0;
    CHECK(shows("status.battery", "62 %  usb: power")); /* a charger, the battery full (E277) */
    power.computer = 1;
    CHECK(shows("status.battery", "62 %  usb: computer")); /* a full battery on a computer */
    power.charging = 1;
    CHECK(shows("status.battery", "62 %  charging  usb: computer"));
    power = (jim_power_status){ 3, 0, 1, 0, 0 };
    CHECK(shows("status.battery", "3 %  low"));
}

static void the_input(void)
{
    jim_module_config config = { 0 };
    config.input = &input_service;
    input = (jim_input_status){ .route = JIM_ROUTE_MIC };
    put(&config);
    CHECK(shows("status.input", "mic  0 dB  not heard"));
    CHECK(shows("status.input_level", "silent"));
    input = (jim_input_status){ .route = JIM_ROUTE_LINE, .monitor = 1, .cable = 1, .gain_half_db = 30, .gain_applied = 20,
                                .peak = 0x1FFF };
    CHECK(shows("status.input", "line in  10 dB  heard  cable")); /* the gain the hardware gave */
    CHECK(shows("status.input_level", "-12 dB"));
    input.peak = 0x7FFE;
    CHECK(shows("status.input_level", "-6 dB")); /* to the 6 dB below: just under full scale */
    input.peak = 0x7FFF;
    CHECK(shows("status.input_level", "0 dB"));
    input.peak = 30;
    CHECK(shows("status.input_level", "silent")); /* under -60 dB */
    input.peak = 31;
    CHECK(shows("status.input_level", "-60 dB"));
    input.route = JIM_ROUTE_NONE;
    input.gain_applied = -7;
    CHECK(shows("status.input", "a module's  -3 dB  heard  cable"));
    CHECK(jim_engine_status.animating(state)); /* a level moves */
}

static void the_output(void)
{
    jim_module_config config = { 0 };
    config.output = &output_service;
    output = (jim_output_status){ .speaker = 1, .volume = -1, .load = -1 };
    put(&config);
    CHECK(shows("status.output", "speaker")); /* a platform that reads no knob: no volume shown */
    CHECK(shows("status.output_level", "silent"));
    CHECK(shows("status.load", "not measured"));
    output = (jim_output_status){ .speaker = 0, .cable = 1, .usb_input = 1, .volume = 504, .load = 127, .peak = 0x4000 };
    CHECK(shows("status.output", "speaker off  cable  volume 50 %  usb: input"));
    CHECK(shows("status.output_level", "-6 dB"));
    CHECK(shows("status.load", "12.7 %"));
    output.volume = 1000;
    output.load = 5;
    CHECK(shows("status.output", "speaker off  cable  volume 100 %  usb: input"));
    CHECK(shows("status.load", "0.5 %"));
    CHECK(shows("status.input", "none"));
    CHECK(jim_engine_status.animating(state));
}

int main(void)
{
    RUN(without_services);
    RUN(the_time);
    RUN(the_battery);
    RUN(the_input);
    RUN(the_output);
    RUN(the_song_the_screen_and_the_system);
    return test_summary();
}
