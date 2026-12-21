/*
 * The FM receiver: an Si4704 at 0x11 (radio.h; E208-E210, E213). A service the main loop steps, never waiting in
 * place: powered up when asked (POWER_UP, the crystal's 500 ms, GET_REV, TE-BOOT's properties with the de-emphasis
 * asked for: 75 us, the chip's default, until the core asks for 50; issue #66), then a tune or a seek at a time, its
 * signal read every half second while tuned, a new de-emphasis between them; powered down when asked.
 *
 * Every byte sent is one of SAFETY.md S4's listed commands (twi_allowlist.def; the tune's frequency within its listed
 * range), every read a listed status read (twi_reads.def): the driver refuses anything else. AN332's protocol: a
 * command once the status byte's CTS (bit 7) is set; a tune or seek ends when GET_INT_STATUS's STCINT (bit 0) is;
 * FM_TUNE_STATUS with INTACK then gives the frequency (10 kHz), the RSSI (dBuV), the SNR (dB) and BLTF.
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
#define STC_MS 15000u    /* a seek across a band with nothing in it */
#define SIGNAL_MS 500u   /* the signal read while tuned */
#define FREQ_LOW 6400u
#define FREQ_HIGH 10800u
#define FREQ_START 8810u /* 88.10 MHz, TE-BOOT's own test frequency, until one is asked for */

static const uint8_t power_up[] = { 0x01, 0x50, 0x05 };
static const uint8_t power_down[] = { 0x11 };
static const uint8_t get_rev[] = { 0x10 };
static const uint8_t debug_off[] = { 0x12, 0x00, 0xFF, 0x00, 0x00, 0x00 };
/* TE-BOOT's (E208), in its order, but two: its de-emphasis is the one asked for (FM_DEEMPHASIS, AN332 207003A p39:
 * DEEMPH 1 = 50 us, 2 = 75 us, the default; set only while powered up), and its 0x3302 = 0, which is
 * AM_SOFT_MUTE_MAX_ATTENUATION (AN332 207003A Table 9, p70: the AM receivers' properties), isn't sent: the Si4704 is
 * FM only, it answered ERR to it at every power-up (status bit 6, Table 6, p13; E210, E263) and ignored it. */
static const uint8_t gpo_ien[] = { 0x12, 0x00, 0x00, 0x01, 0x00, 0x01 };
static const uint8_t deemphasis_50[] = { 0x12, 0x00, 0x11, 0x00, 0x00, 0x01 };
static const uint8_t deemphasis_75[] = { 0x12, 0x00, 0x11, 0x00, 0x00, 0x02 };
static const uint8_t soft_mute_snr[] = { 0x12, 0x00, 0x13, 0x03, 0x00, 0x00 };
static const uint8_t seek_snr[] = { 0x12, 0x00, 0x14, 0x03, 0x00, 0x06 };
static const uint8_t seek_rssi[] = { 0x12, 0x00, 0x14, 0x04, 0x00, 0x14 };
static const uint8_t volume[] = { 0x12, 0x00, 0x40, 0x00, 0x00, 0x3F };
static const uint8_t antenna[] = { 0x12, 0x00, 0x11, 0x07, 0x00, 0x00 };
#define DEEMPHASIS_AT 1u /* the de-emphasis's place in the list: deemphasis() */
static const uint8_t *const properties[] = { gpo_ien, 0, soft_mute_snr, seek_snr, seek_rssi, volume, antenna };
static const uint8_t int_status[] = { 0x14 };
static const uint8_t seek_up[] = { 0x21, 0x08 };
static const uint8_t seek_down[] = { 0x21, 0x00 };
static const uint8_t tune_status[] = { 0x22, 0x01 };
static const uint8_t rsq_status[] = { 0x23, 0x00 };

enum { OFF, POWERING, CRYSTAL, REV, PROPS, READY, MOVING, SETTING, FAILED };

static struct {
    int state;
    int waiting;          /* the command sent, its CTS not yet seen (2: its STC) */
    uint32_t since;       /* ms */
    uint32_t signal_at;   /* ms: the signal's next read */
    unsigned prop;
    uint8_t firmware[2];
    /* the requests not yet sent (issue #65): a tune and a seek apart, so a seek asked after a tune (green's next detent
     * while blue's tune waits for a seek to end, E232) doesn't drop it: the tune goes first and the seek from there. A
     * tune drops a seek asked before it: where to be is the newer request. */
    int want_tune;        /* 1: tune to want_freq */
    int want_seek;        /* 0, or 1 up, -1 down */
    uint16_t want_freq;
    uint16_t freq;        /* 10 kHz, as the chip last said */
    uint8_t rssi, snr;
    int moving;           /* a tune or seek running */
    int on;               /* asked to be on */
    uint8_t deemphasis_50; /* issue #66: 50 us asked for (0: 75 us, the chip's default) */
    uint8_t want_deemphasis; /* and not yet sent since it was asked for while powered up */
    uint8_t sent[4];      /* the last command's first bytes, to name it if it answers ERR */
    uint8_t sent_length;
} r __attribute__((section(".sdram"))); /* main loop only */

