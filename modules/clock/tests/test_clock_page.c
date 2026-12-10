/* The clock page (E278): it shows the time service's state; turning makes a new time that stands still, an orange
 * click asks the time-set service for it with the seconds at zero, and nothing is asked without that click. The
 * services here are the test's own tables, as the core's are shaped. */
#include "jim/engines/clock.h"

#include "jim/gfx.h"
#include "jim/ui.h"
#include "support/test.h"

static jim_rgb565 pixels[320 * 160];
static _Alignas(16) uint8_t state[128];

static jim_time_status now;
static const jim_time_service time_service = { &now };

static unsigned asked;
static uint32_t asked_for[6];
static int refuse;
static int set_time(const jim_time_set_service *s, uint32_t year, uint32_t month, uint32_t day, uint32_t hour,
                    uint32_t minute, uint32_t second)
{
    (void)s;
    asked++;
    asked_for[0] = year;
    asked_for[1] = month;
    asked_for[2] = day;
    asked_for[3] = hour;
    asked_for[4] = minute;
    asked_for[5] = second;
    return refuse ? -1 : 0;
}
static const jim_time_set_service set_service = { set_time };

static void put(int with_time, int with_set)
{
    jim_module_config config = { 0 };
    CHECK(jim_engine_clock.state_size <= sizeof state);
    for (unsigned i = 0; i < sizeof state; i++) {
        state[i] = 0;
    }
    config.time = with_time ? &time_service : 0;
    config.time_set = with_set ? &set_service : 0;
    asked = 0;
    refuse = 0;
    jim_ui_set_screen(320, 160);
    jim_ui_set_safe((jim_rect){ 0, 0, 320, 160 });
    jim_ui_set_time(1000);
    jim_engine_clock.init(state, &config);
}

static void turn(unsigned encoder, int detents)
{
    const jim_event ev = { 0, JIM_EVENT_TURN, 0, 0, (uint8_t)encoder, (q15)detents };
    jim_engine_clock.handle_event(state, &ev);
}

static void click(unsigned tap)
{
    const jim_event ev = { 0, JIM_EVENT_TAP, 0, 0, (uint8_t)tap, 0 };
    jim_engine_clock.handle_event(state, &ev);
}

