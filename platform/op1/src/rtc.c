/* The real-time clock: read (rtc.h, E82), and set when the owner asks (E278; SAFETY.md S11).
 *
 * SAFETY.md S11: this file alone names the clock's registers. It writes RTC_STAT (the time) and, only when the
 * prescaler reads off, RTC_PREN = 1; it reads RTC_ISTAT for the write-pending bit and writes none of its flags; the
 * alarm, the stopwatch and the interrupt control are not named. tools/check_safety.py holds it to that. */
#include "rtc.h"

#include "jim/date.h"
#include "jim/gfx.h"
#include "jim/hal.h"

/* HRM rev 1.2 Table A-5, pA-6. RTC_STAT is 32 bits and takes only 32-bit accesses (p14-13); the others are 16. */
#define RTC_STAT (*(volatile uint32_t *)0xFFC00300u)
#define RTC_ISTAT (*(volatile uint16_t *)0xFFC00308u)
#define RTC_PREN (*(volatile uint16_t *)0xFFC00314u)
#define WRITE_PENDING 0x4000u /* RTC_ISTAT bit 14, read only: at least one write hasn't landed (Figure 14-6, p14-21) */

int jim_rtc_read(jim_hal_datetime *out)
{
    const uint32_t stat = RTC_STAT; /* one read: days, hours, minutes and seconds agree */
    jim_date_from_days(stat >> 17, &out->year, &out->month, &out->day); /* E84: days from 2010-01-01 */
    out->hour = (uint8_t)((stat >> 12) & 0x1Fu);
    out->minute = (uint8_t)((stat >> 6) & 0x3Fu);
    out->second = (uint8_t)(stat & 0x3Fu);
    /* rtc.h: a guess, the best there is. A time set through here is always in these years (jim_date_pack). */
    out->set = (RTC_PREN & 1u) && out->year >= JIM_DATE_YEAR_MIN && out->year <= 2099u;
    return 0;
}

/* ---- E278: setting it (HRM rev 1.2 ch. 14) ----
 *
 * "Register Writes", p14-8 to p14-9: a write goes to a holding register and lands on the clock's next 1 Hz tick;
 * RTC_ISTAT's write-pending bit is set from the write until it has landed. A second write to a register whose first
 * hasn't landed is ignored, and a read of it gives the old value: "always check the write pending status bit ...
 * before attempting a read or write".
 * "Write Latency", p14-9, and "Setting Time of Day", p14-13: the recommended way is to post the write just after a
 * tick; the hardware adds one second to the value and loads it at the next tick, when it is the time then. A write
 * posted just before a tick may wait a second more.
 * "Prescaler Enable", p14-5 to p14-6, and Table 14-2, p14-18: with RTC_PREN 0 the clock counts 32768 times too fast;
 * RTC_PREN = 1 is written, and its write waited for, before anything else. It is on in every unit seen (the stock
 * firmware's set-up writes it, E84); the step is for a clock whose supply was lost.
 * No interrupt is used and no flag cleared: a tick is seen as RTC_STAT's seconds changing (a read has no latency:
 * "Register Reads", p14-10), the landing as the write-pending bit falling.
 *
 * So a set is four short steps over main-loop passes, none waiting: the prescaler if it is off; the next tick; the
 * write, of the time asked plus the whole seconds since it was asked (to the nearest: the clock is then within half a
 * second of what was meant); the landing, checked by reading the time back. Each has a deadline: a clock that doesn't
 * tick or a write that doesn't land fails, and the old time stays. A restart or a power-off in the middle drops the
 * write (p14-9: "any writes in progress when peripherals are reset are aborted"): the old time stays then too. */
enum { SET_IDLE, SET_START, SET_PRESCALER, SET_TICK, SET_LANDING };
#define PRESCALER_MS 500u /* RTC_PREN's write lands within two 32.768 kHz cycles (p14-5): far inside this */
#define TICK_MS 1500u     /* a tick comes every second */
#define LANDING_MS 2500u  /* the write lands at the next tick, or the one after (p14-9) */
static struct {
    uint8_t state;
    int8_t result;        /* the last set's: JIM_CLOCK_SET_ACCEPTED (or none asked), JIM_CLOCK_SET_FAILED */
    uint8_t sets, logged; /* sets landed; the last one the minute's line followed */
    uint32_t seconds;     /* the time asked: seconds since 2010-01-01 00:00:00 */
    uint32_t asked_ms;    /* when */
    uint32_t until_ms;    /* the step's deadline */
    uint32_t seen;        /* RTC_STAT as last read, waiting for a tick */
    uint32_t wrote;       /* what was written */
    uint32_t now_ms;      /* the last pass's time */
} set __attribute__((section(".sdram"))); /* main loop only: SDRAM, zeroed at start */

static uint32_t stat_of(uint32_t seconds) /* seconds since 2010-01-01 as RTC_STAT's fields */
{
    const uint32_t day = seconds / 86400u, of_day = seconds % 86400u;
    return day << 17 | (of_day / 3600u) << 12 | (of_day / 60u % 60u) << 6 | of_day % 60u;
}

static uint32_t seconds_of(uint32_t stat)
{
    return (stat >> 17) * 86400u + ((stat >> 12) & 0x1Fu) * 3600u + ((stat >> 6) & 0x3Fu) * 60u + (stat & 0x3Fu);
}