static const uint8_t *deemphasis(void)
{
    return r.deemphasis_50 ? deemphasis_50 : deemphasis_75;
}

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
    r.sent_length = (uint8_t)(length < sizeof r.sent ? length : sizeof r.sent);
    for (unsigned i = 0; i < r.sent_length; i++) {
        r.sent[i] = data[i];
    }
    r.waiting = 1;
    r.since = now_ms;
    return 1;
}

/* 1 when the status has CTS (the command taken), 0 while waiting, -1 on a failure. */
static int cts(uint32_t now_ms)
{
    uint8_t status = 0;
    if (jim_op1_twi_status_read(RADIO, &status, 1) != JIM_TWI_OK) {
        fail("no status (I2C)");
        return -1;
    }
    if (status & CTS) {
        if (status & ERR) { /* AN332 Table 6, p13: an invalid argument; the command is ignored */
            char line[80], n[4];
            jim_str_copy(line, sizeof line, "command");
            for (unsigned i = 0; i < r.sent_length; i++) {
                jim_hex(n, r.sent[i], 2);
                jim_str_append(line, sizeof line, " ");
                jim_str_append(line, sizeof line, n);
            }
            jim_str_append(line, sizeof line, " answered ERR (an argument it doesn't take)");
            say(line);
        }
        return 1;
    }
    if (now_ms - r.since >= CTS_MS) {
        fail("no CTS in time");
        return -1;
    }
    return 0;
}

/* A command with a response: sent, CTS awaited in place (microseconds for these: AN332 Table 31), `n` bytes read. */
static int ask(const uint8_t *cmd, unsigned length, uint8_t *out, unsigned n)
{
    if (jim_op1_twi_command(RADIO, cmd, length) != JIM_TWI_OK) {
        return 0;
    }
    for (int tries = 0; tries < 1000; tries++) {
        if (jim_op1_twi_status_read(RADIO, out, n) != JIM_TWI_OK) {
            return 0;
        }
        if (out[0] & CTS) {
            return 1;
        }
    }
    return 0;
}

static void say_tuned(const char *what)
{
    char line[80], n[12];
    jim_str_copy(line, sizeof line, what);
    jim_decimal(n, (int32_t)(r.freq / 100u));
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, ".");
    jim_decimal(n, (int32_t)(r.freq % 100u / 10u));
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, " MHz, RSSI ");
    jim_decimal(n, r.rssi);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, " dBuV, SNR ");
    jim_decimal(n, r.snr);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, " dB");
    say(line);
}

void jim_op1_radio_power(int on)
{
    if (on == r.on) {
        return;
    }
    r.on = on;
    if (on) {
        if (r.state == OFF || r.state == FAILED) {
            r.state = POWERING;
            r.waiting = 0;
            if (!r.want_tune && !r.want_seek) { /* the last frequency again, or TE-BOOT's test's at the first start */
                r.want_tune = 1;
                r.want_freq = r.freq ? r.freq : FREQ_START;
            }
        }
        return;
    }
    if (r.state != OFF && r.state != FAILED) {
        (void)jim_op1_twi_command(RADIO, power_down, sizeof power_down); /* AN332: from any powered state */
        say("powered down");
    }
    r.state = OFF;
    r.moving = 0;
}

int jim_op1_radio_tune(uint16_t freq)
{
    if (freq < FREQ_LOW || freq > FREQ_HIGH) {
        return -1;
    }
    r.want_tune = 1;
    r.want_freq = freq;
    r.want_seek = 0;
    return 0;
}

int jim_op1_radio_seek(int up)
{
    r.want_seek = up ? 1 : -1;
    return 0;
}

int jim_op1_radio_deemphasis(unsigned us)
{
    if (us != 50u && us != 75u) {
        return -1;
    }
    r.deemphasis_50 = us == 50u;
    r.want_deemphasis = 1; /* powered down, the next power-up's properties send it, and this is dropped there */
    return 0;
}

