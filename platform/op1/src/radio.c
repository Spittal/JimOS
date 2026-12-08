/*
 * The FM receiver: an Si47xx at 0x11 (radio.h; E208-E210). A step a main-loop pass, never waiting in place: it is
 * powered up, its revision read, TE-BOOT's properties set, tuned as TE-BOOT's test tunes it, then the band scanned by
 * seeking down to its bottom and up to its top, each station logged; then back to the strongest.
 *
 * Every byte sent is one of SAFETY.md S4's listed commands (twi_allowlist.def), every read a listed status read
 * (twi_reads.def); the driver refuses anything else. AN332's protocol: a command is sent once the status byte's CTS
 * (bit 7) is set; a tune or seek ends when GET_INT_STATUS's STCINT (bit 0) is; FM_TUNE_STATUS with INTACK then gives
 * the frequency (10 kHz), the RSSI (dBuV), the SNR (dB) and BLTF (bit 7 of its first byte: a seek met the band's end).
 */
#include "radio.h"

#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/platform/op1_twi.h"

#define RADIO 0x11u
#define CTS 0x80u
#define ERR 0x40u
#define STCINT 0x01u
#define CTS_MS 300u      /* POWER_UP's 110 ms (AN332 Table 31) with room */
#define CRYSTAL_MS 600u  /* at least 500 ms from POWER_UP to the first tune with the crystal (AN332, POWER_UP) */
#define STC_MS 15000u    /* a seek across the band with nothing in it */
#define STATIONS 48u

static const uint8_t power_up[] = { 0x01, 0x50, 0x05 };
static const uint8_t get_rev[] = { 0x10 };
static const uint8_t debug_off[] = { 0x12, 0x00, 0xFF, 0x00, 0x00, 0x00 };
static const uint8_t properties[][6] = { /* TE-BOOT's, in its order (E208) */
    { 0x12, 0x00, 0x00, 0x01, 0x00, 0x01 }, { 0x12, 0x00, 0x11, 0x00, 0x00, 0x01 },
    { 0x12, 0x00, 0x13, 0x03, 0x00, 0x00 }, { 0x12, 0x00, 0x33, 0x02, 0x00, 0x00 },
    { 0x12, 0x00, 0x14, 0x03, 0x00, 0x06 }, { 0x12, 0x00, 0x14, 0x04, 0x00, 0x14 },
    { 0x12, 0x00, 0x13, 0x03, 0x00, 0x00 }, { 0x12, 0x00, 0x40, 0x00, 0x00, 0x3F },
    { 0x12, 0x00, 0x11, 0x07, 0x00, 0x00 },
};
static const uint8_t tune_924[] = { 0x20, 0x00, 0x24, 0x18, 0x00 };
static const uint8_t int_status[] = { 0x14 };
static const uint8_t seek_up[] = { 0x21, 0x08 };
static const uint8_t seek_down[] = { 0x21, 0x00 };
static const uint8_t tune_status[] = { 0x22, 0x01 };

enum {
    IDLE, POWER, CRYSTAL, REV, PROPS, TUNE, TO_BOTTOM, SCAN, BACK, DONE, FAILED,
};

static struct {
    int state;
    int waiting;        /* 0: send the step's command; 1: wait for CTS; 2: wait for STC */
    uint32_t since;     /* ms: the wait's start */
    unsigned prop, back; /* back: the strongest's frequency (10 kHz) */
    uint8_t firmware[2];
    unsigned found;
    uint16_t freq[STATIONS];
    uint8_t rssi[STATIONS], snr[STATIONS];
} r __attribute__((section(".sdram"))); /* main loop only: SDRAM */

static void say(const char *text)
{
    jim_hal_log(JIM_LOG_INFO, "radio", text);
}

static void fail(const char *why)
{
    jim_hal_log(JIM_LOG_WARN, "radio", why);
    r.state = FAILED;
}