static int shows(const char *name, const char *want)
{
    const jim_canvas c = { pixels, 320, 160, 320, 0, 0, 0 };
    jim_ui_begin();
    jim_engine_clock.draw(state, &c);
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

static void clock_at(uint32_t y, uint32_t mo, uint32_t d, uint32_t h, uint32_t mi, uint32_t s, uint32_t weekday)
{
    now = (jim_time_status){ .year = (uint16_t)y, .month = (uint8_t)mo, .day = (uint8_t)d, .hour = (uint8_t)h,
                             .minute = (uint8_t)mi, .second = (uint8_t)s, .weekday = (uint8_t)weekday, .set = 1 };
}

static void shows_the_clock(void)
{
    clock_at(2026, 12, 9, 17, 30, 5, 2);
    put(1, 1);
    CHECK(shows("clock.date", "2026-12-09"));
    CHECK(shows("clock.time", "17:30:05"));
    CHECK(shows("clock.weekday", "wednesday"));
    CHECK(shows("clock.state", "turn to change the date and the time"));
    now.second = 6; /* it runs */
    CHECK(shows("clock.time", "17:30:06"));
    CHECK(jim_engine_clock.animating(state));
    now.set = 0;
    CHECK(shows("clock.state", "the clock was never set"));
    put(0, 1); /* without the time service, or on a platform without a clock (the year 0) */
    CHECK(shows("clock.state", "no clock here"));
    CHECK(!jim_engine_clock.animating(state));
    now = (jim_time_status){ 0 };
    put(1, 1);
    CHECK(shows("clock.state", "no clock here"));
    turn(3, 5);
    click(3);
    CHECK_EQ_I(asked, 0);
}

static void turning_makes_a_new_time_that_stands_still(void)
{
    clock_at(2026, 12, 9, 17, 30, 5, 2);
    put(1, 1);
    turn(3, 4); /* orange: the minute */
    CHECK(shows("clock.time", "17:34:00")); /* the seconds at 00 */
    CHECK(shows("clock.state", "not set yet: the clock reads 17:30:05"));
    CHECK(shows("clock.confirm", "orange click"));
    now.second = 9; /* the clock runs on; the new time doesn't */
    now.minute = 31;
    CHECK(shows("clock.time", "17:34:00"));
    CHECK(shows("clock.state", "not set yet: the clock reads 17:31:09"));
    turn(2, -18); /* white: the hour, round through midnight */
    CHECK(shows("clock.time", "23:34:00"));
    turn(3, 30); /* the minute round the hour, which stays */
    CHECK(shows("clock.time", "23:04:00"));
    turn(1, 25); /* green: the day, round the month's 31 */
    CHECK(shows("clock.date", "2026-12-03"));
    turn(1, -3);
    CHECK(shows("clock.date", "2026-12-31"));
    CHECK(shows("clock.weekday", "thursday"));
    turn(0, 2); /* blue: the month, on into the next year; the 31st becomes the month's last day */
    CHECK(shows("clock.date", "2027-02-28"));
    turn(0, -3);
    CHECK(shows("clock.date", "2026-11-28"));
    turn(4, -2); /* shift + blue: the year */
    CHECK(shows("clock.date", "2024-11-28"));
    turn(0, 3);
    turn(1, 1);
    CHECK(shows("clock.date", "2025-02-01"));
    turn(1, -1);
    CHECK(shows("clock.date", "2025-02-28"));
    turn(4, -1);
    turn(1, 1);
    CHECK(shows("clock.date", "2024-02-29")); /* a leap year's */
    turn(4, 1);
    CHECK(shows("clock.date", "2025-02-28")); /* and not the next year's */
    turn(4, -100); /* the years the clock can be set to */
    CHECK(shows("clock.date", "2011-02-28"));
    turn(0, -100);
    CHECK(shows("clock.date", "2011-01-28"));
    turn(4, 1000);
    turn(0, 1000);
    CHECK(shows("clock.date", "2098-12-28"));
    turn(5, 3); /* shift with another encoder: nothing */
    turn(6, 3);
    turn(7, 3);
    CHECK(shows("clock.date", "2098-12-28"));
    CHECK(shows("clock.time", "23:04:00"));
    CHECK_EQ_I(asked, 0); /* nothing was asked: leaving now changes nothing */
}

static void an_orange_click_sets_it(void)
{
    clock_at(2029, 6, 13, 9, 21, 22, 2);
    put(1, 1);
    click(3); /* nothing turned: nothing to set */
    CHECK_EQ_I(asked, 0);
    turn(4, -3);
    turn(0, 6);
    turn(1, -4);
    turn(2, 8);
    turn(3, 9);
    CHECK(shows("clock.date", "2026-12-09"));
    click(1); /* another encoder's click: not the one */
    click(2);
    CHECK_EQ_I(asked, 0);
    jim_ui_set_time(5000);
    click(3);
    CHECK_EQ_I(asked, 1);
    CHECK_EQ_I(asked_for[0], 2026);
    CHECK_EQ_I(asked_for[1], 12);
    CHECK_EQ_I(asked_for[2], 9);
    CHECK_EQ_I(asked_for[3], 17);
    CHECK_EQ_I(asked_for[4], 30);
    CHECK_EQ_I(asked_for[5], 0); /* the seconds start at zero */
    /* the clock takes it on its own tick: until it reads it, the page shows the new time, counting */
    CHECK(shows("clock.time", "17:30:00"));
    CHECK(shows("clock.state", "setting the clock"));
    jim_ui_set_time(6200);
    CHECK(shows("clock.time", "17:30:01"));
    clock_at(2026, 12, 9, 17, 30, 2, 2);
    jim_ui_set_time(7000);
    CHECK(shows("clock.time", "17:30:02"));
    CHECK(shows("clock.state", "set"));
    click(3); /* again without a turn: nothing */
    CHECK_EQ_I(asked, 1);
    /* a set the clock didn't take: said, and the clock shown as it is */
    clock_at(2029, 6, 13, 9, 21, 22, 2);
    put(1, 1);
    turn(3, 1);
    jim_ui_set_time(1000);
    click(3);
    jim_ui_set_time(5500);
    CHECK(shows("clock.time", "09:21:22"));
    CHECK(shows("clock.state", "the clock didn't take it"));
    /* one the core refuses */
    put(1, 1);
    turn(3, 1);
    refuse = 1;
    click(3);
    CHECK_EQ_I(asked, 1);
    CHECK(shows("clock.time", "09:21:22"));
    CHECK(shows("clock.state", "the clock can't be set to that"));
}

static void without_the_service_it_only_shows(void)
{
    clock_at(2026, 12, 9, 17, 30, 5, 2);
    put(1, 0);
    CHECK(shows("clock.state", "this page may not set the clock"));
    turn(3, 4);
    turn(0, 1);
    click(3);
    CHECK(shows("clock.time", "17:30:05"));
    CHECK(shows("clock.date", "2026-12-09"));
    CHECK_EQ_I(asked, 0);
}

int main(void)
{
    RUN(shows_the_clock);
    RUN(turning_makes_a_new_time_that_stands_still);
    RUN(an_orange_click_sets_it);
    RUN(without_the_service_it_only_shows);
    return test_summary();
}
