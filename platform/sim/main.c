/*
 * jimos-sim: JimOS on this computer, headless, with a virtual clock
 * (issue #29). The same core as the device, behind
 * jim/hal.h. A session is a script of commands, from a file or stdin, one per
 * line; it runs in milliseconds and gives the same pixels every time.
 *
 * usage: jimos-sim [--script FILE] [--json] [--size WxH] [--safe X0,Y0,X1,Y1] [--wav PATH] [--stream PATH] [--store DIR]
 *        [--input WAV]
 *        [--update-goldens] [--modules DIR] [--seed NAME|none]   (--store: keep the store in DIR; without it each
 *        session starts with an empty one; --modules: a folder watched for host module libraries (.so) and host module
 *        files (.jmod), each loaded into RAM
 *        when it comes or changes: `jimos module push --target sim` puts them there; --seed: the set of modules the
 *        simulator starts with, as an image carries one (ADR 0018): the bundled set by default (seed.bin beside
 *        jimos-sim; also "bundled"), seed-NAME.bin ("tests": the test modules, tests/modules), a payload's path
 *        (FILE.bin with a '/' in it, as tools/mkseed.py builds one), or none: the OS with no modules)
 *
 * No module is linked into the simulator, as none is into the unit's image (ADR 0018): every module is a file in the
 * store's modules folder (modules/<id>.jmod, the simulator's kind: a host library inside, jim/modfile.h), seeded
 * from the build's bundled set at start, then read as the unit reads it.
 *        (no --script: commands from stdin, so a person or an agent can type them)
 *
 * Commands ('#' starts a comment):
 *   press KEY [MS]           down, MS ms (default 50), up: keys by op1emu's names, as jim/input.h (synth, t1, s3, f3#, enc1...)
 *   down KEY / up KEY
 *   turn ENCODER N           enc1 (blue) to enc4 (orange); N detents, negative anticlockwise
 *   wait DURATION            100ms, 2s; the clock runs at 30 frames a second
 *   screenshot PATH [bezel]  the screen as a PNG (relative to the working directory); with "bezel", what the
 *                            bezel hides (outside the safe area) is dimmed, as the user would not see it
 *   ui                       what is on screen, as one JSON line on stdout
 *   expect ui NAME == TEXT   a widget's value (also !=); "expect ui NAME" / "expect no ui NAME": present or not
 *   expect screen PATH       the screen equals a golden PNG (relative to the script); with --update-goldens
 *                            (or JIMOS_UPDATE_GOLDENS=1) the golden is written instead. On a mismatch the screen
 *                            goes to PATH with .actual.png, and the differing pixels are counted.
 *   expect log TEXT          some log line so far contains TEXT ("expect no log TEXT": none does)
 *   expect leds N|meter      the LED strip: N of five lit for the battery (E483), or not the battery's now
 *   expect visible           every widget on screen lies inside the safe area (none under the bezel)
 *   expect audio active      the sound's peak over the last 100 ms is above -60 dBFS ("silent": below it)
 *   expect audio peak > N    that peak, of 32767, is above N (or "< N": below it) (E314)
 *   expect audio pitch HZ    one note sounds, within 1.5 % of HZ: the left and right sum's upward zero crossings
 *                            over the last 100 ms, first to last (E314)
 *   crash LINE | LINE ...    as if the platform found that the last run crashed (E69): the crash page
 *   switch on|off            the power switch with the cable in (E74): standby, and back (the unit restarts instead)
 *   gauge MAH CAPACITY MA    what the battery's gauge counts: the charge, the capacity, the current (negative: out of
 *                            it), for the power service (E483); "gauge none": no gauge, as at start
 *   battery PERCENT [charging|low]  as if the platform read the battery so (E70, E83); "battery none": no battery
 *   usb power|computer|off      the USB cable from now (E277): carrying power (a charger), a computer talking on it,
 *                               or no power on it; "usb none": the platform can't tell (as at start: the core then
 *                               goes by the battery's charging)
 *   clock YYYY-MM-DD HH:MM:SS   the real-time clock set so, running from now (E245; until then it counts from
 *                               2010-01-01 00:00:00, never set); "clock none": no clock here
 *   clock set YYYY-MM-DD HH:MM:SS   the clock set through the core, as `jimos clock set` asks the unit (E278: checked,
 *                               carried out by the main loop); "clock show": the clock, printed
 *                               ("clock 2026-12-09 17:30:00 set")
 *   volume N                    the volume knob at N, 0-1000, from now (E247); "volume none": no knob here
 *   tilt X Y Z                  the accelerometer reads X, Y, Z milli-g from now (M7); "tilt none": no accelerometer
 *   jack [in] [out]             the jacks holding a cable from now (E198): "jack" alone none; "jack none": can't tell
 *   radio                       logs the pretend FM receiver's status (E212: stations at 88.1, 90.3, 93.7, 97.7, 101.6
 *                               and 106.8 MHz; a seek takes 300 ms)
 *   midi S [D1 [D2]]            a MIDI message from outside, hexadecimal bytes ("midi 90 3c 64": middle C on; M7;
 *                               "midi b0 01 40": a controller, "midi c0 05", "midi f8": the clock; E313);
 *                               "midi out" prints what the keyboard and the modules sent since the last "midi out"
 *   switch off|on            the power switch (E74)
 *   draw-cost US             each present claims to take US microseconds, as on a loaded unit (E89: frame pacing)
 *   cpu PERMILLE|none        the audio's load reads PERMILLE (of its time) from now, as if measured: the bottom bar's
 *                            meter, the guard's refusals (jim_os_cpu_pretend); "none": not measured, as at start
 *   instrument synth|drum NAME|ID [SAMPLE]  a channel's source at run time (jim_os_set_source): one of the
 *                            instruments installed for it, by its name or its id, with a sample if given (its path
 *                            in the store: samples/x.wav)
 *   input wav FILE           the platform's input from now on: FILE (relative to the script), then silence
 *   store put FILE PATH      a file (relative to the script; build:FILE beside jimos-sim) into the store at PATH (the
 *                            rest of the line; ADR 0009)
 *   expect store PATH        a file is in the store at PATH ("expect no store PATH": none)
 *   expect store PATH holds TEXT  its bytes hold TEXT (the rest of the line; "expect no store PATH holds TEXT": they
 *                            don't); expect store PATH riff: a whole RIFF file, its size and its chunks' adding up (E362)
 *   expect midi out S D1 D2  the next MIDI message sent for outside: the keyboard's notes, then what modules asked
 *                            the midi service to send (hexadecimal; M7, E313); "expect no midi out": none waits
 *   splash                   the start screen up from now, as the unit starts (the logo animating in,
 *                            until the setup is back: put live/setup in the store first to see a restore)
 *   module load NAME|PATH    a module as a host library, into RAM (ADR 0018: the developer's push), added while the OS
 *                            runs, replacing the module of its id where it is: NAME is a library built beside the
 *                            simulator (modules/NAME.so), PATH any other, or a host module file (a .jmod: its header's
 *                            capabilities with it, ADR 0020; `jimos module push --target sim` writes one;
 *                            build:PATH: one the build made beside the simulator, build:jmod/ID.jmod; self: in a
 *                            module's own session, that module's file again: it starts as after a power-off)
 *   module unload ID         the module loaded with that id gone (its file's version back, if the folder has one)
 *   boot seed NAME|none      first in a session only (before any other command): as --seed, and instead of it
 *   seed NAME|none           the seed rules again with another bundled set (build/host/platform/sim/seed-NAME.bin),
 *                            as the first start of a new version would: the modules folder then read again
 *   store rm PATH            a file gone from the store (as the owner removes one in disk mode)
 *   store slow MS            the storage takes a read or a write only every MS ms (E303); store fail: none;
 *                            store well: as it was
 *   module probe|unnamed|ID  the synth slot's module (M4.2: probe exercises the controls; unnamed names no parameter
 *                            for its second encoder: unused, ADR 0020 section 4; ID: an installed synth's id), the
 *                            shell restarted
 *
 * Sound (E48): what the installed modules play, rendered on the virtual clock (44.1 frames a ms); --wav writes the
 * whole session as a 16-bit stereo WAV.
 *
 * --stream PATH (issue #107): the session as the stage's stream (platform/host/stage/stream.h): the screen each time
 * it changes, every key and encoder, and the sound, each at its time on the clock. `jimos sim --record` gives it to
 * jimos-stage, which draws it in the unit (the website's drawing) as a video.
 *
 * The safe area (jim/ui.h) is the Samsung panel's by default: 320 x 160 minus the right 3 columns and the bottom
 * 13 rows, which its bezel covers (measured with the safe-area finder, E42). --safe sets another; --size alone makes it the whole screen.
 *
 * Log lines go to stderr: "[   0.000] info  os: ..." or, with --json, one JSON object per line.
 * Exit status: 0 all expectations held; 1 an expectation failed (every failure is reported); 2 a bad command.
 */
#define _GNU_SOURCE /* glibc, under -std=c17: mkstemp, mkdtemp, RTLD_NOLOAD (macOS shows them anyway) */
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <setjmp.h>
#include <signal.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "jim/date.h"
#include "jim/hal.h"
#include "jim/os.h"
#include "jim/ui.h"
#include "png.h"
#include "probe.h"
#include "store_host.h"
#include "stream.h"

#define FRAME_MS 33u
#define MAX_W 400
#define MAX_H 200
#define LOG_KEEP 4096

static int screen_w = 320, screen_h = 160;
static jim_rect safe = { 0, 0, 317, 147 }; /* the Samsung panel's, measured (E42) */
static jim_canvas shown; /* what jim_hal_present last showed */
static jim_rgb565 shown_pixels[MAX_W * MAX_H];
static uint32_t now_ms;
uint32_t jim_sim_now_ms(void)
{
    return now_ms;
}
static uint64_t audio_frames; /* rendered since start */
static FILE *wav;
static uint32_t wav_frames;
static FILE *stream; /* --stream: the stage's stream (issue #107, platform/host/stage/stream.h) */

/* --listen: the watches attached (`jimos watch --target sim`), each given the stream and read for commands. A watch
 * slow to read loses whole packets past WATCH_BEHIND bytes waiting, never the simulator's time. */
#define WATCHES 8
#define WATCH_BEHIND (8u << 20)
typedef struct {
    int fd; /* -1: none */
    uint8_t *out;
    size_t out_len;
    uint32_t dropped;
} watch_client;
static watch_client watches[WATCHES];
static int streaming; /* a file or a watch takes the stream */

static void watch_queue(watch_client *w, const uint8_t *bytes, size_t n)
{
    if (w->out_len + n > WATCH_BEHIND) {
        w->dropped++;
        return;
    }
    uint8_t *more = realloc(w->out, w->out_len + n);
    if (!more) {
        w->dropped++;
        return;
    }
    w->out = more;
    memcpy(w->out + w->out_len, bytes, n);
    w->out_len += n;
}

static void watch_packet(watch_client *w, const char *tag, const void *payload, uint32_t size)
{
    uint8_t h[STAGE_PACKET_HEADER];
    memcpy(h, tag, 4);
    for (int i = 0; i < 4; i++) {
        h[4 + i] = (uint8_t)(now_ms >> (8 * i));
        h[8 + i] = (uint8_t)(size >> (8 * i));
    }
    if (w->out_len + sizeof h + size > WATCH_BEHIND) {
        w->dropped++;
        return;
    }
    watch_queue(w, h, sizeof h);
    watch_queue(w, payload, size);
}