static int send(const uint8_t *data, unsigned length, uint32_t now_ms)
{
    if (jim_op1_twi_command(RADIO, data, length) != JIM_TWI_OK) {
        fail("a command wasn't taken (I2C)");
        return 0;
    }
    r.waiting = 1;
    r.since = now_ms;
    return 1;
}

/* 1 when the status says CTS (after a command: it has been taken), 0 while waiting, -1 on a failure. */
static int cts(uint32_t now_ms, uint32_t limit_ms)
{
    uint8_t status = 0;
    if (jim_op1_twi_status_read(RADIO, &status, 1) != JIM_TWI_OK) {
        fail("no status (I2C)");
        return -1;
    }
    if (status & CTS) {
        if (status & ERR) {
            say("a command answered ERR (an argument it doesn't take)"); /* AN332: the command is ignored */
        }
        return 1;
    }
    if (now_ms - r.since >= limit_ms) {
        fail("no CTS in time");
        return -1;
    }
    return 0;
}

/* After a tune or seek: GET_INT_STATUS until STCINT, then FM_TUNE_STATUS's 8 bytes into `out`. 1 done, 0 waiting. */
static int tuned(uint32_t now_ms, uint8_t out[8])
{
    if (r.waiting == 1) { /* the tune or seek taken: now its completion */
        const int c = cts(now_ms, CTS_MS);
        if (c <= 0) {
            return 0;
        }
        r.waiting = 2;
        r.since = now_ms;
        return 0;
    }
    uint8_t status = 0;
    if (jim_op1_twi_command(RADIO, int_status, 1) != JIM_TWI_OK ||
        jim_op1_twi_status_read(RADIO, &status, 1) != JIM_TWI_OK) {
        fail("no interrupt status (I2C)");
        return 0;
    }
    if (!(status & STCINT)) {
        if (now_ms - r.since >= STC_MS) {
            fail("a tune or seek didn't complete (no STC)");
        }
        return 0;
    }
    if (jim_op1_twi_command(RADIO, tune_status, 2) != JIM_TWI_OK) {
        fail("no tune status (I2C)");
        return 0;
    }
    for (int tries = 0; tries < 1000; tries++) { /* CTS within microseconds */
        if (jim_op1_twi_status_read(RADIO, out, 8) != JIM_TWI_OK) {
            fail("no tune status read (I2C)");
            return 0;
        }
        if (out[0] & CTS) {
            r.waiting = 0;
            return 1;
        }
    }
    fail("no CTS for the tune status");
    return 0;
}

static void say_station(const char *what, const uint8_t s[8])
{
    char line[96], n[12];
    const unsigned f = (unsigned)s[2] << 8 | s[3];
    jim_str_copy(line, sizeof line, what);
    jim_decimal(n, (int32_t)(f / 100u));
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, ".");
    jim_decimal(n, (int32_t)(f % 100u / 10u));
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, " MHz, RSSI ");
    jim_decimal(n, s[4]);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, " dBuV, SNR ");
    jim_decimal(n, s[5]);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, " dB");
    jim_str_append(line, sizeof line, (s[1] & 0x01u) ? ", valid" : "");
    jim_str_append(line, sizeof line, (s[1] & 0x80u) ? ", the band's end" : "");
    say(line);
}

void jim_radio_start(void)
{
    r.state = POWER;
    r.waiting = 0;
    r.found = 0;
}

