/* The battery gauge's estimate and when it sets the count at full (platform/op1/src/gauge.c, E482), against a pretend
 * LTC2941: its control and its count, stopped by control bit 0, and every write it was sent. */
#include "../platform/op1/src/gauge.h"

#include "jim/hal.h"
#include "jim/platform/op1_twi.h"
#include "support/test.h"

static uint8_t control = 0xF0;
static uint16_t count;
static int usb = JIM_HAL_USB_POWER, fail_at; /* fail_at: the write that fails, from 1; 0 none */
static int writes, count_written_running;
static uint32_t now;

jim_twi_status jim_op1_twi_read(uint8_t device, uint8_t reg, uint8_t *data, unsigned bytes)
{
    (void)device;
    data[0] = reg == 0 ? 0x80u : reg == 1 ? control : (uint8_t)(count >> 8);
    if (bytes == 2) {
        data[1] = (uint8_t)count;
    }
    return JIM_TWI_OK;
}

jim_twi_status jim_op1_twi_write(uint8_t device, uint8_t reg, uint8_t value)
{
    (void)device;
    if (++writes == fail_at) {
        return JIM_TWI_NACK;
    }
    if (reg == 1) {
        control = value;
    } else {
        count_written_running += !(control & 1u);
        count = reg == 2 ? (uint16_t)(value << 8 | (count & 0xFFu)) : (uint16_t)((count & 0xFF00u) | value);
    }
    return JIM_TWI_OK;
}

int jim_hal_usb_power(void)
{
    return usb;
}

void jim_hal_log(jim_log_level level, const char *module, const char *text)
{
    (void)level;
    (void)module;
    (void)text;
}

/* `n` polls, the count moving `by` before each. */
static void polls(int n, int by)
{
    for (int i = 0; i < n; i++) {
        count = (uint16_t)(count + by);
        now += 8000u;
        jim_gauge_poll(now);
    }
}

/* From use on the battery, at `from`: nothing of an earlier charge remembered. */
static void fresh(uint16_t from)
{
    usb = 0;
    count = (uint16_t)(from + 3);
    polls(3, -1);
    usb = JIM_HAL_USB_POWER;
    writes = fail_at = count_written_running = 0;
}

static void the_estimate(void)
{
    CHECK_EQ_I(jim_gauge_percent(0xF0, 0xF611), 100);
    CHECK_EQ_I(jim_gauge_percent(0xF0, 0xFFFF), 100);
    CHECK_EQ_I(jim_gauge_percent(0xF0, 0xF611 - 14365), 50);
    CHECK_EQ_I(jim_gauge_percent(0xF0, 0xF611 - 28730), 0);
    CHECK_EQ_I(jim_gauge_percent(0xF0, 0), 0);
    CHECK_EQ_I(jim_gauge_percent(0xE0, 0xF611 - 4 * 7182), 75); /* at the prescaler 16, a count is a quarter */
}

static void a_charge_that_ends_sets_full(void)
{
    fresh(0xF000); /* after a flat battery a full one stops about here: 95 % */
    polls(20, 4);
    polls(37, 0);
    CHECK_EQ_I(writes, 0); /* not five minutes yet */
    polls(1, 0);
    CHECK_EQ_I(count, 0xF611);
    CHECK_EQ_I(control, 0xF0); /* and counting again */
    CHECK_EQ_I(writes, 4);
    CHECK_EQ_I(count_written_running, 0); /* only while it was stopped */
    polls(100, 0);
    CHECK_EQ_I(writes, 4); /* once */
    CHECK_EQ_I(jim_gauge_last_percent(), 100);
    CHECK_EQ_I(jim_gauge_charging(), 0);
}

static void not_when_it_isnt_full(void)
{
    fresh(0xEE00); /* plugged in again after a little use: the charger doesn't start, the count is right */
    polls(200, 0);
    CHECK_EQ_I(writes, 0);
    fresh(0xC000); /* the charger paused half way (heat) */
    polls(20, 4);
    polls(200, 0);
    CHECK_EQ_I(writes, 0);
    fresh(0xEE00); /* nearly full, a count now and then: still charging */
    polls(20, 4);
    for (int i = 0; i < 10; i++) {
        polls(30, 0);
        polls(1, 1);
    }
    CHECK_EQ_I(writes, 0);
    fresh(0xEE00); /* the cable out before the end */
    polls(20, 4);
    usb = 0;
    polls(200, 0);
    usb = JIM_HAL_USB_POWER;
    polls(200, 0);
    CHECK_EQ_I(writes, 0);
    fresh(0xEE00); /* a platform that can't tell */
    usb = -1;
    polls(20, 4);
    polls(200, 0);
    CHECK_EQ_I(writes, 0);
}

static void never_left_stopped(void)
{
    fresh(0xF000);
    fail_at = 4; /* the write that starts it again */
    polls(20, 4);
    polls(38, 0);
    CHECK_EQ_I(control, 0xF1);
    polls(1, 0);
    CHECK_EQ_I(control, 0xF0);
    fresh(0xF000);
    fail_at = 2; /* the count's first byte: the count left as it was, the gauge running */
    polls(20, 4);
    const uint16_t was = count;
    polls(38, 0);
    CHECK_EQ_I(count, was);
    CHECK_EQ_I(control, 0xF0);
}

int main(void)
{
    RUN(the_estimate);
    RUN(a_charge_that_ends_sets_full);
    RUN(not_when_it_isnt_full);
    RUN(never_left_stopped);
    return test_summary();
}