static void stream_packet(const char *tag, const void *payload, uint32_t size)
{
    if (stream && stage_stream_write(stream, tag, now_ms, payload, size) != 0) {
        fprintf(stderr, "jimos-sim: --stream: can't write: %s\n", strerror(errno));
        fclose(stream);
        stream = NULL;
    }
    for (int i = 0; i < WATCHES; i++) {
        if (watches[i].fd >= 0) {
            watch_packet(&watches[i], tag, payload, size);
        }
    }
}
#define PEAK_WINDOW 4410u
static int32_t recent[PEAK_WINDOW]; /* |sample| peaks of the last 100 ms, a ring */
static int32_t recent_sum[PEAK_WINDOW]; /* and left + right, as they were (expect audio pitch) */
static uint32_t recent_at;
static uint64_t engine_state[4096 / 8];
static int json;
static char *log_lines[LOG_KEEP];
static int log_count;

static const char *level_name(jim_log_level level)
{
    switch (level) {
    case JIM_LOG_DEBUG: return "debug";
    case JIM_LOG_INFO: return "info";
    case JIM_LOG_WARN: return "warn";
    default: return "error";
    }
}

static void json_string(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') {
            fprintf(f, "\\%c", *s);
        } else if ((unsigned char)*s < 0x20) {
            fprintf(f, "\\u%04x", *s);
        } else {
            fputc(*s, f);
        }
    }
    fputc('"', f);
}

/* The hardware layer, as the simulator implements it. */

static uint32_t draw_cost_us; /* "draw-cost US" (E89): what a present claims to have taken, as on a slow unit */

/* As the unit (hal_op1.c, E164): the scene drawn once into a list of its calls, the list played into strips of 20
 * rows, so a golden is the frame the unit shows. A list that overflows: the scene drawn into each strip. */
static uint16_t frame_words[32768]; /* as the unit (E170) */
static jim_list frame_list;
static jim_list_bands frame_bands; /* E389: as the unit, a strip's calls from the list's index */

static void present(int x0, int y0, int x1, int y1)
{
    jim_canvas rec = jim_list_canvas(&frame_list, frame_words, sizeof frame_words / sizeof frame_words[0], x1 - x0, y1 - y0);
    rec.x0 = x0;
    rec.y0 = y0;
    frame_list.clip = (jim_rect){ x0, y0, x1, y1 };
    jim_os_draw(&rec);
    jim_list_bands_make(&frame_list, &frame_bands, 20, JIM_LIST_BANDS < 8 ? JIM_LIST_BANDS : 8);
    for (int y = y0; y < y1; y += 20) {
        const jim_canvas c = { shown_pixels + y * screen_w + x0, x1 - x0, y1 - y < 20 ? y1 - y : 20, screen_w, x0, y, 0 };
        if (frame_list.overflow) {
            jim_os_draw(&c);
        } else {
            jim_list_play_band(&frame_list, &frame_bands, y / 20, &c);
        }
    }
}

static uint8_t screen_sent[4 + MAX_W * MAX_H * 2]; /* the last screen streamed: a new watch is given it first */
static uint32_t screen_sent_size;

uint32_t jim_hal_present(void)
{
    present(0, 0, screen_w, screen_h);
    shown = (jim_canvas){ shown_pixels, screen_w, screen_h, screen_w, 0, 0, 0 };
    if (streaming) { /* the screen as the unit streams it (E188): column by column, only when it changed */
        static uint8_t next[sizeof screen_sent];
        const uint32_t size = 4u + (uint32_t)(screen_w * screen_h * 2);
        next[0] = (uint8_t)screen_w;
        next[1] = (uint8_t)(screen_w >> 8);
        next[2] = (uint8_t)screen_h;
        next[3] = (uint8_t)(screen_h >> 8);
        uint8_t *o = next + 4;
        for (int x = 0; x < screen_w; x++) {
            for (int y = 0; y < screen_h; y++) {
                const jim_rgb565 v = shown_pixels[y * screen_w + x];
                *o++ = (uint8_t)v;
                *o++ = (uint8_t)(v >> 8);
            }
        }
        if (!screen_sent_size || memcmp(screen_sent, next, size)) {
            memcpy(screen_sent, next, size);
            screen_sent_size = size;
            stream_packet("JSCR", next, size);
        }
    }
    return draw_cost_us;
}

uint32_t jim_hal_refreshes(uint32_t *period_us)
{
    *period_us = 0; /* no refresh to lock to (E179): the core's own frame clock */
    return 0;
}

static int battery_percent = -1, battery_charging = -1; /* no battery here, until a "battery" command (E70) */
static int battery_low; /* "battery PERCENT low" (E83) */

int jim_hal_battery_low(void)
{
    return battery_low;
}

static jim_hal_battery battery_gauge; /* E483: "gauge": its capacity 0: none */

int jim_hal_battery_charge(jim_hal_battery *out)
{
    *out = battery_gauge;
    return battery_gauge.capacity_mah ? 0 : -1;
}

int jim_hal_battery_percent(void)
{
    return battery_percent;
}

static int usb_cable = -1; /* E277: can't tell (the core goes by the charging) until a "usb" command */

int jim_hal_usb_power(void)
{
    return usb_cable;
}

/* E245: a pretend real-time clock: never set, counting from 2010-01-01 00:00:00 at the session's start, until a "clock"
 * command sets it ("clock none": no clock here). It runs on the virtual clock, so sessions stay deterministic. */
static struct {
    int none, set;
    uint32_t days;    /* since 2010-01-01, at `at_ms` */
    uint32_t seconds; /* of the day, at `at_ms` */
    uint32_t at_ms;
} sim_clock;

int jim_hal_clock(jim_hal_datetime *out)
{
    if (sim_clock.none) {
        return -1;
    }
    const uint32_t s = sim_clock.seconds + (now_ms - sim_clock.at_ms) / 1000u;
    jim_date_from_days(sim_clock.days + s / 86400u, &out->year, &out->month, &out->day);
    out->hour = (uint8_t)(s % 86400u / 3600u);
    out->minute = (uint8_t)(s % 3600u / 60u);
    out->second = (uint8_t)(s % 60u);
    out->set = (uint8_t)(sim_clock.set && out->year >= JIM_DATE_YEAR_MIN); /* E278: as the unit tells: by the year */
    return 0;
}

/* E278: the pretend clock set, at once (the unit's takes up to two seconds: its clock's own tick). `set` as the unit
 * has it: true by the date's year. */
int jim_hal_clock_set(const jim_hal_datetime *to)
{
    if (!to) {
        return JIM_CLOCK_SET_ACCEPTED; /* nothing lands later here */
    }
    const int32_t days = to->year >= JIM_DATE_YEAR_MIN ? jim_date_days(to->year, to->month, to->day) : -1;
    if (sim_clock.none || days < 0 || to->hour > 23 || to->minute > 59 || to->second > 59) {
        return JIM_CLOCK_SET_FAILED;
    }
    sim_clock.set = 1;
    sim_clock.days = (uint32_t)days;
    sim_clock.seconds = (uint32_t)to->hour * 3600u + (uint32_t)to->minute * 60u + to->second;
    sim_clock.at_ms = now_ms;
    return JIM_CLOCK_SET_ACCEPTED;
}

static int volume_knob = -1; /* E247: no volume knob here until a "volume" command */

int jim_hal_volume(void)
{
    return volume_knob;
}

static int jacks = -1; /* E198: the platform can't tell until a "jack" command */

int jim_hal_jacks(void)
{
    return jacks;
}

int jim_hal_speaker(int on)
{
    (void)on; /* no speaker here: the OS's log line says what it asked (ADR 0017) */
    return 0;
}

static int16_t tilt[3];
static int tilted; /* no accelerometer here until a "tilt" command (M7) */

int jim_hal_motion(int16_t mg[3])
{
    for (unsigned axis = 0; axis < 3; axis++) {
        mg[axis] = tilt[axis];
    }
    return tilted ? 0 : -1;
}

/* The slot graph (ADR 0008): no cycle counter here (sessions stay deterministic; the CPU meters read 0), and memory
 * cleared the ordinary way. */
uint32_t jim_hal_cycles(void)
{
    return 0;
}

uint32_t jim_hal_cycles_hz(void)
{
    return 0;
}

void jim_hal_clear(void *p, uint32_t bytes)
{
    memset(p, 0, bytes);
}

int jim_hal_sound_in_select(jim_sound_in source)
{
    /* the input is the script's (input wav), whichever is chosen: the mic, the line in, a computer's sound over USB
     * (E186), the radio (E212); nothing to switch here */
    (void)source;
    return 0;
}

/* E212: a pretend FM band: these stations (10 kHz), a strong signal on one, a weak one between. A tune lands at once;
 * a seek is busy for 300 ms, then on the next station that way (round the band's ends). */
static const uint16_t stations[] = { 8810, 9030, 9370, 9770, 10160, 10680 };
#define STATIONS (sizeof stations / sizeof stations[0])
static struct {
    uint16_t freq;
    uint16_t seek_to;  /* where a seek lands; 0: none under way */
    uint32_t seek_end; /* ms */
} radio = { 8750u, 0u, 0u };

int jim_hal_radio_tune(uint16_t freq)
{
    if (freq < JIM_RADIO_FREQ_MIN || freq > JIM_RADIO_FREQ_MAX) {
        return -1;
    }
    radio.freq = freq;
    radio.seek_to = 0;
    return 0;
}

int jim_hal_radio_seek(int up)
{
    uint16_t to = up ? stations[0] : stations[STATIONS - 1u];
    for (unsigned i = 0; i < STATIONS; i++) {
        const uint16_t f = up ? stations[i] : stations[STATIONS - 1u - i];
        if (up ? f > radio.freq : f < radio.freq) {
            to = f;
            break;
        }
    }
    radio.seek_to = to;
    radio.seek_end = now_ms + 300u;
    return 0;
}

/* Issue #66: the pretend receiver takes either de-emphasis, and says so (the sound here is the script's: unchanged). */
int jim_hal_radio_deemphasis(unsigned us)
{
    if (us != 50u && us != 75u) {
        return -1;
    }
    jim_hal_log(JIM_LOG_INFO, "sim", us == 50u ? "radio: de-emphasis 50 us" : "radio: de-emphasis 75 us");
    return 0;
}

int jim_hal_radio_status(uint16_t *freq, uint8_t *rssi, uint8_t *snr, uint8_t *busy)
{
    if (radio.seek_to && (int32_t)(now_ms - radio.seek_end) >= 0) {
        radio.freq = radio.seek_to;
        radio.seek_to = 0;
    }
    int on = 0;
    for (unsigned i = 0; i < STATIONS; i++) {
        on |= stations[i] == radio.freq;
    }
    *freq = radio.freq;
    *busy = radio.seek_to != 0;
    *rssi = *busy ? 0 : on ? 45 : 8;
    *snr = *busy ? 0 : on ? 24 : 2;
    return 0;
}

static int usb_out; /* "settings: usb out" (E187): logged, nothing streams here */

int jim_hal_usb_out(jim_usb_out what)
{
    usb_out = (int)what;
    return 0;
}