int jim_op1_radio_status(uint16_t *freq, uint8_t *rssi, uint8_t *snr, uint8_t *busy)
{
    if (r.state == FAILED) {
        return -1;
    }
    *freq = r.freq ? r.freq : r.want_freq;
    *rssi = r.state == READY || r.state == MOVING ? r.rssi : 0;
    *snr = r.state == READY || r.state == MOVING ? r.snr : 0;
    *busy = (uint8_t)(r.state != READY || r.moving || r.want_tune || r.want_seek);
    return 0;
}

void jim_op1_radio_poll(uint32_t now_ms)
{
    uint8_t s[9];
    switch (r.state) {
    case POWERING:
        if (!r.waiting) {
            say("power up: FM receive, the crystal, analog out");
            send(power_up, sizeof power_up, now_ms);
        } else if (cts(now_ms) > 0) {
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
        if (!ask(get_rev, sizeof get_rev, s, 9)) {
            fail("no revision (I2C)");
            break;
        }
        r.firmware[0] = s[2];
        r.firmware[1] = s[3];
        r.prop = 0;
        r.state = PROPS;
        break;
    case PROPS: /* 0xFF00 first, for firmware 6.0 only (TE-BOOT's), then its properties */
        if (!r.waiting) {
            if (r.prop == 0 && !(r.firmware[0] == '6' && r.firmware[1] == '0')) {
                r.prop = 1;
            }
            if (r.prop - 1u == DEEMPHASIS_AT) {
                r.want_deemphasis = 0; /* sent now, whichever was asked last */
            }
            send(r.prop == 0 ? debug_off : r.prop - 1u == DEEMPHASIS_AT ? deemphasis() : properties[r.prop - 1], 6,
                 now_ms);
        } else if (cts(now_ms) > 0) {
            r.waiting = 0;
            if (++r.prop > sizeof properties / sizeof properties[0]) {
                r.state = READY;
            }
        }
        break;
    case READY:
        if (r.want_deemphasis) { /* issue #66: between tunes, and before the next (AN332 p39: CTS when taken) */
            r.want_deemphasis = 0;
            if (send(deemphasis(), 6, now_ms)) {
                r.state = SETTING;
            }
        } else if (r.want_tune || r.want_seek) {
            int ok;
            if (r.want_tune) { /* a tune first; a seek asked after it waits for it to end, and goes from there */
                const uint8_t tune[] = { 0x20, 0x00, (uint8_t)(r.want_freq >> 8), (uint8_t)r.want_freq, 0x00 };
                ok = send(tune, sizeof tune, now_ms); /* FM_TUNE_FREQ: its frequency within the listed range */
                r.want_tune = 0;
            } else {
                ok = send(r.want_seek > 0 ? seek_up : seek_down, 2, now_ms);
                r.want_seek = 0;
            }
            if (ok) {
                r.moving = 1;
                r.state = MOVING;
            }
        } else if ((int32_t)(now_ms - r.signal_at) >= 0) { /* the signal now, while tuned */
            r.signal_at = now_ms + SIGNAL_MS;
            if (ask(rsq_status, sizeof rsq_status, s, 8)) {
                r.rssi = s[4];
                r.snr = s[5];
            }
        }
        break;
    case SETTING:
        if (cts(now_ms) > 0) {
            r.waiting = 0;
            r.state = READY;
        }
        break;
    case MOVING:
        if (r.waiting == 1) {
            if (cts(now_ms) > 0) {
                r.waiting = 2;
                r.since = now_ms;
            }
            break;
        }
        {
            uint8_t status = 0;
            if (jim_op1_twi_command(RADIO, int_status, 1) != JIM_TWI_OK ||
                jim_op1_twi_status_read(RADIO, &status, 1) != JIM_TWI_OK) {
                fail("no interrupt status (I2C)");
                break;
            }
            if (!(status & STCINT)) {
                if (now_ms - r.since >= STC_MS) {
                    fail("a tune or seek didn't complete (no STC)");
                }
                break;
            }
        }
        if (!ask(tune_status, sizeof tune_status, s, 8)) {
            fail("no tune status (I2C)");
            break;
        }
        r.freq = (uint16_t)(s[2] << 8 | s[3]);
        r.rssi = s[4];
        r.snr = s[5];
        r.moving = 0;
        r.waiting = 0;
        r.signal_at = now_ms + SIGNAL_MS;
        r.state = READY;
        say_tuned((s[1] & 0x80u) ? "at the band's end: " : "tuned: ");
        break;
    default:
        break;
    }
}