static void set_done(int result, const char *why)
{
    set.state = SET_IDLE;
    set.result = (int8_t)result;
    jim_hal_log(result == JIM_CLOCK_SET_ACCEPTED ? JIM_LOG_INFO : JIM_LOG_WARN, "rtc", why);
}

int jim_rtc_set(const jim_hal_datetime *to)
{
    if (!to) {
        return set.state != SET_IDLE ? JIM_CLOCK_SET_PENDING : set.result;
    }
    if (set.state != SET_IDLE) {
        return JIM_CLOCK_SET_PENDING;
    }
    const uint32_t word = jim_date_pack(to->year, to->month, to->day, to->hour, to->minute, to->second);
    if (!word) {
        return JIM_CLOCK_SET_FAILED; /* not a date and time the day count holds */
    }
    set.seconds = seconds_of(word);
    set.asked_ms = set.now_ms;
    set.state = SET_START;
    return JIM_CLOCK_SET_ACCEPTED;
}

static void set_step(uint32_t now_ms)
{
    const int late = (int32_t)(now_ms - set.until_ms) >= 0;
    const int pending = (RTC_ISTAT & WRITE_PENDING) != 0;
    switch (set.state) {
    case SET_START:
        if (!(RTC_PREN & 1u) && !pending) {
            RTC_PREN = 1u; /* S11: only here, only when it reads off (Table 14-2, p14-18; E84) */
            set.until_ms = now_ms + PRESCALER_MS;
            set.state = SET_PRESCALER;
            jim_hal_log(JIM_LOG_INFO, "rtc", "the prescaler was off: switched on");
            return;
        }
        set.seen = RTC_STAT;
        set.until_ms = now_ms + TICK_MS;
        set.state = SET_TICK;
        return;
    case SET_PRESCALER:
        if (!pending && (RTC_PREN & 1u)) {
            set.state = SET_START;
        } else if (late) {
            set_done(JIM_CLOCK_SET_FAILED, "set failed: the prescaler didn't come on");
        }
        return;
    case SET_TICK: {
        const uint32_t stat = RTC_STAT;
        if (stat != set.seen && !pending) { /* a tick, just now: post the write (p14-9) */
            const uint32_t seconds = set.seconds + (now_ms - set.asked_ms + 500u) / 1000u;
            if (seconds / 86400u > (uint32_t)JIM_DATE_DAYS_MAX) {
                set_done(JIM_CLOCK_SET_FAILED, "set failed: past the last day the clock counts");
                return;
            }
            set.wrote = stat_of(seconds);
            RTC_STAT = set.wrote; /* S11: the time the owner asked for. It lands, a second added, at the next tick */
            set.until_ms = now_ms + LANDING_MS;
            set.state = SET_LANDING;
        } else if (late) {
            set_done(JIM_CLOCK_SET_FAILED,
                     pending ? "set failed: a write is still pending" : "set failed: the clock doesn't tick");
        }
        return;
    }
    case SET_LANDING:
        if (!pending) { /* landed: a read gives the new time from here on (p14-9) */
            const uint32_t after = seconds_of(RTC_STAT) - seconds_of(set.wrote);
            if (after >= 1u && after <= 3u) {
                set.sets++;
                set_done(JIM_CLOCK_SET_ACCEPTED, "set");
            } else {
                set_done(JIM_CLOCK_SET_FAILED, "set failed: the clock doesn't read what was written");
            }
        } else if (late) {
            set_done(JIM_CLOCK_SET_FAILED, "set failed: the write didn't land");
        }
        return;
    default:
        return;
    }
}

static uint32_t next_ms;
static int started;

static void two(char *line, int max, uint32_t v)
{
    char n[4] = { (char)('0' + v / 10u % 10u), (char)('0' + v % 10u), 0, 0 };
    jim_str_append(line, max, n);
}

void jim_rtc_poll(uint32_t now_ms)
{
    set.now_ms = now_ms;
    if (set.state != SET_IDLE) {
        set_step(now_ms);
    }
    if (set.logged != set.sets) { /* a set landed: the clock's line now, not up to a minute on */
        set.logged = set.sets;
        started = 0;
    }
    if (started && (int32_t)(now_ms - next_ms) < 0) {
        return;
    }
    started = 1;
    next_ms = now_ms + 60000u;
    const uint32_t stat = RTC_STAT;
    char line[96], n[12];
    jim_str_copy(line, sizeof line, "day ");
    jim_decimal(n, (int32_t)(stat >> 17));
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, " ");
    two(line, sizeof line, (stat >> 12) & 0x1Fu);
    jim_str_append(line, sizeof line, ":");
    two(line, sizeof line, (stat >> 6) & 0x3Fu);
    jim_str_append(line, sizeof line, ":");
    two(line, sizeof line, stat & 0x3Fu);
    jim_str_append(line, sizeof line, RTC_PREN & 1u ? ", prescaler on" : ", prescaler OFF");
    uint16_t y;
    uint8_t m, d;
    jim_date_from_days(stat >> 17, &y, &m, &d);
    jim_str_append(line, sizeof line, " (as a date: ");
    jim_decimal(n, y);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, "-");
    two(line, sizeof line, m);
    jim_str_append(line, sizeof line, "-");
    two(line, sizeof line, d);
    jim_str_append(line, sizeof line, ")");
    jim_hal_log(JIM_LOG_INFO, "rtc", line);
}
