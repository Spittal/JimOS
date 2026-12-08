#include "gauge.h"

#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/platform/op1_twi.h"

#define GAUGE 0x64u
#define POLL_MS 8000u /* as the stock firmware polls it (E52) */
/* E67's assumptions (gauge.h): unverified. */
#define COUNT_FULL 0xFFFFu
#define LSB_UAH_AT_M128 85u /* 0.085 mAh a count at M = 128 and 50 mOhm, in uAh */
#define CAPACITY_UAH 1800000u

int jim_gauge_percent(uint8_t control, uint16_t count)
{
    const uint32_t m = 1u << ((control >> 3) & 7u);
    const uint32_t below_full = COUNT_FULL - count;
    const uint32_t used_uah = below_full * LSB_UAH_AT_M128 * m / 128u; /* at most 65535 x 85 x 128: fits */
    return used_uah >= CAPACITY_UAH ? 0 : (int)(100u - used_uah * 100u / CAPACITY_UAH);
}

static int last_percent = -1;
static int charging = -1; /* E70: the count rose at the last read: 1; fell or held: 0; -1 not known yet */

int jim_gauge_charging(void)
{
    return charging;
}

/* E83: status bit A[1], the VBAT alert: the battery below the control register's threshold (B[7:6] = 11, 3.0 V,
 * as the stock firmware leaves it; LTC2941 data sheet Rev. C, Table 2 and 3). Low once two reads in a row (8 s
 * apart) have it while the count isn't rising. */
static int vbat_alerts, low;

int jim_gauge_low(void)
{
    return low;
}

int jim_gauge_last_percent(void)
{
    return last_percent;
}

void jim_gauge_read(jim_gauge_reading *out)
{
    uint8_t count[2] = { 0, 0 };
    out->ok = jim_op1_twi_read(GAUGE, 0x00, &out->status, 1) == JIM_TWI_OK &&
              jim_op1_twi_read(GAUGE, 0x01, &out->control, 1) == JIM_TWI_OK &&
              jim_op1_twi_read(GAUGE, 0x02, count, 2) == JIM_TWI_OK;
    out->count = (uint16_t)(count[0] << 8 | count[1]);
}

static uint32_t next_poll, last_count, failures;
static int restarted; /* E207: control written back to the stock firmware's 0xE0 once, if it read otherwise */

uint32_t jim_gauge_last_count(void)
{
    return last_count;
}
static int have_last;

void jim_gauge_poll(uint32_t now_ms)
{
    if (have_last && (int32_t)(now_ms - next_poll) < 0) {
        return;
    }
    next_poll = now_ms + POLL_MS;
    jim_gauge_reading r;
    jim_gauge_read(&r);
    if (!r.ok) {
        have_last = 1; /* try again at the next poll, not every pass */
        if (failures++ < 4) {
            jim_hal_log(JIM_LOG_WARN, "battery", "gauge read failed");
        }
        return;
    }
    if (!restarted && r.control != 0xE0u) {
        /* E207: the stock firmware's control (E52), so the gauge counts: this unit's read 0xFF, its analog part shut
         * down (bit 0) and the count frozen. Once a start; the next read shows what it took. */
        restarted = 1;
        char said[64], h[4];
        jim_str_copy(said, sizeof said, "control ");
        jim_hex(h, r.control, 2);
        jim_str_append(said, sizeof said, h);
        jim_str_append(said, sizeof said, jim_op1_twi_write(GAUGE, 0x01, 0xE0) == JIM_TWI_OK
                                              ? ": 0xE0 written (the stock's), counting"
                                              : ": the 0xE0 write failed");
        jim_hal_log(JIM_LOG_INFO, "battery", said);
        have_last = 0; /* the count's change from here on, not across the restart */
        return;
    }
    char line[80], n[12];
    jim_str_copy(line, sizeof line, "status ");
    jim_hex(n, r.status, 2);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, " control ");
    jim_hex(n, r.control, 2);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, " count ");
    jim_hex(n, r.count, 4);
    jim_str_append(line, sizeof line, n);
    if (have_last && failures == 0u) {
        const int32_t change = (int32_t)r.count - (int32_t)last_count;
        jim_str_append(line, sizeof line, change > 0 ? " +" : " ");
        jim_decimal(n, change);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, change > 0 ? " (charging)" : change < 0 ? " (draining)" : "");
        charging = change > 0;
        vbat_alerts = (r.status & 0x02u) && !charging ? vbat_alerts + 1 : 0;
        if (vbat_alerts >= 2 && !low) {
            low = 1;
            jim_hal_log(JIM_LOG_WARN, "battery", "low: below 3.0 V (the gauge's VBAT alert) twice, not charging");
        }
    }
    last_percent = jim_gauge_percent(r.control, r.count);
    jim_str_append(line, sizeof line, " ~");
    jim_decimal(n, last_percent);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, "%");
    jim_hal_log(JIM_LOG_INFO, "battery", line);
    last_count = r.count;
    have_last = 1;
    failures = 0;
}
