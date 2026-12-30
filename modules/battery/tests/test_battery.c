/* Battery (E483): what the page says of each state the power service can be in, and that it moves only while charging. */
#include "jim/engines/battery.h"

#include "jim/gfx.h"
#include "jim/ui.h"
#include "support/test.h"

static jim_rgb565 pixels[320 * 160];
static _Alignas(16) uint8_t state[64];
static jim_power_status power;
static const jim_power_service service = { &power };

static void put(const jim_power_service *given)
{
    jim_module_config config = { 0 };
    config.power = given;
    CHECK(jim_engine_battery.state_size <= sizeof state);
    jim_ui_set_screen(320, 160);
    jim_ui_set_safe((jim_rect){ 0, 0, 317, 147 });
    jim_engine_battery.init(state, &config);
}

static int shows(const char *name, const char *want) /* `want` null: not on screen */
{
    const jim_canvas c = { pixels, 320, 160, 320, 0, 0, 0 };
    jim_ui_begin();
    jim_engine_battery.draw(state, &c);
    const jim_ui_item *item = jim_ui_find(name);
    const int ok = want ? item && jim_str_equal(item->value, want) : !item;
    if (!ok) {
        test_print(name);
        test_print(": got ");
        test_print(item ? item->value : "(nothing)");
        test_print("\n");
    }
    return ok;
}

static void without_a_battery(void)
{
    put(0);
    CHECK(shows("empty", "no battery"));
    CHECK(!jim_engine_battery.animating(state));
}

static void before_the_gauge_reads(void)
{
    power = (jim_power_status){ .percent = -1 };
    put(&service);
    CHECK(shows("battery.percent", "--"));
    CHECK(shows("battery.state", "not read yet"));
    CHECK(shows("battery.charge", "not known"));
    CHECK(shows("battery.current", 0));
}

static void charging(void)
{
    power = (jim_power_status){ .percent = 59, .charging = 1, .usb = 1, .computer = 1, .current_ma = 153,
                                .charge_mah = 1068, .capacity_mah = 1800 };
    put(&service);
    CHECK(shows("battery.percent", "59%"));
    CHECK(shows("battery.state", "charging"));
    CHECK(shows("battery.charge", "1068 / 1800 mah"));
    CHECK(shows("battery.current", "+153 ma"));
    CHECK(shows("battery.full_in", "about 4 h 45 m")); /* 732 mAh at 153 mA: 287 minutes */
    CHECK(shows("battery.cable", "a computer"));
    CHECK(shows("bar.power", "charging"));
    CHECK(jim_engine_battery.animating(state));
    power.current_ma = 0; /* just begun: no current known, nothing divided by it */
    CHECK(shows("battery.full_in", 0));
}

static void plugged_in(void)
{
    power = (jim_power_status){ .percent = 100, .usb = 1, .charge_mah = 1800, .capacity_mah = 1800 };
    put(&service);
    CHECK(shows("battery.state", "full"));
    CHECK(shows("battery.full_in", 0));
    CHECK(shows("battery.cable", "a charger"));
    CHECK(shows("bar.power", "plugged in"));
    CHECK(!jim_engine_battery.animating(state));
    power.percent = 40;
    CHECK(shows("battery.state", "plugged in, not charging"));
}

static void on_the_battery(void)
{
    power = (jim_power_status){ .percent = 50, .current_ma = -180, .charge_mah = 900, .capacity_mah = 1800 };
    put(&service);
    CHECK(shows("battery.state", "on battery"));
    CHECK(shows("battery.current", "-180 ma"));
    CHECK(shows("battery.lasts", "about 5 h 0 m"));
    CHECK(shows("battery.cable", "none"));
    CHECK(shows("bar.power", 0));
    CHECK(!jim_engine_battery.animating(state));
    power.percent = 6;
    power.charge_mah = 108;
    CHECK(shows("battery.state", "low: charge me"));
    CHECK(shows("battery.lasts", "about 35 m"));
}

int main(void)
{
    RUN(without_a_battery);
    RUN(before_the_gauge_reads);
    RUN(charging);
    RUN(plugged_in);
    RUN(on_the_battery);
    return test_summary();
}