void jim_radio_poll(uint32_t now_ms)
{
    uint8_t s[9];
    switch (r.state) {
    case POWER:
        if (!r.waiting) {
            say("power up: FM receive, the crystal, analog out");
            send(power_up, sizeof power_up, now_ms);
        } else if (cts(now_ms, CTS_MS) > 0) {
            r.waiting = 0;
            r.since = now_ms;
            r.state = CRYSTAL;
        }
        break;
    case CRYSTAL:
        if (now_ms - r.since >= CRYSTAL_MS) {
            r.state = REV;
        }
        break;
    case REV:
        if (!r.waiting) {
            send(get_rev, sizeof get_rev, now_ms);
        } else if (cts(now_ms, CTS_MS) > 0) {
            if (jim_op1_twi_status_read(RADIO, s, 9) != JIM_TWI_OK) {
                fail("no revision (I2C)");
                break;
            }
            char line[80], n[12];
            jim_str_copy(line, sizeof line, "Si47");
            jim_hex(n, s[1], 2);
            jim_str_append(line, sizeof line, n);
            jim_str_append(line, sizeof line, ", firmware ");
            const char fw[] = { (char)s[2], '.', (char)s[3], 0 };
            jim_str_append(line, sizeof line, fw);
            jim_str_append(line, sizeof line, ", component ");
            const char cmp[] = { (char)s[6], '.', (char)s[7], 0 };
            jim_str_append(line, sizeof line, cmp);
            jim_str_append(line, sizeof line, ", revision ");
            const char rev[] = { (char)s[8], 0 };
            jim_str_append(line, sizeof line, rev);
            say(line);
            r.firmware[0] = s[2];
            r.firmware[1] = s[3];
            r.waiting = 0;
            r.prop = 0;
            r.state = PROPS;
        }
        break;
    case PROPS: /* 0xFF00 first, for firmware 6.0 only (TE-BOOT's), then its properties */
        if (!r.waiting) {
            if (r.prop == 0 && !(r.firmware[0] == '6' && r.firmware[1] == '0')) {
                r.prop = 1;
            }
            if (r.prop == 0) {
                send(debug_off, sizeof debug_off, now_ms);
            } else {
                send(properties[r.prop - 1], 6, now_ms);
            }
        } else if (cts(now_ms, CTS_MS) > 0) {
            r.waiting = 0;
            if (++r.prop > sizeof properties / sizeof properties[0]) {
                say("properties set (TE-BOOT's)");
                r.state = TUNE;
            }
        }
        break;
    case TUNE:
        if (!r.waiting) {
            send(tune_924, sizeof tune_924, now_ms);
        } else if (tuned(now_ms, s)) {
            say_station("tuned as TE-BOOT's test: ", s);
            r.state = TO_BOTTOM;
        }
        break;
    case TO_BOTTOM: /* seek down until the band's bottom */
        if (!r.waiting) {
            send(seek_down, sizeof seek_down, now_ms);
        } else if (tuned(now_ms, s) && (s[1] & 0x80u)) {
            say("at the band's bottom: scanning up");
            r.state = SCAN;
        }
        break;
    case SCAN:
        if (!r.waiting) {
            send(seek_up, sizeof seek_up, now_ms);
        } else if (tuned(now_ms, s)) {
            if (s[1] & 0x80u) {
                char line[48], n[12];
                jim_str_copy(line, sizeof line, "the scan is done: stations ");
                jim_decimal(n, (int32_t)r.found);
                jim_str_append(line, sizeof line, n);
                say(line);
                unsigned best = 0;
                for (unsigned i = 1; i < r.found; i++) {
                    best = r.rssi[i] > r.rssi[best] ? i : best;
                }
                r.back = r.found ? r.freq[best] : 0; /* seek down until there: seeks aren't repeatable enough to count */
                r.state = r.found ? BACK : DONE;
                break;
            }
            say_station("station: ", s);
            if (r.found < STATIONS) {
                r.freq[r.found] = (uint16_t)(s[2] << 8 | s[3]);
                r.rssi[r.found] = s[4];
                r.snr[r.found] = s[5];
                r.found++;
            }
        }
        break;
    case BACK:
        if (!r.waiting) {
            send(seek_down, sizeof seek_down, now_ms);
        } else if (tuned(now_ms, s)) {
            if (((unsigned)s[2] << 8 | s[3]) == r.back) {
                say_station("on the strongest: ", s);
                r.state = DONE;
            } else if (s[1] & 0x80u) {
                say_station("the strongest wasn't found again; at ", s);
                r.state = DONE;
            }
        }
        break;
    default:
        break;
    }
}