int jim_hal_battery_charging(void)
{
    return battery_charging;
}

void jim_hal_log(jim_log_level level, const char *module, const char *text)
{
    if (json) {
        fprintf(stderr, "{\"t\":%u,\"level\":\"%s\",\"module\":", now_ms, level_name(level));
        json_string(stderr, module);
        fputs(",\"text\":", stderr);
        json_string(stderr, text);
        fputs("}\n", stderr);
    } else {
        fprintf(stderr, "[%4u.%03u] %-5s %s: %s\n", now_ms / 1000, now_ms % 1000, level_name(level), module, text);
    }
    if (log_count < LOG_KEEP) {
        size_t n = strlen(module) + strlen(text) + 3;
        log_lines[log_count] = malloc(n);
        snprintf(log_lines[log_count++], n, "%s: %s", module, text);
    }
}

/* The session. */

static const char *script_name = "<stdin>";
static char script_dir[1024] = "";
static int line_number, failures, update_goldens;

static void fail(const char *fmt, const char *a, const char *b)
{
    fprintf(stdout, "%s:%d: ", script_name, line_number);
    fprintf(stdout, fmt, a, b);
    fputc('\n', stdout);
    fflush(stdout);
    failures++;
}

static jmp_buf *live_recover; /* --realtime: a bad command from a watch or a person is said and skipped */

static void bad_command(const char *fmt, const char *a)
{
    fprintf(stdout, "%s:%d: ", script_name, line_number);
    fprintf(stdout, fmt, a);
    fputc('\n', stdout);
    fflush(stdout);
    if (live_recover) {
        longjmp(*live_recover, 1);
    }
    exit(2);
}

static void wav_header(FILE *f, uint32_t frames)
{
    const uint32_t data = frames * 4u;
    const uint8_t h[44] = { 'R', 'I', 'F', 'F', (uint8_t)(data + 36), (uint8_t)((data + 36) >> 8),
                            (uint8_t)((data + 36) >> 16), (uint8_t)((data + 36) >> 24), 'W', 'A', 'V', 'E', 'f', 'm',
                            't', ' ', 16, 0, 0, 0, 1, 0, 2, 0, 0x44, 0xAC, 0, 0, 0x10, 0xB1, 2, 0, 4, 0, 16, 0, 'd',
                            'a', 't', 'a', (uint8_t)data, (uint8_t)(data >> 8), (uint8_t)(data >> 16),
                            (uint8_t)(data >> 24) };
    fseek(f, 0, SEEK_SET);
    fwrite(h, 1, sizeof h, f);
    fseek(f, 0, SEEK_END);
}

/* --input WAV: the platform's input (mic or line) for the whole session, from its first frame (16-bit
 * PCM, mono or stereo, 44.1 kHz); silence after its end. */
static int16_t *input_frames; /* interleaved stereo */
static int32_t input_half_db; /* M7: the input gain (jim_hal_input_gain), applied digitally here */

int jim_hal_input_gain(int32_t half_db)
{
    input_half_db = half_db < -48 ? -48 : half_db > 80 ? 80 : half_db;
    return input_half_db;
}

/* A 16-bit input sample as Q31, at the input gain, clipped (the host's own: floats are fine here). */
static q31 input_scaled(int16_t v)
{
    const double x = (double)v * 65536.0 * pow(10.0, input_half_db / 40.0);
    return x > 2147483647.0 ? 2147483647 : x < -2147483648.0 ? (q31)-2147483647 - 1 : (q31)x;
}
static uint32_t input_count;
static uint64_t input_start; /* the frame it starts at (input wav: when the command came) */

static int load_input(const char *path)
{
    FILE *f = fopen(path, "rb");
    uint8_t h[12];
    if (!f || fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) {
        if (f) {
            fclose(f);
        }
        return -1;
    }
    unsigned channels = 0, bits = 0, rate = 0;
    uint8_t c[8];
    while (fread(c, 1, 8, f) == 8) {
        const uint32_t size = (uint32_t)c[4] | (uint32_t)c[5] << 8 | (uint32_t)c[6] << 16 | (uint32_t)c[7] << 24;
        if (!memcmp(c, "fmt ", 4)) {
            uint8_t fmt[16];
            if (size < 16 || fread(fmt, 1, 16, f) != 16) {
                break;
            }
            channels = fmt[2] | fmt[3] << 8;
            rate = (unsigned)fmt[4] | (unsigned)fmt[5] << 8 | (unsigned)fmt[6] << 16;
            bits = fmt[14] | fmt[15] << 8;
            fseek(f, (long)(size - 16 + (size & 1)), SEEK_CUR);
        } else if (!memcmp(c, "data", 4)) {
            if ((channels != 1 && channels != 2) || bits != 16 || rate != 44100) {
                break;
            }
            const uint32_t frames = size / (2u * channels);
            int16_t *raw = malloc(size ? size : 2);
            input_frames = malloc((size_t)frames * 4u + 4u);
            if (!raw || !input_frames || fread(raw, 1, size, f) != size) {
                break;
            }
            for (uint32_t i = 0; i < frames; i++) {
                input_frames[2 * i] = raw[i * channels];
                input_frames[2 * i + 1] = raw[i * channels + channels - 1u];
            }
            free(raw);
            input_count = frames;
            fclose(f);
            return 0;
        } else {
            fseek(f, (long)(size + (size & 1)), SEEK_CUR);
        }
    }
    fclose(f);
    return -1;
}

/* Renders the sound up to now_ms: frames due = now * 44.1, exactly. */
static void render_audio(void)
{
    const uint64_t due = (uint64_t)now_ms * 441u / 10u;
    static q31 left[JIM_OS_AUDIO_MAX], right[JIM_OS_AUDIO_MAX];
    while (audio_frames < due) {
        const uint32_t n = due - audio_frames < JIM_OS_AUDIO_MAX ? (uint32_t)(due - audio_frames) : JIM_OS_AUDIO_MAX;
        if (input_frames) { /* --input */
            static q31 in_left[JIM_OS_AUDIO_MAX], in_right[JIM_OS_AUDIO_MAX];
            for (uint32_t i = 0; i < n; i++) {
                const uint64_t at = audio_frames + i - input_start;
                in_left[i] = at < input_count ? input_scaled(input_frames[2 * at]) : 0;
                in_right[i] = at < input_count ? input_scaled(input_frames[2 * at + 1]) : 0;
            }
            jim_os_audio_in(in_left, in_right, n);
        }
        jim_os_audio(left, right, n);
        for (uint32_t i = 0; i < n; i++) {
            const int32_t l = left[i] >> 16, r = right[i] >> 16;
            const int32_t peak = (l < 0 ? -l : l) > (r < 0 ? -r : r) ? (l < 0 ? -l : l) : (r < 0 ? -r : r);
            recent_sum[recent_at % PEAK_WINDOW] = l + r;
            recent[recent_at++ % PEAK_WINDOW] = peak;
            if (wav) {
                const uint8_t s[4] = { (uint8_t)l, (uint8_t)(l >> 8), (uint8_t)r, (uint8_t)(r >> 8) };
                fwrite(s, 1, 4, wav);
                wav_frames++;
            }
        }
        if (streaming) {
            static uint8_t pcm[JIM_OS_AUDIO_MAX * 4];
            for (uint32_t i = 0; i < n; i++) {
                const int32_t l = left[i] >> 16, r = right[i] >> 16;
                pcm[4 * i] = (uint8_t)l;
                pcm[4 * i + 1] = (uint8_t)(l >> 8);
                pcm[4 * i + 2] = (uint8_t)r;
                pcm[4 * i + 3] = (uint8_t)(r >> 8);
            }
            stream_packet("JAUD", pcm, n * 4);
        }
        audio_frames += n;
    }
}

/* ---- module files on the host (ADR 0018): a module as a shared library, loaded with dlopen ---- */

static char exe_dir[1024];      /* where jimos-sim is: its modules/ holds the libraries the build makes */
static const char *modules_dir; /* --modules: watched */
static struct {
    char name[256];
    long long mtime, bytes;
} watched[32];
static int watched_count;

static void release_library(void *handle)
{
    dlclose(handle);
}

/* A host module file (a .jmod, JIM_MODFILE_MACHINE_HOST: tools/mkjmod.py host) at `path`, loaded as the unit loads a
 * pushed one (jim_os_module_load): its header's capabilities (ADR 0020) and whether it is privileged with it. */

static int load_module_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    long n = -1;
    if (f && fseek(f, 0, SEEK_END) == 0) {
        n = ftell(f);
        fseek(f, 0, SEEK_SET);
    }
    void *data = n > 0 ? malloc((size_t)n) : NULL; /* kept: the core may hold on to it while the module runs */
    const int ok = data && fread(data, 1, (size_t)n, f) == (size_t)n;
    if (f) {
        fclose(f);
    }
    char why[96] = "";
    if (!ok || jim_os_module_load(data, (uint32_t)n, "sim", why, sizeof why) != 0) {
        char line[256];
        snprintf(line, sizeof line, "module load: %s", ok ? why : "can't read the module file");
        jim_hal_log(JIM_LOG_WARN, "sim", line);
        free(data);
        return -1;
    }
    return 0;
}

/* The library at `path`: a copy opened (dlopen keeps a path's first library while it is open: a new version at the
 * same path would be the old one), its jim_module_entry() added. A .jmod: load_module_file. */
static int load_library(const char *path)
{
    const size_t length = strlen(path);
    if (length > 5 && !strcmp(path + length - 5, ".jmod")) {
        return load_module_file(path);
    }
    char copy[] = "/tmp/jimos-module-XXXXXX";
    const int out = mkstemp(copy);
    FILE *from = fopen(path, "rb");
    if (out < 0 || !from) {
        jim_hal_log(JIM_LOG_WARN, "sim", "module load: can't read the library");
        if (from) {
            fclose(from);
        }
        if (out >= 0) {
            close(out);
            unlink(copy);
        }
        return -1;
    }
    static char buf[65536];
    size_t n;
    int bad = 0;
    while ((n = fread(buf, 1, sizeof buf, from)) > 0) {
        bad |= write(out, buf, n) != (ssize_t)n;
    }
    fclose(from);
    close(out);
    void *handle = bad ? NULL : dlopen(copy, RTLD_NOW | RTLD_LOCAL);
    unlink(copy); /* mapped: the file isn't needed */
    if (!handle) {
        char line[512];
        snprintf(line, sizeof line, "module load: %s", bad ? "can't copy the library" : dlerror());
        jim_hal_log(JIM_LOG_WARN, "sim", line);
        return -1;
    }
    const jim_module *(*entry)(void) = NULL;
    *(void **)&entry = dlsym(handle, "jim_module_entry");
    const jim_module *m = entry ? entry() : NULL;
    char why[96];
    if (!m) {
        jim_hal_log(JIM_LOG_WARN, "sim", "module load: the library has no jim_module_entry");
        dlclose(handle);
        return -1;
    }
    if (jim_os_module_add(m, "sim", handle, release_library, why, sizeof why) != 0) {
        dlclose(handle);
        return -1;
    }
    return 0;
}

/* ADR 0018: a module file's host library (JIM_MODFILE_MACHINE_HOST), from its bytes, opened (jim_os_module_host). It
 * is kept by its contents in the temporary folder (jimos-module-HASH.so), written once: macOS checks a library new to
 * it for about 80 ms, and every session opens the whole bundled set. */
