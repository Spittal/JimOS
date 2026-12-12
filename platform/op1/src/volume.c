#include "volume.h"

#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/platform/op1_audio.h"
#include "jim/platform/op1_codec.h"
#include "jim/platform/op1_twi.h"

#define KNOB 0x54u
#define POLL_MS 20u      /* while the knob moves */
#define IDLE_POLL_MS 60u /* at rest (E92: a read holds the main loop about 2 ms) */
#define MOVING_MS 1000u
#define KNOB_UP 0x16u /* the knob's ends as read (E52; E65: the low reading is the knob fully up) */
#define KNOB_DOWN 0xEAu
#define SPAN (KNOB_DOWN - KNOB_UP)
#define HPVOL_0DB 0x79u /* R2's 0 dB (data sheet): the top, never above (SAFETY.md S4) */
#define HYSTERESIS 2u   /* knob counts: the reading's jitter changes nothing */

uint16_t jim_volume_gain(uint32_t raw)
{
    const uint32_t travel = raw <= KNOB_UP ? SPAN : raw >= KNOB_DOWN ? 0u : KNOB_DOWN - raw;
    return (uint16_t)(32767u * (travel * travel) / (SPAN * SPAN));
}

static uint32_t next_poll, last_raw = 0xFFFFu, failures, logged_at, moved_at;

int jim_volume_position(void)
{
    if (last_raw > 0xFFu) {
        return -1;
    }
    const uint32_t travel = last_raw <= KNOB_UP ? SPAN : last_raw >= KNOB_DOWN ? 0u : KNOB_DOWN - last_raw;
    return (int)(travel * 1000u / SPAN);
}
static int started;
static int in_flight; /* E392: a split-phase read of the knob started, its result not yet taken */

static void read_failed(void)
{
    if (failures++ < 4) {
        jim_hal_log(JIM_LOG_WARN, "volume", "knob read failed");
    }
}

/* E392: the knob read by the TWI's split-phase read (E181: the same two transfers as the blocking read, run by the
 * TWI's interrupt), started in one pass and taken in a later one, where the blocking read held the main loop about
 * 2 ms (E92) 16 times a second, 50 while the knob moves. The first read, at start, is still the blocking one: the
 * gain is set before anything plays. The encoders' read (keys.c) is the other user: whichever is running, the other
 * waits a pass (JIM_TWI_BUSY). */
void jim_volume_poll(uint32_t now_ms)
{
    uint8_t bytes[2];
    if (in_flight) {
        const jim_twi_status status = jim_op1_twi_read_result(bytes);
        if (status == JIM_TWI_BUSY) {
            return;
        }
        in_flight = 0;
        if (status != JIM_TWI_OK) {
            read_failed();
            return;
        }
    } else {
        if (started && (int32_t)(now_ms - next_poll) < 0) {
            return;
        }
        if (started) {
            const jim_twi_status status = jim_op1_twi_read_start(KNOB, 0x00, 2);
            if (status == JIM_TWI_BUSY) {
                return; /* the encoders' read is running: at the next pass */
            }
            next_poll = now_ms + (now_ms - moved_at < MOVING_MS ? POLL_MS : IDLE_POLL_MS);
            if (status == JIM_TWI_OK) {
                in_flight = 1;
            } else {
                read_failed();
            }
            return;
        }
        next_poll = now_ms + IDLE_POLL_MS;
        if (jim_op1_twi_read(KNOB, 0x00, bytes, 2) != JIM_TWI_OK) {
            read_failed();
            return;
        }
    }
    const uint32_t raw = ((uint32_t)(bytes[0] & 0x0Fu) << 4 | bytes[1] >> 4) & 0xFFu;
    if (started && (raw > last_raw ? raw - last_raw : last_raw - raw) < HYSTERESIS) {
        return;
    }
    last_raw = raw;
    moved_at = now_ms;
    const uint16_t gain = jim_volume_gain(raw);
    jim_op1_audio_set_gain(gain);
    if (!started) {
        started = 1;
        const int status = jim_op1_codec_headphone(HPVOL_0DB);
        jim_hal_log(JIM_LOG_INFO, "volume", status ? "headphones to 0 dB: failed" : "headphones at 0 dB");
    }
    if ((int32_t)(now_ms - logged_at) >= 1000 || gain == 0u || gain == 32767u) { /* not every step of a turn */
        logged_at = now_ms;
        char line[48], n[12];
        jim_str_copy(line, sizeof line, "knob ");
        jim_decimal(n, (int32_t)raw);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, ": gain ");
        jim_decimal(n, (int32_t)gain);
        jim_str_append(line, sizeof line, n);
        jim_str_append(line, sizeof line, "/32767");
        jim_hal_log(JIM_LOG_INFO, "volume", line);
    }
}
