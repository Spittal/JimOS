/* The real-time clock, read only (rtc.h, E82). */
#include "rtc.h"

#include "jim/gfx.h"
#include "jim/hal.h"

#define RTC_STAT (*(volatile uint32_t *)0xFFC00300u)
#define RTC_PREN (*(volatile uint16_t *)0xFFC00314u)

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
    char line[64], n[12];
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
    jim_hal_log(JIM_LOG_INFO, "rtc", line);
}