static const jim_module *open_library(const void *bytes, uint32_t n, void **handle, void (**release)(void *handle))
{
    uint64_t hash = 14695981039346656037u; /* FNV-1a */
    for (uint32_t i = 0; i < n; i++) {
        hash = (hash ^ ((const uint8_t *)bytes)[i]) * 1099511628211u;
    }
    const char *tmp = getenv("TMPDIR");
    char path[1200], copy[1300];
    snprintf(path, sizeof path, "%s/jimos-module-%016llx-%u.so", tmp && tmp[0] ? tmp : "/tmp",
             (unsigned long long)hash, n);
    struct stat st;
    int bad = 0;
    if (stat(path, &st) != 0 || st.st_size != (off_t)n) {
        snprintf(copy, sizeof copy, "%s.XXXXXX", path);
        const int out = mkstemp(copy);
        bad = out < 0;
        if (!bad) {
            bad = write(out, bytes, n) != (ssize_t)n;
            close(out);
            bad = bad || rename(copy, path) != 0; /* whole or not at all, as sessions run side by side */
            if (bad) {
                unlink(copy);
            }
        }
    }
    /* E276: the same library open already (another version's file with the same code, pushed over the first: a test's)
     * would come back as the same descriptor, and the core tells two modules apart by theirs (on the unit each load
     * has its own block). This one gets a copy of its own, removed once opened. */
    void *loaded = bad ? NULL : dlopen(path, RTLD_NOLOAD | RTLD_LOCAL);
    void *h = NULL;
    if (loaded) {
        dlclose(loaded);
        snprintf(copy, sizeof copy, "%s.XXXXXX", path);
        const int out = mkstemp(copy);
        bad = out < 0;
        if (!bad) {
            bad = write(out, bytes, n) != (ssize_t)n;
            close(out);
            h = bad ? NULL : dlopen(copy, RTLD_NOW | RTLD_LOCAL);
            unlink(copy);
        }
    } else if (!bad) {
        h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    }
    if (!h) {
        char line[512];
        snprintf(line, sizeof line, "module file: %s", bad ? "can't write the library" : dlerror());
        jim_hal_log(JIM_LOG_WARN, "sim", line);
        return NULL;
    }
    const jim_module *(*entry)(void) = NULL;
    *(void **)&entry = dlsym(h, "jim_module_entry");
    const jim_module *m = entry ? entry() : NULL;
    if (!m) {
        dlclose(h);
        return NULL;
    }
    *handle = h;
    *release = release_library;
    return m;
}

/* ADR 0018: the bundled set the build made (tools/mkseed.py), as the image carries it: seed.bin beside jimos-sim
 * (also by the name "bundled"), or seed-NAME.bin, or a payload's path (a name with a '/'); "none": no modules. Kept for
 * the session (the core links from it). */
static int use_seed(const char *name)
{
    if (name && !strcmp(name, "none")) {
        jim_os_module_payload(NULL, 0);
        return 0;
    }
    char path[1400];
    if (name && !strcmp(name, "bundled")) {
        name = NULL;
    }
    if (name && strchr(name, '/')) { /* a payload anywhere (a module's sessions: tools/jimos_module_sdk.py) */
        snprintf(path, sizeof path, "%s", name);
    } else {
        snprintf(path, sizeof path, "%sseed%s%s.bin", exe_dir, name ? "-" : "", name ? name : "");
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        return -1;
    }
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *data = n > 0 ? malloc((size_t)n) : NULL; /* never freed: the core may link from it while it runs */
    const int ok = data && fread(data, 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    if (!ok) {
        free(data);
        return -1;
    }
    jim_os_module_payload(data, (uint32_t)n);
    return 0;
}

/* The watched folder: a library new or changed since the last look is loaded. */
static void watch_modules(void)
{
    DIR *d = modules_dir ? opendir(modules_dir) : NULL;
    if (!d) {
        return;
    }
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        const size_t len = strlen(e->d_name);
        const int library = len > 3 && !strcmp(e->d_name + len - 3, ".so");
        const int file = len > 5 && !strcmp(e->d_name + len - 5, ".jmod"); /* ADR 0020: with its capabilities */
        if (!(library || file) || len >= sizeof watched[0].name) {
            continue;
        }
        char path[1400];
        struct stat st;
        snprintf(path, sizeof path, "%s/%s", modules_dir, e->d_name);
        if (stat(path, &st) != 0) {
            continue;
        }
        int i = 0;
        while (i < watched_count && strcmp(watched[i].name, e->d_name)) {
            i++;
        }
        if (i < watched_count && watched[i].mtime == (long long)st.st_mtime &&
            watched[i].bytes == (long long)st.st_size) {
            continue;
        }
        if (i == watched_count) {
            if (watched_count == (int)(sizeof watched / sizeof watched[0])) {
                continue;
            }
            watched_count++;
            snprintf(watched[i].name, sizeof watched[i].name, "%s", e->d_name);
        }
        watched[i].mtime = (long long)st.st_mtime;
        watched[i].bytes = (long long)st.st_size;
        (void)load_library(path);
    }
    closedir(d);
}

static void advance(uint32_t ms)
{
    const uint32_t end = now_ms + ms;
    while (now_ms < end) {
        uint32_t step = end - now_ms < FRAME_MS ? end - now_ms : FRAME_MS;
        now_ms += step;
        render_audio();
        watch_modules();
        jim_os_tick(now_ms);
    }
}

/* Before reading the screen: a change waiting for the frame clock (E78) is drawn first, as the unit shows it within
 * a frame. The clock moves on by at most a frame, and only then. */
static void settle(void)
{
    jim_os_tick(now_ms);
    for (int i = 0; i < 40 && jim_os_pending(); i++) {
        advance(1);
    }
}

static jim_key key_named(const char *name)
{
    jim_key key = jim_key_from_name(name);
    if (key == JIM_KEY_NONE) {
        char list[1024] = "";
        for (int k = 1; k < JIM_KEY_NOTE_0; k++) {
            strcat(list, jim_key_name((jim_key)k));
            strcat(list, " ");
        }
        strcat(list, "f3 f3# g3 ... e5");
        char text[1200];
        snprintf(text, sizeof text, "unknown key '%%s'; keys: %s", list);
        bad_command(text, name);
    }
    return key;
}

static uint8_t held[JIM_KEY_COUNT];

static void send_input(jim_input_kind kind, int id, int delta)
{
    if (id >= 0 && id < JIM_KEY_COUNT && kind != JIM_INPUT_TURN) {
        held[id] = kind == JIM_INPUT_KEY_DOWN; /* a new watch is told what is held */
    }
    if (streaming) { /* every control, from a session, stdin or a watch (issue #107) */
        char turn_name[16]; /* "enc" and any int: GCC 11 checks the room */
        snprintf(turn_name, sizeof turn_name, "enc%d", id + 1);
        const char *name = kind == JIM_INPUT_TURN ? turn_name : jim_key_name((jim_key)id);
        uint8_t p[2 + 16];
        const size_t n = strlen(name);
        if (n && n <= 16) {
            p[0] = kind == JIM_INPUT_KEY_DOWN ? STAGE_DOWN : kind == JIM_INPUT_KEY_UP ? STAGE_UP : STAGE_TURN;
            p[1] = (uint8_t)(int8_t)delta;
            memcpy(p + 2, name, n);
            stream_packet("JKEY", p, (uint32_t)(2 + n));
        }
    }
    const jim_input event = { kind, (uint8_t)id, (int8_t)delta };
    jim_os_input(&event, now_ms);
}

static uint32_t duration(const char *text)
{
    char *end;
    double value = strtod(text, &end);
    if (end == text || value < 0) {
        bad_command("bad duration '%s' (examples: 100ms, 2s)", text);
    }
    if (!strcmp(end, "s")) {
        return (uint32_t)(value * 1000.0 + 0.5);
    }
    if (!strcmp(end, "ms") || !*end) {
        return (uint32_t)(value + 0.5);
    }
    bad_command("bad duration '%s' (examples: 100ms, 2s)", text);
    return 0;
}

static uint8_t *screen_rgb(int bezel)
{
    uint8_t *rgb = malloc((size_t)shown.width * shown.height * 3);
    for (int i = 0; i < shown.width * shown.height; i++) {
        const jim_rgb565 v = shown.pixels[i];
        const int r = v >> 11, g = (v >> 5) & 63, b = v & 31;
        rgb[i * 3] = (uint8_t)(r << 3 | r >> 2);
        rgb[i * 3 + 1] = (uint8_t)(g << 2 | g >> 4);
        rgb[i * 3 + 2] = (uint8_t)(b << 3 | b >> 2);
        const int x = i % shown.width, y = i / shown.width;
        if (bezel && (x < safe.x0 || x >= safe.x1 || y < safe.y0 || y >= safe.y1)) {
            for (int k = 0; k < 3; k++) {
                rgb[i * 3 + k] = (uint8_t)(rgb[i * 3 + k] / 4 + ((x + y) % 6 == 0 ? 40 : 0)); /* dim, hatched */
            }
        }
    }
    return rgb;
}

static void screenshot(const char *path, int bezel)
{
    settle();
    uint8_t *rgb = screen_rgb(bezel);
    if (jim_png_write(path, shown.width, shown.height, rgb)) {
        fail("can't write %s: %s", path, strerror(errno));
    }
    free(rgb);
}

static void print_ui(void)
{
    settle();
    printf("{\"t\":%u,\"frames\":%u,\"width\":%d,\"height\":%d,\"safe\":[%d,%d,%d,%d],\"items\":[", now_ms,
           jim_os_frames(), shown.width, shown.height, safe.x0, safe.y0, safe.x1, safe.y1);
    for (int i = 0; i < jim_ui_count(); i++) {
        const jim_ui_item *item = jim_ui_item_at(i);
        printf("%s{\"name\":", i ? "," : "");
        json_string(stdout, item->name);
        printf(",\"value\":");
        json_string(stdout, item->value);
        printf(",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d,\"visible\":%s}", item->x, item->y, item->w, item->h,
               jim_ui_item_visible(item) ? "true" : "false");
    }
    printf("]}\n");
    fflush(stdout);
}

/* E362: "PATH holds TEXT" (want: the file's bytes hold TEXT, else they don't) or "PATH riff" (a whole RIFF file: its
 * size field is the file's less 8, and its chunks, each padded to an even size, end exactly at the file's end). */
