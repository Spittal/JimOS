/* Status (ADR 0020's example utility): each row is one service's state, in words; a service it wasn't given reads
 * "none". The services here are the test's own tables, as the core's are shaped. */
#include "jim/engines/status.h"

#include "jim/gfx.h"
#include "jim/ui.h"
#include "support/test.h"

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
    power = (jim_power_status){ -1, 0, 0, 0 };
    put(&config);
    CHECK(shows("status.battery", "not known yet"));
    power.percent = 62;
    CHECK(shows("status.battery", "62 %"));
    power.charging = power.usb = 1;
    CHECK(shows("status.battery", "62 %  charging"));
    power.charging = 0;
    CHECK(shows("status.battery", "62 %  on usb")); /* a full battery on a computer */
    power = (jim_power_status){ 3, 0, 1, 0 };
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
    return test_summary();
}
