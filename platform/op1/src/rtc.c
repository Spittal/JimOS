/* The real-time clock, read only (rtc.h, E82). */
#include "rtc.h"

#include "jim/gfx.h"
#include "jim/hal.h"

#define RTC_STAT (*(volatile uint32_t *)0xFFC00300u)
#define RTC_PREN (*(volatile uint16_t *)0xFFC00314u)

/* E84: the stock firmware counts RTC_STAT's days from 2010-01-01 (its C library's epoch, set by TE's wrapper;
 * read statically). The date that gives, by the civil-from-days algorithm (whole-number arithmetic). */
static void date_of(uint32_t days, int32_t *y, uint32_t *m, uint32_t *d)
{
    const int32_t z = (int32_t)days + 14610 + 719468; /* days since 1970-01-01 (2010 is 14610 later), then 0000-03-01 */
    const int32_t era = z / 146097;
    const uint32_t doe = (uint32_t)(z - era * 146097);
    const uint32_t yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    const uint32_t doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    const uint32_t mp = (5u * doy + 2u) / 153u;
    *d = doy - (153u * mp + 2u) / 5u + 1u;
    *m = mp < 10u ? mp + 3u : mp - 9u;
    *y = (int32_t)yoe + era * 400 + (*m <= 2u ? 1 : 0);
}

int jim_rtc_read(jim_hal_datetime *out)
{
    const uint32_t stat = RTC_STAT; /* one read: days, hours, minutes and seconds agree */
    int32_t y;
    uint32_t m, d;
    date_of(stat >> 17, &y, &m, &d);
    out->year = (uint16_t)y;
    out->month = (uint8_t)m;
    out->day = (uint8_t)d;
    out->hour = (uint8_t)((stat >> 12) & 0x1Fu);
    out->minute = (uint8_t)((stat >> 6) & 0x3Fu);
    out->second = (uint8_t)(stat & 0x3Fu);
    out->set = (RTC_PREN & 1u) && y >= 2011 && y <= 2099; /* rtc.h: a guess, the best there is */
    return 0;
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
    int32_t y;
    uint32_t m, d;
    date_of(stat >> 17, &y, &m, &d);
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
