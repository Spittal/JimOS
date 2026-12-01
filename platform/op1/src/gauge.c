#include "gauge.h"

#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/platform/op1_twi.h"

#define GAUGE 0x64u
#define POLL_MS 8000u /* as the stock firmware polls it (E52) */

void jim_gauge_read(jim_gauge_reading *out)
{
    uint8_t count[2] = { 0, 0 };
    out->ok = jim_op1_twi_read(GAUGE, 0x00, &out->status, 1) == JIM_TWI_OK &&
              jim_op1_twi_read(GAUGE, 0x01, &out->control, 1) == JIM_TWI_OK &&
              jim_op1_twi_read(GAUGE, 0x02, count, 2) == JIM_TWI_OK;
    out->count = (uint16_t)(count[0] << 8 | count[1]);
}

static uint32_t next_poll, last_count, failures;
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
    char line[64], n[12];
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
    }
    jim_hal_log(JIM_LOG_INFO, "battery", line);
    last_count = r.count;
    have_last = 1;
    failures = 0;
}
