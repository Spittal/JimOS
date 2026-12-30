/*
 * jim/hal.h for a test or a benchmark of the core with no hardware behind it: no storage (every call fails, as on a
 * platform without one; ADR 0011), no screen to present to, no clock, radio, battery, jacks or motion. Every
 * function here is weak: a program that needs one to do something (a cycle counter, a storage in memory, a log it
 * reads) defines its own and the linker takes that.
 */
#include "jim/hal.h"

#define NONE __attribute__((weak))

NONE int jim_hal_store_list(const char *dir, uint32_t index, char *name, uint32_t name_max, uint32_t *bytes, int *is_dir)
{
    (void)dir, (void)index, (void)name, (void)name_max, (void)bytes, (void)is_dir;
    return -1;
}

NONE int32_t jim_hal_store_read(const char *path, uint32_t offset, void *buf, uint32_t max)
{
    (void)path, (void)offset, (void)buf, (void)max;
    return -1;
}

NONE int jim_hal_store_write(const char *path, const void *head, uint32_t head_bytes, const void *body,
                        uint32_t body_bytes)
{
    (void)path, (void)head, (void)head_bytes, (void)body, (void)body_bytes;
    return -1;
}

NONE int jim_hal_store_write_begin(const char *path, uint32_t bytes)
{
    (void)path, (void)bytes;
    return -1;
}

NONE int32_t jim_hal_store_write_part(const void *data, uint32_t bytes)
{
    (void)data, (void)bytes;
    return -1;
}

NONE void jim_hal_store_write_abort(void)
{
}

NONE int jim_hal_store_remove(const char *path)
{
    (void)path;
    return -1;
}

NONE int jim_hal_store_protected(const char *path)
{
    (void)path;
    return 0;
}

/* no streaming here: files are written whole */
NONE int jim_hal_store_stream_begin(const char *path, uint32_t head_bytes)
{
    (void)path, (void)head_bytes;
    return -1;
}

NONE int32_t jim_hal_store_stream(int handle, const void *data, uint32_t bytes)
{
    (void)handle, (void)data, (void)bytes;
    return -1;
}

NONE int jim_hal_store_stream_end(int handle, const void *head)
{
    (void)handle, (void)head;
    return -1;
}

NONE void jim_hal_store_stream_abort(int handle)
{
    (void)handle;
}

/* no storage: the settings' storage page says so */
NONE int jim_hal_storage_info(jim_storage_info *out)
{
    (void)out;
    return -1;
}

NONE int jim_hal_disk_mode(int on)
{
    (void)on;
    return -1; /* no disk mode */
}

NONE void jim_hal_disk_info(jim_disk_info *out)
{
    jim_disk_info none = { 0 };
    *out = none;
}

/* ---- the rest of the HAL: nothing there ---- */

NONE uint32_t jim_hal_present(void)
{
    return 0;
}

NONE uint32_t jim_hal_refreshes(uint32_t *period_us)
{
    *period_us = 0; /* no refresh to lock to (E179): the core's own frame clock */
    return 0;
}

NONE uint32_t jim_hal_cycles(void)
{
    return 0;
}

NONE uint32_t jim_hal_cycles_hz(void)
{
    return 0;
}

NONE void jim_hal_clear(void *p, uint32_t bytes)
{
    uint8_t *b = p;
    for (uint32_t i = 0; i < bytes; i++) {
        b[i] = 0;
    }
}

NONE int jim_hal_sound_in_select(jim_sound_in source)
{
    (void)source;
    return -1;
}

NONE int jim_hal_usb_out(jim_usb_out what)
{
    (void)what;
    return -1;
}

NONE int jim_hal_battery_low(void)
{
    return 0;
}

NONE int jim_hal_radio_tune(uint16_t freq)
{
    (void)freq;
    return -1;
}

NONE int jim_hal_radio_seek(int up)
{
    (void)up;
    return -1;
}

NONE int jim_hal_radio_deemphasis(unsigned us)
{
    (void)us;
    return -1;
}

NONE int jim_hal_usb_power(void)
{
    return -1;
}

NONE int jim_hal_clock_set(const jim_hal_datetime *to)
{
    (void)to;
    return JIM_CLOCK_SET_FAILED;
}

NONE int jim_hal_clock(jim_hal_datetime *out)
{
    (void)out;
    return -1;
}

NONE int jim_hal_volume(void)
{
    return -1;
}

NONE int jim_hal_radio_status(uint16_t *freq, uint8_t *rssi, uint8_t *snr, uint8_t *busy)
{
    (void)freq;
    (void)rssi;
    (void)snr;
    (void)busy;
    return -1;
}

NONE int jim_hal_motion(int16_t mg[3])
{
    (void)mg;
    return -1;
}

NONE int jim_hal_jacks(void)
{
    return -1;
}

NONE int jim_hal_speaker(int on)
{
    (void)on;
    return -1;
}

NONE int jim_hal_battery_charging(void)
{
    return -1;
}

NONE int jim_hal_battery_charge(jim_hal_battery *out)
{
    (void)out;
    return -1;
}

NONE int jim_hal_battery_percent(void)
{
    return -1; /* no battery here */
}

NONE void jim_hal_log(jim_log_level level, const char *module, const char *text)
{
    (void)level;
    (void)module;
    (void)text;
}

NONE int jim_hal_input_gain(int32_t half_db)
{
    return half_db;
}