static void expect_store_bytes(int want, const char *what)
{
    static uint8_t data[64u << 20];
    char path[512];
    const char *holds = strstr(what, " holds ");
    const size_t path_len = holds ? (size_t)(holds - what) : strlen(what) - 5u;
    snprintf(path, sizeof path, "%.*s", (int)path_len, what);
    uint32_t n = 0;
    for (int32_t got; n < sizeof data && (got = jim_hal_store_read(path, n, data + n, (uint32_t)(sizeof data - n))) > 0;) {
        n += (uint32_t)got;
    }
    if (n == 0) {
        fail("no file '%s' in the store%s", path, "");
        return;
    }
    if (holds) {
        const char *text = holds + 7;
        const size_t len = strlen(text);
        int found = 0;
        for (uint32_t i = 0; !found && len && i + len <= n; i++) {
            found = !memcmp(data + i, text, len);
        }
        if (found != want) {
            fail(want ? "'%s' doesn't hold '%s'" : "'%s' holds '%s'", path, text);
        }
        return;
    }
    int whole = n >= 12u && !memcmp(data, "RIFF", 4) && !memcmp(data + 8, "WAVE", 4);
    whole = whole && (uint32_t)(data[4] | data[5] << 8 | data[6] << 16 | (uint32_t)data[7] << 24) == n - 8u;
    uint32_t at = 12;
    while (whole && at + 8u <= n) {
        const uint32_t size = (uint32_t)(data[at + 4] | data[at + 5] << 8 | data[at + 6] << 16) | (uint32_t)data[at + 7] << 24;
        if (size > n - at - 8u) {
            whole = 0;
            break;
        }
        at += 8u + size + (size & 1u);
    }
    if ((whole && at == n) != want) {
        fail(want ? "'%s' isn't a whole RIFF file%s" : "'%s' is a whole RIFF file%s", path, "");
    }
}

static void expect_screen(const char *relative)
{
    settle();
    char path[2048];
    snprintf(path, sizeof path, "%s%s", script_dir, relative);
    uint8_t *rgb = screen_rgb(0);
    if (update_goldens) {
        if (jim_png_write(path, shown.width, shown.height, rgb)) {
            fail("can't write %s: %s", path, strerror(errno));
        } else {
            fprintf(stdout, "%s:%d: wrote golden %s\n", script_name, line_number, path);
        }
        free(rgb);
        return;
    }
    int w, h;
    uint8_t *golden = NULL;
    const int read = jim_png_read(path, &w, &h, &golden);
    if (read == -1) {
        fail("no golden %s (%s); run with --update-goldens to create it", path, strerror(errno));
    } else if (read == -2) {
        fail("%s is not a PNG this tool reads (8-bit RGB, uncompressed, as it writes them)%s", path, "");
    } else if (w != shown.width || h != shown.height) {
        fail("%s: the golden's size differs from the screen's%s", path, "");
    } else {
        int differ = 0, x0 = w, y0 = h, x1 = -1, y1 = -1;
        for (int i = 0; i < w * h; i++) {
            if (memcmp(rgb + i * 3, golden + i * 3, 3)) {
                const int x = i % w, y = i / w;
                differ++;
                x0 = x < x0 ? x : x0;
                y0 = y < y0 ? y : y0;
                x1 = x > x1 ? x : x1;
                y1 = y > y1 ? y : y1;
            }
        }
        if (differ) {
            char actual[2100], detail[256];
            snprintf(actual, sizeof actual, "%s.actual.png", path);
            jim_png_write(actual, shown.width, shown.height, rgb);
            snprintf(detail, sizeof detail, "%d pixels differ, in x %d..%d, y %d..%d", differ, x0, x1, y0, y1);
            fail("screen differs from %s: %s", path, detail);
            fprintf(stdout, "    actual: %s\n", actual);
        }
    }
    free(golden);
    free(rgb);
}

static void expect_ui(char *rest)
{
    settle();
    int negate = 0;
    if (!strncmp(rest, "no ", 3)) {
        negate = 1;
        rest += 3;
    }
    char *name = strtok(rest, " ");
    if (!name) {
        bad_command("expect ui needs a name%s", "");
    }
    char *op = strtok(NULL, " ");
    const jim_ui_item *item = jim_ui_find(name);
    if (!op) {
        if ((item == 0) != negate) {
            fail(negate ? "ui item '%s' is on screen%s" : "no ui item '%s' on screen%s", name, "");
        }
        return;
    }
    char *want = strtok(NULL, "");
    if (!want || (strcmp(op, "==") && strcmp(op, "!="))) {
        bad_command("expect ui NAME == TEXT (or !=), not '%s'", op);
    }
    if (!item) {
        fail("no ui item '%s' on screen (expected %s)", name, want);
        return;
    }
    const int equal = !strcmp(item->value, want);
    if (equal != !strcmp(op, "==")) {
        char detail[256];
        snprintf(detail, sizeof detail, "'%s' %s '%s'", item->value, equal ? "==" : "!=", want);
        fail("ui %s: %s", name, detail);
    }
}

