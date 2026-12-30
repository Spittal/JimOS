#include "gauge.h"

#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/platform/op1_twi.h"

#define GAUGE 0x64u
#define POLL_MS 8000u /* as the stock firmware polls it (E52) */
/* E482: the prescaler 64 (B[5:3] = 110), as the stock firmware switches to on an overflow (E66): the whole 1,800 mAh
 * battery fits the count, where at 16 (0xE0) it held about 700 mAh. VBAT alert at 3.0 V, AL/CC off, running. */
#define CONTROL 0xF0u
/* E482, measured on the unit, a charge from empty (the gauge had lost its power and started again at 0x7FFF) until the
 * charger ended it: 28,730 counts at the prescaler 64, the count then 0xF611. The percent needs only these two. */
#define COUNT_FULL 0xF611u
#define SPAN_AT_M64 28730u
/* For mAh: those counts taken as the battery's rated 1,800 mAh (the guide's), 62.7 uAh each at 64. An assumption: it
 * makes the sense resistor about 34 mOhm, where the data sheet's example, 50, would make the battery 1,221 mAh. */
#define LSB_UAH_AT_M128 125u
#define CAPACITY_UAH 1800000u

int jim_gauge_percent(uint8_t control, uint16_t count)
{
    const uint32_t m = 1u << ((control >> 3) & 7u);
    const uint32_t below = count < COUNT_FULL ? (COUNT_FULL - count) * m / 64u : 0u; /* at the prescaler 64 */
    return below >= SPAN_AT_M64 ? 0 : (int)(100u - (below * 100u + SPAN_AT_M64 / 2u) / SPAN_AT_M64);
}

/* E483: counts to uAh at the control's prescaler. */
static int32_t counts_uah(uint8_t control, int32_t counts)
{
    return counts * (int32_t)LSB_UAH_AT_M128 * (int32_t)(1u << ((control >> 3) & 7u)) / 128;
}

#define WINDOW 8u /* polls: about a minute, so one count (19 mA over a single poll at the prescaler 64) isn't a step */
static int16_t changes[WINDOW];
static uint32_t changes_at, changes_kept;
static int32_t window_counts;
static uint8_t last_control;

/* A poll's change of the count, into the window. */
static void window_add(int32_t change)
{
    const uint32_t at = changes_at++ % WINDOW;
    window_counts += change - (changes_kept == WINDOW ? changes[at] : 0);
    changes[at] = (int16_t)change;
    changes_kept += changes_kept < WINDOW;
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
static uint32_t rising, still; /* polls in a row, on cable power: the count went up; then it didn't move at all */
#define ROSE 15u        /* 2 minutes: a charge, not a stray count */
#define STILL 38u       /* 5 minutes without one count (under 1 mA): the charger has let go of the battery */
#define FULL_FROM 85    /* percent: a count that stops lower isn't full (the charger paused: heat, a fault) */
static int restarted; /* E207: control written once at start, if it read otherwise (E482: 0xF0) */

static int have_last;

/* E482 (the owner's approval, 2026-12-29): the count set at a known point, a charge that ended, so the percent doesn't
 * drift and is right again after the battery ran flat (the gauge then starts at 0x7FFF). The LTC2941's order (data
 * sheet Rev. C, p. 11, "Accumulated Charge Registers"): its analog part shut down, the count's two bytes, on again. */
static void set_full(uint16_t was)
{
    const int ok = jim_op1_twi_write(GAUGE, 0x01, CONTROL | 1u) == JIM_TWI_OK &&
                   jim_op1_twi_write(GAUGE, 0x02, COUNT_FULL >> 8) == JIM_TWI_OK &&
                   jim_op1_twi_write(GAUGE, 0x03, COUNT_FULL & 0xFFu) == JIM_TWI_OK;
    if (jim_op1_twi_write(GAUGE, 0x01, CONTROL) != JIM_TWI_OK) {
        restarted = 0; /* it must not stay stopped: the next poll finds the control and writes it */
    }
    char said[64], h[5];
    jim_str_copy(said, sizeof said, ok ? "charged: the count set to full, was " : "charged: setting the count failed, was ");
    jim_hex(h, was, 4);
    jim_str_append(said, sizeof said, h);
    jim_hal_log(ok ? JIM_LOG_INFO : JIM_LOG_WARN, "battery", said);
    have_last = 0; /* no change across it */
    window_counts = 0;
    changes_at = changes_kept = 0;
    charging = 0;
}

/* A poll's change of the count: 1 once the charge has ended full. Only a charge seen rising counts: a battery used a
 * little and plugged in again isn't charged until it has fallen to the charger's recharge threshold, and its count,
 * still from the start, is right as it is. */
static int charge_ended(int32_t change, int percent)
{
    if (jim_hal_usb_power() <= 0 || change < 0) {
        rising = still = 0;
        return 0;
    }
    if (change > 0) {
        rising += rising < ROSE;
        still = 0;
        return 0;
    }
    if (rising < ROSE || ++still < STILL) {
        return 0;
    }
    rising = still = 0; /* once a charge */
    return percent >= FULL_FROM;
}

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
    if (!restarted && r.control != CONTROL) {
        /* E207: the stock firmware's control (E52), so the gauge counts: this unit's read 0xFF, its analog part shut
         * down (bit 0) and the count frozen. Once a start; the next read shows what it took. */
        restarted = 1;
        char said[64], h[4];
        jim_str_copy(said, sizeof said, "control ");
        jim_hex(h, r.control, 2);
        jim_str_append(said, sizeof said, h);
        jim_str_append(said, sizeof said, jim_op1_twi_write(GAUGE, 0x01, CONTROL) == JIM_TWI_OK
                                              ? ": 0xF0 written (prescaler 64), counting"
                                              : ": the 0xF0 write failed");
        jim_hal_log(JIM_LOG_INFO, "battery", said);
        have_last = 0; /* the count's change from here on, not across the restart */
        return;
    }
    int ended = 0;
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
        if ((change < 0) != (window_counts < 0)) { /* it turned round (a cable in or out): the minute before says nothing */
            window_counts = 0;
            changes_at = changes_kept = 0;
        }
        window_add(change);
        ended = charge_ended(change, jim_gauge_percent(r.control, r.count));
        /* E483: nearly full, the current is under a count a poll: still charging while the last minute rose */
        charging = change > 0 || (change == 0 && window_counts > 0);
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
    last_control = r.control;
    last_count = r.count;
    have_last = 1;
    failures = 0;
    if (ended && r.count != COUNT_FULL) {
        set_full(r.count);
    }
}

int jim_gauge_charge(int32_t *charge_mah, int32_t *capacity_mah, int32_t *current_ma)
{
    if (last_percent < 0) {
        return -1;
    }
    const int32_t left = (int32_t)CAPACITY_UAH - (last_count < COUNT_FULL ? counts_uah(last_control, (int32_t)(COUNT_FULL - last_count)) : 0);
    *charge_mah = left > 0 ? left / 1000 : 0;
    *capacity_mah = (int32_t)(CAPACITY_UAH / 1000u);
    /* uAh over the window's polls of 8 s: 450 of them an hour */
    *current_ma = changes_kept ? counts_uah(last_control, window_counts) * 9 / (int32_t)(changes_kept * 20u) : 0;
    return 0;
}
