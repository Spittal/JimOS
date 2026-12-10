/*
 * Calendar dates as JimOS's clocks count them: whole days since 2010-01-01 (the epoch the OP-1's real-time clock has
 * always counted from, E84), in the 15 bits its day counter has (HRM rev 1.2 ch. 14, "Setting Time of Day", p14-13):
 * day 0 is 2010-01-01, day 32767 is 2099-09-18. One definition for the core (which checks a time before it asks a
 * platform to set it, E278) and for every platform's clock. Whole-number arithmetic (the civil-from-days algorithm);
 * main loop only (divisions).
 */
#ifndef JIM_DATE_H
#define JIM_DATE_H

#include <stdint.h>

#define JIM_DATE_DAYS_MAX 32767 /* 2099-09-18 */
/* The first year a clock may be set to (E278). 2010 is where a clock that was never set, or whose count ran out,
 * reads: a set date is told from it by its year (jim_hal_datetime's `set`). */
#define JIM_DATE_YEAR_MIN 2011u

static inline uint32_t jim_date_month_days(uint32_t year, uint32_t month) /* 28-31; month 1-12 */
{
    if (month == 2u) {
        return year % 4u == 0u && (year % 100u != 0u || year % 400u == 0u) ? 29u : 28u;
    }
    return 30u + ((month + (month >> 3)) & 1u);
}

/* Days since 2010-01-01, 0..JIM_DATE_DAYS_MAX; -1: not a real date (the 31st of a 30-day month, a 29th of February
 * out of a leap year) or outside what the count holds. */
static inline int32_t jim_date_days(uint32_t year, uint32_t month, uint32_t day)
{
    if (year < 2010u || year > 2099u || month < 1u || month > 12u || day < 1u || day > jim_date_month_days(year, month)) {
        return -1;
    }
    const uint32_t y = year - (month <= 2u ? 1u : 0u), era = y / 400u, yoe = y - era * 400u;
    const uint32_t doy = (153u * (month > 2u ? month - 3u : month + 9u) + 2u) / 5u + day - 1u;
    const uint32_t doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    const uint32_t days = era * 146097u + doe - 719468u - 14610u; /* since 0000-03-01, then 1970, then 2010 */
    return days <= (uint32_t)JIM_DATE_DAYS_MAX ? (int32_t)days : -1;
}

/* The date `days` after 2010-01-01. */
static inline void jim_date_from_days(uint32_t days, uint16_t *year, uint8_t *month, uint8_t *day)
{
    const uint32_t z = days + 14610u + 719468u, era = z / 146097u, doe = z - era * 146097u;
    const uint32_t yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    const uint32_t doy = doe - (365u * yoe + yoe / 4u - yoe / 100u), mp = (5u * doy + 2u) / 153u;
    const uint32_t m = mp < 10u ? mp + 3u : mp - 9u;
    *day = (uint8_t)(doy - (153u * mp + 2u) / 5u + 1u);
    *month = (uint8_t)m;
    *year = (uint16_t)(yoe + era * 400u + (m <= 2u ? 1u : 0u));
}

/* A date and a time of day in one word, as the real-time clock's own register holds them: days << 17 | hour << 12 |
 * minute << 6 | second. 0 for anything that isn't a real date and time a clock may be set to (2011-01-01 00:00:00 to
 * 2099-09-18 23:59:59); no settable time packs to 0 (its days are 365 at least). */
static inline uint32_t jim_date_pack(uint32_t year, uint32_t month, uint32_t day, uint32_t hour, uint32_t minute,
                                     uint32_t second)
{
    const int32_t days = year >= JIM_DATE_YEAR_MIN ? jim_date_days(year, month, day) : -1;
    if (days < 0 || hour > 23u || minute > 59u || second > 59u) {
        return 0;
    }
    return (uint32_t)days << 17 | hour << 12 | minute << 6 | second;
}

/* Whether `word` is what jim_date_pack gives for some settable time (a forged one is refused). */
static inline int jim_date_packed_ok(uint32_t word)
{
    uint16_t year;
    uint8_t month, day;
    jim_date_from_days(word >> 17, &year, &month, &day);
    return word != 0u && ((word >> 12) & 31u) <= 23u && ((word >> 6) & 63u) <= 59u && (word & 63u) <= 59u &&
           year >= JIM_DATE_YEAR_MIN;
}

#endif