static void run_line(char *line)
{
    char *hash = strchr(line, '#');
    if (hash) {
        *hash = 0;
    }
    char *end = line + strlen(line);
    while (end > line && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n')) {
        *--end = 0;
    }
    while (*line == ' ' || *line == '\t') {
        line++;
    }
    if (!*line) {
        return;
    }
    char *command = strtok(line, " \t");
    char *a = strtok(NULL, " \t");
    if (!strcmp(command, "press") && a) {
        char *ms = strtok(NULL, " \t");
        const jim_key key = key_named(a);
        send_input(JIM_INPUT_KEY_DOWN, key, 0);
        advance(ms ? duration(ms) : 50);
        send_input(JIM_INPUT_KEY_UP, key, 0);
    } else if (!strcmp(command, "down") && a) {
        send_input(JIM_INPUT_KEY_DOWN, key_named(a), 0);
    } else if (!strcmp(command, "up") && a) {
        send_input(JIM_INPUT_KEY_UP, key_named(a), 0);
    } else if (!strcmp(command, "turn") && a) {
        const jim_encoder e = jim_encoder_from_name(a);
        char *n = strtok(NULL, " \t");
        if (e == JIM_ENCODER_COUNT) {
            bad_command("unknown encoder '%s'; encoders: enc1 enc2 enc3 enc4", a);
        }
        if (!n) {
            bad_command("turn %s needs a number of detents", a);
        }
        for (int left = atoi(n); left;) {
            const int step = left > 127 ? 127 : left < -127 ? -127 : left;
            send_input(JIM_INPUT_TURN, e, step);
            left -= step;
        }
    } else if (!strcmp(command, "wait") && a) {
        advance(duration(a));
    } else if (!strcmp(command, "splash")) {
        jim_os_splash(1);
    } else if (!strcmp(command, "module") && a && (!strcmp(a, "load") || !strcmp(a, "unload"))) {
        const char *what = strtok(NULL, " \t\r\n");
        if (!what) {
            bad_command("module load NAME|PATH, or module unload ID%s", "");
        } else if (!strcmp(a, "unload")) {
            (void)jim_os_module_unload(what, "");
        } else {
            char path[1400];
            const char *self = getenv("JIMOS_MODULE_FILE");
            if (!strcmp(what, "self")) { /* the module file whose sessions these are (tools/jimos_module_sdk.py) */
                if (!self) {
                    bad_command("module load self: only in a module's own session (jimos module test DIR)%s", "");
                }
                snprintf(path, sizeof path, "%s", self);
            } else if (!strncmp(what, "build:", 6)) { /* a file the build made beside jimos-sim (a host module file) */
                snprintf(path, sizeof path, "%s%s", exe_dir, what + 6);
            } else if (strchr(what, '/')) {
                snprintf(path, sizeof path, "%s", what);
            } else {
                snprintf(path, sizeof path, "%smodules/%s.so", exe_dir, what);
            }
            (void)load_library(path);
        }
    } else if (!strcmp(command, "module") && a) {
        static uint64_t probe_state[64];
        if (!strcmp(a, "probe")) {
            jim_os_set_engine(&jim_module_probe, probe_state, sizeof probe_state);
        } else if (!strcmp(a, "unnamed")) {
            jim_os_set_engine(&jim_module_unnamed, probe_state, sizeof probe_state);
        } else { /* an installed module, by its id */
            const jim_module *installed = jim_os_module_find(a);
            if (!installed) {
                bad_command("module probe|unnamed|ID: '%s' isn't installed", a);
            }
            jim_os_set_engine(installed, engine_state, sizeof engine_state);
        }
        jim_os_start(screen_w, screen_h, safe, now_ms);
    } else if (!strcmp(command, "instrument") && a) { /* a channel's source at run time, by name or id */
        char *what = strtok(0, " \t\r\n");
        char *sample = strtok(0, "\r\n");
        const jim_unit unit = !strcmp(a, "drum") ? JIM_UNIT_DRUM : JIM_UNIT_SYNTH;
        const jim_module *const *list;
        const unsigned count = jim_os_instruments(unit, &list);
        const jim_module *chosen = 0;
        for (unsigned i = 0; i < count && what; i++) {
            chosen = !strcmp(list[i]->name, what) || (list[i]->id && !strcmp(list[i]->id, what)) ? list[i] : chosen;
        }
        if (strcmp(a, "synth") && strcmp(a, "drum")) {
            bad_command("instrument synth|drum NAME|ID [SAMPLE], not '%s'", a);
        }
        if (!chosen) {
            bad_command("instrument: no instrument with the name or id '%s' is installed for that channel", what ? what : "");
        }
        if (jim_os_set_source(unit, chosen, 0, 0, 0, 0, sample) != 0) {
            bad_command("instrument: %s refused", what);
        }
    } else if (!strcmp(command, "input") && a) { /* the platform's input from now on: a WAV, as --input */
        char path[1024];
        const char *file = strtok(0, "\r\n");
        if (strcmp(a, "wav")) {
            bad_command("input wav FILE, not '%s'", a);
        }
        snprintf(path, sizeof path, "%s%s", file && file[0] == '/' ? "" : script_dir, file ? file : "");
        if (!file || load_input(path) != 0) {
            bad_command("input wav FILE: a 16-bit 44.1 kHz WAV, not '%s'", file ? file : "");
        }
        input_start = audio_frames;
    } else if (!strcmp(command, "switch") && a) {
        if (strcmp(a, "off") && strcmp(a, "on")) {
            bad_command("switch off|on, not '%s'", a);
        }
        jim_os_power(!strcmp(a, "on"), now_ms);
    } else if (!strcmp(command, "cpu") && a) {
        jim_os_cpu_pretend(!strcmp(a, "none") ? -1 : (int32_t)atoi(a));
    } else if (!strcmp(command, "draw-cost") && a) {
        draw_cost_us = (uint32_t)atoi(a);
    } else if (!strcmp(command, "midi") && a && !strcmp(a, "out")) {
        uint8_t m[3];
        while (jim_os_midi_out(m)) {
            printf("midi out %02x %02x %02x\n", m[0], m[1], m[2]);
        }
        fflush(stdout);
    } else if (!strcmp(command, "midi") && a) {
        const char *d1 = strtok(NULL, " \t"), *d2 = d1 ? strtok(NULL, " \t") : NULL;
        const unsigned long status = strtoul(a, 0, 16);
        /* E313: a message with fewer bytes (a program change "midi c0 05", the clock "midi f8") has the rest 0, as
         * the unit's USB code hands them over */
        const unsigned needs = status >= 0xF8ul ? 0u : (status & 0xF0ul) == 0xC0ul || (status & 0xF0ul) == 0xD0ul ? 1u : 2u;
        if ((needs > 0u && !d1) || (needs > 1u && !d2)) {
            bad_command("midi STATUS [DATA1 [DATA2]] (hexadecimal), or midi out, not '%s'", a);
        }
        jim_os_midi((uint8_t)status, (uint8_t)(d1 ? strtoul(d1, 0, 16) : 0ul), (uint8_t)(d2 ? strtoul(d2, 0, 16) : 0ul));
    } else if (!strcmp(command, "jack")) {
        jacks = 0;
        for (const char *j = a; j; j = strtok(NULL, " \t")) {
            if (!strcmp(j, "none")) {
                jacks = -1;
            } else if (!strcmp(j, "in") || !strcmp(j, "out")) {
                jacks |= !strcmp(j, "in") ? JIM_JACK_IN : JIM_JACK_OUT;
            } else {
                bad_command("jack [in] [out], or jack none, not '%s'", j);
            }
        }
    } else if (!strcmp(command, "radio")) { /* E212: the pretend receiver's status, logged */
        uint16_t freq;
        uint8_t rssi, snr, busy;
        (void)jim_hal_radio_status(&freq, &rssi, &snr, &busy);
        char said[96];
        snprintf(said, sizeof said, "radio: %u.%02u MHz, signal %u, snr %u%s", freq / 100u, freq % 100u, rssi, snr,
                 busy ? ", seeking" : "");
        jim_hal_log(JIM_LOG_INFO, "sim", said);
    } else if (!strcmp(command, "clock") && a) {
        const char *t = strtok(NULL, " \t\r\n");
        int y, mo, d, h = 0, mi = 0, s = 0;
        if (!strcmp(a, "none")) {
            sim_clock.none = 1;
        } else if (!strcmp(a, "show")) { /* E278: the clock as `jimos clock --target sim` reads it */
            jim_hal_datetime now;
            if (jim_hal_clock(&now)) {
                printf("clock none\n");
            } else {
                printf("clock %04u-%02u-%02u %02u:%02u:%02u %s\n", now.year, now.month, now.day, now.hour, now.minute,
                       now.second, now.set ? "set" : "not-set");
            }
            fflush(stdout);
        } else if (!strcmp(a, "set")) { /* E278: `jimos clock set`, through the core as the unit's USB command goes */
            const char *date = t, *time = strtok(NULL, " \t\r\n");
            if (!date || !time || sscanf(date, "%d-%d-%d", &y, &mo, &d) != 3 || sscanf(time, "%d:%d:%d", &h, &mi, &s) != 3) {
                bad_command("clock set YYYY-MM-DD HH:MM:SS, not '%s'", date ? date : "");
            } else if (y < 0 || mo < 0 || d < 0 || h < 0 || mi < 0 || s < 0 ||
                       jim_os_clock_set((uint32_t)y, (uint32_t)mo, (uint32_t)d, (uint32_t)h, (uint32_t)mi, (uint32_t)s)) {
                jim_hal_log(JIM_LOG_WARN, "sim", "clock set: refused (a real date, 2011-01-01 to 2099-09-18, and a clock)");
            }
        } else if (sscanf(a, "%d-%d-%d", &y, &mo, &d) == 3 && (!t || sscanf(t, "%d:%d:%d", &h, &mi, &s) == 3) &&
                   y >= 2010 && y <= 2099 && mo >= 1 && mo <= 12 && d >= 1 && d <= 31 && h >= 0 && h < 24 && mi >= 0 &&
                   mi < 60 && s >= 0 && s < 60 && jim_date_days((uint32_t)y, (uint32_t)mo, (uint32_t)d) >= 0) {
            sim_clock.none = 0;
            sim_clock.set = 1;
            sim_clock.days = (uint32_t)jim_date_days((uint32_t)y, (uint32_t)mo, (uint32_t)d);
            sim_clock.seconds = (uint32_t)(h * 3600 + mi * 60 + s);
            sim_clock.at_ms = now_ms;
        } else {
            bad_command("clock YYYY-MM-DD HH:MM:SS (2010-2099), clock set YYYY-MM-DD HH:MM:SS, clock show, or clock none, "
                        "not '%s'", a);
        }
    } else if (!strcmp(command, "usb") && a) {
        if (!strcmp(a, "none")) {
            usb_cable = -1;
        } else if (!strcmp(a, "off")) {
            usb_cable = 0;
        } else if (!strcmp(a, "power")) {
            usb_cable = JIM_HAL_USB_POWER;
        } else if (!strcmp(a, "computer")) {
            usb_cable = JIM_HAL_USB_POWER | JIM_HAL_USB_COMPUTER;
        } else {
            bad_command("usb power|computer|off|none, not '%s'", a);
        }
    } else if (!strcmp(command, "volume") && a) {
        volume_knob = strcmp(a, "none") ? atoi(a) : -1;
        volume_knob = volume_knob > 1000 ? 1000 : volume_knob;
    } else if (!strcmp(command, "tilt") && a) {
        tilted = strcmp(a, "none") != 0;
        const char *y = strtok(NULL, " \t"), *z = y ? strtok(NULL, " \t") : NULL;
        tilt[0] = (int16_t)atoi(a);
        tilt[1] = (int16_t)(y ? atoi(y) : 0);
        tilt[2] = (int16_t)(z ? atoi(z) : 0);
    } else if (!strcmp(command, "battery") && a) {
        char *state = strtok(NULL, " \t");
        if (state && strcmp(state, "charging") && strcmp(state, "low")) {
            bad_command("battery PERCENT [charging|low], not '%s'", state);
        }
        battery_percent = strcmp(a, "none") ? atoi(a) : -1;
        battery_charging = battery_percent < 0 ? -1 : state != NULL && !strcmp(state, "charging");
        battery_low = state != NULL && !strcmp(state, "low");
    } else if (!strcmp(command, "gauge") && a) {
        const char *full = strtok(NULL, " \t"), *ma = full ? strtok(NULL, " \t") : NULL;
        if (strcmp(a, "none") && !ma) {
            bad_command("gauge MAH CAPACITY MA (or none), not '%s'", a);
        }
        battery_gauge = (jim_hal_battery){ 0, 0, 0 };
        if (ma) {
            battery_gauge = (jim_hal_battery){ atoi(a), atoi(full), atoi(ma) };
        }
    } else if (!strcmp(command, "switch") && a) { /* E483: the power switch, the cable in */
        if (strcmp(a, "on") && strcmp(a, "off")) {
            bad_command("switch on|off, not '%s'", a);
        }
        jim_os_power(!strcmp(a, "on"), now_ms);
    } else if (!strcmp(command, "crash") && a) {
        char *more = strtok(NULL, "");
        char text[256];
        snprintf(text, sizeof text, "%s%s%s", a, more ? " " : "", more ? more : "");
        const char *crash_lines[JIM_OS_CRASH_LINES];
        int count = 0;
        for (char *part = strtok(text, "|"); part && count < JIM_OS_CRASH_LINES; part = strtok(NULL, "|")) {
            while (*part == ' ') {
                part++;
            }
            for (char *last = part + strlen(part); last > part && last[-1] == ' ';) {
                *--last = 0;
            }
            crash_lines[count++] = part;
        }
        jim_os_crash(crash_lines, count);
    } else if (!strcmp(command, "store") && a && (!strcmp(a, "slow") || !strcmp(a, "fail") || !strcmp(a, "well"))) {
        const char *ms = strtok(NULL, " \t\r\n"); /* E303: a storage in trouble, or well again */
        jim_sim_store_trouble(!strcmp(a, "slow") && ms ? (uint32_t)strtoul(ms, 0, 10) : 0u, !strcmp(a, "fail"));
    } else if (!strcmp(command, "store") && a && !strcmp(a, "rm")) { /* ADR 0018: as the owner removes a file */
        char *path = strtok(NULL, "\r\n");
        if (!path || jim_hal_store_remove(path)) {
            bad_command("store rm PATH: no file '%s' in the store", path ? path : "");
        }
    } else if (!strcmp(command, "seed") && a) { /* ADR 0018: the seed rules again, as a new version's first start */
        if (use_seed(a)) {
            bad_command("seed NAME|none: no seed-%s.bin beside jimos-sim", a);
        }
    } else if (!strcmp(command, "boot")) {
        bad_command("boot ...: only before the session's first command%s", "");
    } else if (!strcmp(command, "store") && a && !strcmp(a, "put")) { /* ADR 0009: a file into the store */
        char *from = strtok(NULL, " \t"), *to = strtok(NULL, "");
        if (!from || !to) {
            bad_command("store put FILE PATH (FILE relative to the script; PATH in the store, the rest of the line)%s", "");
        }
        char host[1024];
        if (!strncmp(from, "build:", 6)) { /* a file the build made beside jimos-sim (a module file) */
            snprintf(host, sizeof host, "%s%s", exe_dir, from + 6);
        } else {
            snprintf(host, sizeof host, "%s%s", script_dir, from);
        }
        FILE *f = fopen(host, "rb");
        static uint8_t data[8u << 20];
        const size_t n = f ? fread(data, 1, sizeof data, f) : 0;
        if (f) {
            fclose(f);
        }
        if (!f || jim_hal_store_write(to, data, (uint32_t)n, 0, 0)) {
            bad_command("store put: can't copy '%s' into the store", from);
        }
    } else if (!strcmp(command, "screenshot") && a) {
        char *mode = strtok(NULL, " \t");
        if (mode && strcmp(mode, "bezel")) {
            bad_command("screenshot PATH [bezel], not '%s'", mode);
        }
        screenshot(a, mode != NULL);
    } else if (!strcmp(command, "ui") && !a) {
        print_ui();
    } else if (!strcmp(command, "expect") && a) {
        char *rest = strtok(NULL, "");
        if (!strcmp(a, "ui") && rest) {
            expect_ui(rest);
        } else if (!strcmp(a, "no") && rest && !strncmp(rest, "ui ", 3)) {
            char negated[1024];
            snprintf(negated, sizeof negated, "no %s", rest + 3);
            expect_ui(negated);
        } else if (((!strcmp(a, "store") && rest) || (!strcmp(a, "no") && rest && !strncmp(rest, "store ", 6))) &&
                   (strstr(rest, " holds ") || (strlen(rest) > 5 && !strcmp(rest + strlen(rest) - 5, " riff")))) {
            expect_store_bytes(!strcmp(a, "store"), !strcmp(a, "store") ? rest : rest + 6); /* E362 */
        } else if ((!strcmp(a, "store") && rest) || (!strcmp(a, "no") && rest && !strncmp(rest, "store ", 6))) {
            const int want = !strcmp(a, "store"); /* ADR 0009: a file in the store, or none */
            const char *path = want ? rest : rest + 6;
            uint8_t probe;
            const int there = jim_hal_store_read(path, 0, &probe, 1) >= 0;
            if (there != want) {
                fail(want ? "no file '%s' in the store%s" : "a file '%s' in the store%s", path, "");
            }
        } else if (!strcmp(a, "leds") && rest) { /* E483 */
            char got[12];
            const int lit = jim_os_charge_leds(now_ms);
            snprintf(got, sizeof got, "%d", lit);
            if (strcmp(lit == JIM_OS_LEDS_METER ? "meter" : got, rest)) {
                fail("the LEDs: %s, expected %s", lit == JIM_OS_LEDS_METER ? "meter" : got, rest);
            }
        } else if (!strcmp(a, "screen") && rest) {
            expect_screen(rest);
        } else if (!strcmp(a, "visible") && !rest) {
            settle();
            for (int i = 0; i < jim_ui_count(); i++) {
                const jim_ui_item *item = jim_ui_item_at(i);
                if (item->w > 0 && item->h > 0 && !jim_ui_item_visible(item)) { /* a record with no area: nothing drawn */
                    char where[96];
                    snprintf(where, sizeof where, "x %d..%d, y %d..%d; the safe area is x %d..%d, y %d..%d", item->x,
                             item->x + item->w - 1, item->y, item->y + item->h - 1, safe.x0, safe.x1 - 1, safe.y0,
                             safe.y1 - 1);
                    fail("ui item '%s' is partly under the bezel: %s", item->name, where);
                }
            }
        } else if (!strcmp(a, "audio") && rest && (!strcmp(rest, "active") || !strcmp(rest, "silent"))) {
            int32_t peak = 0;
            for (uint32_t i = 0; i < PEAK_WINDOW; i++) {
                peak = recent[i] > peak ? recent[i] : peak;
            }
            const int active = peak > 33; /* -60 dBFS of 16 bits */
            if (active != !strcmp(rest, "active")) {
                char detail[64];
                snprintf(detail, sizeof detail, "peak %d of 32767 over the last 100 ms", peak);
                fail("audio is not %s: %s", rest, detail);
            }
        } else if (!strcmp(a, "audio") && rest && (!strncmp(rest, "peak > ", 7) || !strncmp(rest, "peak < ", 7))) {
            int32_t peak = 0;
            for (uint32_t i = 0; i < PEAK_WINDOW; i++) {
                peak = recent[i] > peak ? recent[i] : peak;
            }
            const int32_t limit = (int32_t)strtol(rest + 7, 0, 10);
            if (rest[5] == '>' ? peak <= limit : peak >= limit) {
                char detail[64];
                snprintf(detail, sizeof detail, "%d of 32767 over the last 100 ms", peak);
                fail("audio peak is %s, not %s", detail, rest + 5);
            }
        } else if (!strcmp(a, "audio") && rest && !strncmp(rest, "pitch ", 6)) {
            /* upward zero crossings, oldest sample first; each placed between its two samples */
            double first = -1, last = -1;
            unsigned crossings = 0;
            for (uint32_t i = 1; i < PEAK_WINDOW; i++) {
                const int32_t before = recent_sum[(recent_at + i - 1u) % PEAK_WINDOW];
                const int32_t after = recent_sum[(recent_at + i) % PEAK_WINDOW];
                if (before < 0 && after >= 0) {
                    last = (double)i - (double)after / (double)(after - before);
                    first = crossings++ ? first : last;
                }
            }
            const double want = strtod(rest + 6, 0);
            const double got = crossings > 1u ? 44100.0 * (crossings - 1u) / (last - first) : 0.0;
            if (want <= 0 || got < want * 0.985 || got > want * 1.015) {
                char detail[64];
                snprintf(detail, sizeof detail, "%.1f Hz over the last 100 ms", got);
                fail("audio pitch is %s, not %s", detail, rest + 6);
            }
        } else if (!strcmp(a, "midi") && rest && !strncmp(rest, "out ", 4)) { /* M7: the next message for outside */
            unsigned want[3] = { 0, 0, 0 };
            uint8_t m[3];
            if (sscanf(rest + 4, "%x %x %x", &want[0], &want[1], &want[2]) != 3) {
                bad_command("expect midi out S D1 D2 (hexadecimal), not '%s'", rest);
            } else if (!jim_os_midi_out(m)) {
                fail("no midi out, wanted %s%s", rest + 4, "");
            } else if (m[0] != want[0] || m[1] != want[1] || m[2] != want[2]) {
                char got[16];
                snprintf(got, sizeof got, "%02x %02x %02x", m[0], m[1], m[2]);
                fail("midi out was %s, wanted %s", got, rest + 4);
            }
        } else if (!strcmp(a, "no") && rest && !strcmp(rest, "midi out")) { /* E313: nothing waits to go out */
            uint8_t m[3];
            if (jim_os_midi_out(m)) {
                char got[16];
                snprintf(got, sizeof got, "%02x %02x %02x", m[0], m[1], m[2]);
                fail("midi out was %s, wanted none%s", got, "");
            }
        } else if ((!strcmp(a, "log") && rest) || (!strcmp(a, "no") && rest && !strncmp(rest, "log ", 4))) {
            const int want = !strcmp(a, "log");
            const char *text = want ? rest : rest + 4;
            int found = 0;
            for (int i = 0; i < log_count && !found; i++) {
                found = strstr(log_lines[i], text) != NULL;
            }
            if (found != want) {
                fail(want ? "no log line contains '%s'%s" : "a log line contains '%s'%s", text, "");
            }
        } else {
            bad_command("expect ui|screen|log|visible ..., not 'expect %s'", a);
        }
    } else {
        bad_command("unknown or incomplete command '%s' (see jimos-sim's usage: press down up turn wait "
                    "screenshot ui expect)",
                    command);
    }
}

