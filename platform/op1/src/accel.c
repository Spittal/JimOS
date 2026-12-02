/* The accelerometer (accel.h, E79). */
#include "accel.h"

#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/platform/op1_twi.h"

#define DEVICE 0x53u
#define POLL_MS 100u   /* while something wants the readings */
#define IDLE_MS 10000u  /* otherwise: three blocking reads (about 1.8 ms of the main loop) only for the log */
#define WANT_MS 1000u   /* a jim_accel_last call keeps the fast reads on this long */
#define LOG_MS 10000u

static int32_t last[3];
static int have, started;
static uint32_t next_poll, next_log, failures, wanted_until;
static int wanted;

int jim_accel_start(void)
{
    /* As the stock firmware, in its order (E52): BW_RATE, DATA_FORMAT, POWER_CTL standby, then measure. */
    int bad = 0;
    bad |= jim_op1_twi_write(DEVICE, 0x2C, 0x0A) != JIM_TWI_OK;
    bad |= jim_op1_twi_write(DEVICE, 0x31, 0x04) != JIM_TWI_OK;
    bad |= jim_op1_twi_write(DEVICE, 0x2D, 0x03) != JIM_TWI_OK;
    bad |= jim_op1_twi_write(DEVICE, 0x2D, 0x0B) != JIM_TWI_OK;
    started = !bad;
    jim_hal_log(bad ? JIM_LOG_WARN : JIM_LOG_INFO, "accel", bad ? "set-up not acknowledged" : "measuring");
    return bad;
}

void jim_accel_poll(uint32_t now_ms)
{
    if (!started || (int32_t)(now_ms - next_poll) < 0) {
        return;
    }
    wanted = wanted && (int32_t)(wanted_until - now_ms) > 0;
    next_poll = now_ms + (wanted ? POLL_MS : IDLE_MS);
    int32_t v[3];
    for (unsigned axis = 0; axis < 3; axis++) {
        uint8_t b[2];
        if (jim_op1_twi_read(DEVICE, (uint8_t)(0x32u + 2u * axis), b, 2) != JIM_TWI_OK) {
            if (failures++ < 4) {
                jim_hal_log(JIM_LOG_WARN, "accel", "read failed");
            }
            return;
        }
        /* Left justified (DATA_FORMAT bit 2), +-2 g: ten bits at the top of a signed 16-bit word, 3.9 mg each. */
        const int16_t raw = (int16_t)(b[0] | b[1] << 8);
        v[axis] = (int32_t)(raw >> 6) * 39 / 10;
    }
    for (unsigned axis = 0; axis < 3; axis++) {
        last[axis] = v[axis];
    }
    have = 1;
    if ((int32_t)(now_ms - next_log) >= 0) {
        next_log = now_ms + LOG_MS;
        char line[48], n[12];
        jim_str_copy(line, sizeof line, "x ");
        for (unsigned axis = 0; axis < 3; axis++) {
            jim_decimal(n, v[axis]);
            jim_str_append(line, sizeof line, n);
            jim_str_append(line, sizeof line, axis == 0 ? " y " : axis == 1 ? " z " : " mg");
        }
        jim_hal_log(JIM_LOG_INFO, "accel", line);
    }
}

int jim_accel_last(int32_t out[3], uint32_t now_ms)
{
    if (!wanted || (int32_t)(next_poll - (now_ms + POLL_MS)) > 0) {
        next_poll = now_ms; /* asked for: read at the next poll, then every 100 ms while asked */
    }
    wanted = 1;
    wanted_until = now_ms + WANT_MS;
    for (unsigned axis = 0; axis < 3; axis++) {
        out[axis] = last[axis];
    }
    return have;
}
