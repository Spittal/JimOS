#include "keys_scan.h"

#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/platform/op1_twi.h"

/*
 * Reads only. The expanders are already set up as TE-BOOT sets them: every
 * panel script plays TE-BOOT's whole expander configuration (pull-ups,
 * directions, interrupt-on-change, 0x26 and 0x27's outputs) as part of its
 * traffic (panel_sequence.def, S8), so the image adds no I2C write.
 */
/* 0x20 too (its inputs, if any, may be keys). */
static const uint8_t expanders[] = { 0x20, 0x22, 0x23, 0x24, 0x25, 0x26 };
#define EXPANDERS (sizeof expanders / sizeof expanders[0])

static uint16_t last[EXPANDERS];
static uint8_t known[EXPANDERS];

static void hex2(char *out, uint8_t v)
{
    jim_hex(out, v, 2);
}

static void log_status(const char *what, uint8_t device, jim_twi_status status)
{
    char line[48];
    jim_str_copy(line, sizeof line, what);
    char hex[4];
    hex2(hex, device);
    jim_str_append(line, sizeof line, " 0x");
    jim_str_append(line, sizeof line, hex);
    jim_str_append(line, sizeof line, status == JIM_TWI_REFUSED ? ": refused" : status == JIM_TWI_NACK ? ": no answer"
                                                                                                         : ": timeout");
    jim_hal_log(JIM_LOG_WARN, "keys", line);
}

void jim_keys_scan_init(void)
{
    jim_hal_log(JIM_LOG_INFO, "keys", "scanning 0x20 0x22-0x26 (GPIOA/B); press each key once");
    jim_keys_scan();
}

void jim_keys_scan(void)
{
    for (unsigned e = 0; e < EXPANDERS; e++) {
        uint8_t bytes[2];
        const jim_twi_status status = jim_op1_twi_read(expanders[e], 0x12, bytes, 2);
        if (status != JIM_TWI_OK) {
            if (known[e] != 2) {
                log_status("read", expanders[e], status);
                known[e] = 2; /* said once */
            }
            continue;
        }
        const uint16_t now = (uint16_t)(bytes[0] | bytes[1] << 8); /* A in the low byte */
        char line[48], hex[4];
        if (known[e] != 1) {
            jim_str_copy(line, sizeof line, "0x");
            hex2(hex, expanders[e]);
            jim_str_append(line, sizeof line, hex);
            jim_str_append(line, sizeof line, " A=");
            hex2(hex, bytes[0]);
            jim_str_append(line, sizeof line, hex);
            jim_str_append(line, sizeof line, " B=");
            hex2(hex, bytes[1]);
            jim_str_append(line, sizeof line, hex);
            jim_hal_log(JIM_LOG_INFO, "keys", line);
            known[e] = 1;
            last[e] = now;
            continue;
        }
        const uint16_t changed = (uint16_t)(now ^ last[e]);
        for (int bit = 0; bit < 16; bit++) {
            if (changed & (1u << bit)) {
                /* "0x22 A3 0": expander, port and pin, the level now (0: pulled low, a key pressed if active low) */
                jim_str_copy(line, sizeof line, "0x");
                hex2(hex, expanders[e]);
                jim_str_append(line, sizeof line, hex);
                const char pin[5] = { ' ', bit < 8 ? 'A' : 'B', (char)('0' + bit % 8), ' ', 0 };
                jim_str_append(line, sizeof line, pin);
                jim_str_append(line, sizeof line, now & (1u << bit) ? "1" : "0");
                jim_hal_log(JIM_LOG_INFO, "keys", line);
            }
        }
        last[e] = now;
    }
}