/* ---- --realtime (issue #107): the clock on the wall's, for a person watching ---- */

/* Where commands come from: stdin (or the script), and each watch. A source's `wait` holds only its own lines, and a
 * `press` lets its key up when its time comes, so nothing waits for anything else. */
typedef struct {
    int fd; /* -1: closed */
    char line[4096];
    size_t len;
    uint32_t hold_until; /* its next line runs at this time */
    jim_key release;     /* a press's key, up at hold_until; JIM_KEY_NONE */
} live_source;

static volatile sig_atomic_t live_stop;
static const char *listen_path;
static int listen_fd = -1;

static void live_signal(int sig)
{
    (void)sig;
    live_stop = 1;
}

static uint32_t wall_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)((uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u);
}

static void listen_end(void)
{
    if (listen_fd >= 0) {
        close(listen_fd);
        unlink(listen_path);
    }
}

/* The socket a watch attaches to. Refused if a simulator already listens there; a file left by one that ended is
 * replaced. */
static int listen_open(const char *path)
{
    struct sockaddr_un a = { 0 };
    a.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof a.sun_path) {
        fprintf(stderr, "jimos-sim: --listen: the path is too long: %s\n", path);
        return -1;
    }
    strcpy(a.sun_path, path);
    const int probe = socket(AF_UNIX, SOCK_STREAM, 0);
    if (probe >= 0 && connect(probe, (struct sockaddr *)&a, sizeof a) == 0) {
        close(probe);
        fprintf(stderr, "jimos-sim: a simulator is already running at %s (jimos watch --target sim attaches to it)\n",
                path);
        return -1;
    }
    if (probe >= 0) {
        close(probe);
    }
    unlink(path);
    listen_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (listen_fd < 0 || bind(listen_fd, (struct sockaddr *)&a, sizeof a) != 0 || listen(listen_fd, 4) != 0) {
        fprintf(stderr, "jimos-sim: --listen %s: %s\n", path, strerror(errno));
        return -1;
    }
    fcntl(listen_fd, F_SETFL, O_NONBLOCK);
    listen_path = path;
    atexit(listen_end);
    return 0;
}

/* A new watch: the stream's start, the screen as it is, and what is held, so it begins in step. */
static void watch_attach(int fd)
{
    for (int i = 0; i < WATCHES; i++) {
        if (watches[i].fd < 0) {
            fcntl(fd, F_SETFL, O_NONBLOCK);
            watches[i] = (watch_client){ fd, NULL, 0, 0 };
            const uint8_t version[4] = { STAGE_STREAM_VERSION, 0, 0, 0 };
            watch_packet(&watches[i], "JSTR", version, sizeof version);
            if (screen_sent_size) {
                watch_packet(&watches[i], "JSCR", screen_sent, screen_sent_size);
            }
            for (int k = 1; k < JIM_KEY_COUNT; k++) {
                const char *name = jim_key_name((jim_key)k);
                if (held[k] && *name) {
                    uint8_t p[2 + 16] = { STAGE_DOWN, 0 };
                    const size_t n = strlen(name);
                    memcpy(p + 2, name, n);
                    watch_packet(&watches[i], "JKEY", p, (uint32_t)(2 + n));
                }
            }
            jim_hal_log(JIM_LOG_INFO, "sim", "a watch attached");
            return;
        }
    }
    close(fd);
    jim_hal_log(JIM_LOG_WARN, "sim", "a watch refused: eight are attached");
}

static void watch_end(watch_client *w)
{
    close(w->fd);
    free(w->out);
    *w = (watch_client){ -1, NULL, 0, 0 };
    jim_hal_log(JIM_LOG_INFO, "sim", "a watch detached");
}

static void watch_flush(watch_client *w)
{
    while (w->out_len) {
        const ssize_t n = write(w->fd, w->out, w->out_len);
        if (n <= 0) {
            if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                watch_end(w);
            }
            return;
        }
        memmove(w->out, w->out + n, w->out_len - (size_t)n);
        w->out_len -= (size_t)n;
    }
}

/* A source's lines that may run now: each run, a `wait` holding the rest, a `press` letting its key up later. */
static void live_lines(live_source *src)
{
    jmp_buf recover;
    for (;;) {
        if ((int32_t)(now_ms - src->hold_until) < 0) {
            return;
        }
        if (src->release != JIM_KEY_NONE) {
            send_input(JIM_INPUT_KEY_UP, src->release, 0);
            src->release = JIM_KEY_NONE;
        }
        char *nl = memchr(src->line, '\n', src->len);
        if (!nl) {
            return;
        }
        char text[sizeof src->line];
        const size_t n = (size_t)(nl - src->line);
        memcpy(text, src->line, n);
        text[n] = 0;
        memmove(src->line, nl + 1, src->len - n - 1);
        src->len -= n + 1;
        line_number++;
        char words[sizeof text], *command, *volatile a, *volatile b; /* read after the setjmp below (GCC's -Wclobbered) */
        memcpy(words, text, n + 1);
        command = strtok(words, " \t\r");
        a = command ? strtok(NULL, " \t\r") : NULL;
        b = a ? strtok(NULL, " \t\r") : NULL;
        live_recover = &recover;
        if (setjmp(recover) == 0) {
            if (command && !strcmp(command, "wait") && a) {
                src->hold_until = now_ms + duration(a);
            } else if (command && !strcmp(command, "press") && a) {
                const jim_key key = key_named(a);
                send_input(JIM_INPUT_KEY_DOWN, key, 0);
                src->release = key;
                src->hold_until = now_ms + (b ? duration(b) : 50);
            } else if (command && !strcmp(command, "quit")) {
                live_stop = 1;
            } else {
                run_line(text);
            }
        }
        live_recover = NULL;
        fflush(stdout);
    }
}

/* Reads what came; 0 at its end. */
static int live_read(live_source *src)
{
    if (src->len == sizeof src->line) { /* a line longer than the buffer: dropped */
        src->len = 0;
    }
    const ssize_t n = read(src->fd, src->line + src->len, sizeof src->line - src->len);
    if (n > 0) {
        src->len += (size_t)n;
        return 1;
    }
    return n < 0 && (errno == EAGAIN || errno == EINTR);
}

#define LIVE_STEP_MS 5u

static int live(FILE *in)
{
    signal(SIGINT, live_signal);
    signal(SIGTERM, live_signal);
    signal(SIGPIPE, SIG_IGN);
    live_source sources[1 + WATCHES];
    for (int i = 0; i < 1 + WATCHES; i++) {
        sources[i] = (live_source){ -1, "", 0, 0, JIM_KEY_NONE };
    }
    sources[0].fd = fileno(in);
    const uint32_t start = wall_ms() - now_ms;
    uint32_t late = 0, late_said = 0;
    while (!live_stop) {
        for (int i = 0; i < 1 + WATCHES; i++) {
            if (sources[i].fd >= 0 || sources[i].len) {
                live_lines(&sources[i]);
            }
        }
        const uint32_t wall = wall_ms() - start;
        if ((int32_t)(wall - now_ms) > 0) {
            if (wall - now_ms > 2 * FRAME_MS) {
                late++;
            }
            advance(wall - now_ms);
        }
        if (late != late_said && now_ms - late_said > 5000u) { /* said now and then, not every frame */
            char text[80];
            snprintf(text, sizeof text, "late: %u frames behind the wall's clock so far", (unsigned)late);
            jim_hal_log(JIM_LOG_WARN, "sim", text);
            late_said = late;
        }
        for (int i = 0; i < WATCHES; i++) {
            if (watches[i].fd >= 0) {
                watch_flush(&watches[i]);
            }
            if (watches[i].fd < 0 && sources[1 + i].fd >= 0) {
                sources[1 + i] = (live_source){ -1, "", 0, 0, JIM_KEY_NONE };
            }
        }
        /* until the next frame, or what comes */
        struct pollfd fds[2 + WATCHES * 2];
        int n = 0, from[2 + WATCHES * 2];
        if (sources[0].fd >= 0) {
            fds[n] = (struct pollfd){ sources[0].fd, POLLIN, 0 };
            from[n++] = 0;
        }
        if (listen_fd >= 0) {
            fds[n] = (struct pollfd){ listen_fd, POLLIN, 0 };
            from[n++] = -1;
        }
        for (int i = 0; i < WATCHES; i++) {
            if (watches[i].fd >= 0) {
                fds[n] = (struct pollfd){ watches[i].fd, (short)(POLLIN | (watches[i].out_len ? POLLOUT : 0)), 0 };
                from[n++] = 1 + i;
            }
        }
        /* the clock moves every LIVE_STEP_MS, so the sound goes out in small blocks (a watch holds it less behind) */
        const uint32_t now_wall = wall_ms() - start, next = now_ms + LIVE_STEP_MS;
        const int wait = (int32_t)(next - now_wall) > 0 ? (int)(next - now_wall) : 0;
        if (poll(fds, (nfds_t)n, wait) <= 0) {
            continue;
        }
        for (int k = 0; k < n; k++) {
            if (!fds[k].revents) {
                continue;
            }
            if (from[k] < 0) {
                const int fd = accept(listen_fd, NULL, NULL);
                if (fd >= 0) {
                    watch_attach(fd);
                    for (int i = 0; i < WATCHES; i++) {
                        if (watches[i].fd == fd) {
                            sources[1 + i] = (live_source){ fd, "", 0, now_ms, JIM_KEY_NONE };
                        }
                    }
                }
            } else if (fds[k].revents & (POLLIN | POLLHUP | POLLERR)) {
                live_source *src = &sources[from[k]];
                if (src->fd >= 0 && !live_read(src)) {
                    if (from[k] == 0) {
                        src->fd = -1; /* stdin ended: the simulator runs on, for its watches */
                    } else if (watches[from[k] - 1].fd >= 0) {
                        watch_end(&watches[from[k] - 1]);
                        src->fd = -1;
                    }
                }
            }
        }
    }
    return failures ? 1 : 0;
}

int main(int argc, char **argv)
{
    const char *script = NULL, *store_dir = NULL, *seed_name = NULL;
    int realtime = 0;
    for (int i = 0; i < WATCHES; i++) {
        watches[i].fd = -1;
    }
    update_goldens = getenv("JIMOS_UPDATE_GOLDENS") && !strcmp(getenv("JIMOS_UPDATE_GOLDENS"), "1");
    {
        const char *slash = strrchr(argv[0], '/');
        if (slash && (size_t)(slash - argv[0] + 1) < sizeof exe_dir) {
            memcpy(exe_dir, argv[0], (size_t)(slash - argv[0] + 1));
        }
    }
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--script") && i + 1 < argc) {
            script = argv[++i];
        } else if (!strcmp(argv[i], "--json")) {
            json = 1;
        } else if (!strcmp(argv[i], "--modules") && i + 1 < argc) {
            modules_dir = argv[++i];
        } else if (!strcmp(argv[i], "--wav") && i + 1 < argc) {
            wav = fopen(argv[++i], "wb");
            if (!wav) {
                fprintf(stderr, "%s: %s\n", argv[i], strerror(errno));
                return 2;
            }
            wav_header(wav, 0);
        } else if (!strcmp(argv[i], "--stream") && i + 1 < argc) {
            stream = fopen(argv[++i], "wb");
            if (!stream) {
                fprintf(stderr, "%s: %s\n", argv[i], strerror(errno));
                return 2;
            }
            const uint8_t version[4] = { STAGE_STREAM_VERSION, 0, 0, 0 };
            streaming = 1;
            stream_packet("JSTR", version, sizeof version);
        } else if (!strcmp(argv[i], "--realtime")) {
            realtime = 1;
        } else if (!strcmp(argv[i], "--listen") && i + 1 < argc) {
            if (listen_open(argv[++i]) != 0) {
                return 2;
            }
            streaming = 1;
        } else if (!strcmp(argv[i], "--input") && i + 1 < argc) {
            if (load_input(argv[++i]) != 0) {
                fprintf(stderr, "jimos-sim: --input needs a 16-bit 44.1 kHz WAV: %s\n", argv[i]);
                return 2;
            }
        } else if (!strcmp(argv[i], "--seed") && i + 1 < argc) {
            seed_name = argv[++i];
        } else if (!strcmp(argv[i], "--store") && i + 1 < argc) {
            store_dir = argv[++i];
        } else if (!strcmp(argv[i], "--update-goldens")) {
            update_goldens = 1;
        } else if (!strcmp(argv[i], "--size") && i + 1 < argc) {
            int w, h;
            if (sscanf(argv[++i], "%dx%d", &w, &h) != 2 || w < 64 || h < 64 || w > MAX_W || h > MAX_H) {
                fprintf(stderr, "--size WxH, at most %dx%d (the OP-1's panels: 320x160, 400x200)\n", MAX_W, MAX_H);
                return 2;
            }
            screen_w = w;
            screen_h = h;
            safe = (jim_rect){ 0, 0, w, h };
        } else if (!strcmp(argv[i], "--safe") && i + 1 < argc) {
            if (sscanf(argv[++i], "%d,%d,%d,%d", &safe.x0, &safe.y0, &safe.x1, &safe.y1) != 4) {
                fprintf(stderr, "--safe X0,Y0,X1,Y1 (exclusive ends), for example 0,0,317,147\n");
                return 2;
            }
        } else {
            fprintf(stderr, "usage: jimos-sim [--script FILE] [--json] [--size WxH] [--safe X0,Y0,X1,Y1] "
                            "[--update-goldens]\n");
            return 2;
        }
    }
    FILE *in = stdin;
    if (script) {
        in = fopen(script, "r");
        if (!in) {
            fprintf(stderr, "%s: %s\n", script, strerror(errno));
            return 2;
        }
        script_name = script;
        const char *slash = strrchr(script, '/');
        if (slash && (size_t)(slash - script + 1) < sizeof script_dir) {
            memcpy(script_dir, script, (size_t)(slash - script + 1));
        }
    }
    /* The slot graph (ADR 0008): memory for effects added at run time (fast, as L1 on the unit, and slow), and the
     * effects the browser offers. */
    /* The unit's regions (docs/memory.md), so the simulator places modules as it does: fast, L1 banks A2, B and A; big,
     * .slow less the storage's index and queue, and the 24 MB after the code (E414). */
    /* On 32 bytes, as the unit's are: a region is trimmed to that, and the tape's share is all of `below_code`. */
    static _Alignas(32) uint64_t fast_memory[4096 / 8];
    static _Alignas(32) uint64_t slow_memory[(0x013F0000u - (1536u << 10) - (3u << 20)) / 8];
    jim_os_memory(fast_memory, sizeof fast_memory, slow_memory, sizeof slow_memory);
    static _Alignas(32) uint64_t fast_b[5120 / 8], fast_a[6144 / 8];
    jim_os_memory_fast_more(fast_b, sizeof fast_b);
    jim_os_memory_fast_more(fast_a, sizeof fast_a);
    static _Alignas(32) uint64_t below_code[(24u << 20) / 8];
    jim_os_memory_big_more(below_code, sizeof below_code);
    static uint64_t idle_scratch[16384 / 8]; /* E101: as the unit's strip buffer */
    jim_os_idle_scratch(idle_scratch, sizeof idle_scratch);
    /* ADR 0018: "boot" lines first in a script: how the session starts */
    char line[1024];
    long body = 0;
    while (in != stdin && fgets(line, sizeof line, in)) {
        char *t = line + strspn(line, " \t");
        if (*t == '#' || *t == '\n' || *t == '\r' || !*t) {
            line_number++;
            body = ftell(in);
            continue;
        }
        char what[64] = "", value[256] = "";
        if (sscanf(t, "boot %63s %255s", what, value) != 2) {
            break;
        }
        line_number++;
        body = ftell(in);
        if (strcmp(what, "seed")) {
            fprintf(stderr, "%s:%d: boot seed NAME|none, not 'boot %s'\n", script_name, line_number, what);
            return 2;
        }
        seed_name = strdup(value);
    }
    if (in != stdin) {
        fseek(in, body, SEEK_SET);
    }
    if (jim_sim_store_open(store_dir)) { /* ADR 0009: an empty store each session, unless --store */
        fprintf(stderr, "jimos-sim: can't open the store\n");
        return 2;
    }
    /* ADR 0018: no module is linked in: the build's bundled set, seeded into the store's modules folder and read from
     * there; the core fills each fixed place with the module the saved setup names, else the first of its kind's
     * list, by name (no module named: ADR 0018) */
    jim_os_module_host(open_library);
    if (use_seed(seed_name) != 0) {
        fprintf(stderr, "jimos-sim: no bundled set seed%s%s.bin beside jimos-sim (--seed none: no modules)\n",
                seed_name ? "-" : "", seed_name ? seed_name : "");
        return 2;
    }
    static uint64_t audio_scratch[1024 / 8]; /* as the unit's */
    jim_os_audio_scratch(audio_scratch, sizeof audio_scratch);
    jim_os_module_start_now(); /* the store is ready at once: seeded and read before the first frame */
    jim_os_start(screen_w, screen_h, safe, now_ms);
    watch_modules(); /* what the watched folder holds already is there for the session's first command (E322) */
    if (realtime) { /* the rest of the script, or stdin, as a live source (issue #107) */
        if (in != stdin) {
            fflush(in);
        }
        const int done = live(in);
        if (stream) {
            fclose(stream);
        }
        if (wav) {
            wav_header(wav, wav_frames);
            fclose(wav);
        }
        return done;
    }
    while (fgets(line, sizeof line, in)) {
        line_number++;
        run_line(line);
    }
    if (in != stdin) {
        fclose(in);
    }
    if (stream) {
        fclose(stream);
    }
    if (wav) {
        wav_header(wav, wav_frames);
        fclose(wav);
    }
    if (failures) {
        fprintf(stdout, "%s: %d expectation%s failed\n", script_name, failures, failures == 1 ? "" : "s");
        return 1;
    }
    return 0;
}
