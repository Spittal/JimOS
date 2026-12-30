/*
 * The hardware layer: what the JimOS core needs from a platform, and what it
 * tells a platform. The core and modules reach hardware only through here, so
 * the same core runs on the device (platform/op1), in the simulator
 * (platform/sim) and in tests. issue #29.
 *
 * Direction of calls:
 *   platform -> core: jim/os.h (start, input events, time).
 *   core -> platform: the jim_hal_* functions below, which every platform
 *   implements.
 *
 * Safety (SAFETY.md): the guarded drivers (I2C, panel, any NAND code) stay
 * inside platform/op1, behind these functions. Nothing here can name a
 * register.
 */
#ifndef JIM_HAL_H
#define JIM_HAL_H

#include <stdint.h>

#include "jim/gfx.h"
#include "jim/input.h"

#ifndef JIM_LOG_LEVEL_DEFINED /* also in jim/module.h, for a module's log (the same definition) */
#define JIM_LOG_LEVEL_DEFINED
typedef enum jim_log_level {
    JIM_LOG_DEBUG,
    JIM_LOG_INFO,
    JIM_LOG_WARN,
    JIM_LOG_ERROR,
} jim_log_level;
#endif

/* The scene changed: draw it with jim_os_draw (jim/os.h) into the platform's canvases and show it. The platform
 * chooses how: the simulator in one pass into one canvas, the device strip by strip in fast memory (E41, E89).
 * Returns how long it took in microseconds, or 0 if the platform doesn't measure it: the core paces its frames by
 * it (E89). */
uint32_t jim_hal_present(void);
/* The screen's refreshes (issue #31, E179): how many since start, and `period_us` the time of one. A frame
 * presented now is shown from the next refresh on, whole. Period 0: the platform has no refresh to lock to (the core
 * then paces by its own clock). */
uint32_t jim_hal_refreshes(uint32_t *period_us);

/* One log line, without a newline. `module` names the part of JimOS that wrote it ("os", "ui", a module id).
 * Platforms keep or send it (simulator: stdout; device: a ring buffer read over USB). Must not block. */
void jim_hal_log(jim_log_level level, const char *module, const char *text);

/* The battery's charge in percent (0-100), or -1 when the platform has no estimate (yet, or the simulator until a
 * "battery" command), or JIM_HAL_NO_BATTERY on a platform with no battery at all (the power service is then null:
 * ADR 0020). The device's is an estimate (platform/op1/src/gauge.h, E67). Must not block. */
#define JIM_HAL_NO_BATTERY (-2)
int jim_hal_battery_percent(void);
/* M7: the unit's motion, the accelerometer's last reading in milli-g (x, y, z): 0, or -1 when the platform has none
 * (the simulator until a "tilt" command). Main loop only; asking keeps the readings coming (on the OP-1 every 100 ms
 * while asked, E79, E92), so the core asks only while a placed module was given them (the capability "motion"). */
int jim_hal_motion(int16_t mg[3]);
/* 1 if the battery is charging now, 0 if not, -1 if the platform can't tell (E70). */
int jim_hal_battery_charging(void);
/* E483: the battery's charge as the platform's gauge counts it, for the power service. 0, or -1: no gauge, or nothing
 * known yet. Main loop; must not block. */
typedef struct jim_hal_battery {
    int32_t charge_mah;   /* what it holds now (an estimate, as the percent) */
    int32_t capacity_mah; /* what it holds full */
    int32_t current_ma;   /* into it (charging) or, negative, out of it, over the last minute or so */
} jim_hal_battery;
int jim_hal_battery_charge(jim_hal_battery *out);
/* 1 if the battery is about to run out (M3.21, E83: on the OP-1 the gauge's VBAT alert, below 3.0 V, twice in a row
 * while not charging), else 0. */
int jim_hal_battery_low(void);
/* Power on the USB cable (E277): JIM_HAL_USB_POWER if the cable carries power, whatever is at its other end (on the
 * OP-1 the USB controller's own reading of the cable's power wire), with JIM_HAL_USB_COMPUTER if a computer is talking
 * on it (its USB traffic; a computer asleep is silent). 0: no power on the cable. -1: the platform can't tell (the
 * core then goes by the charging alone). Main loop; must not block. */
#define JIM_HAL_USB_POWER 1
#define JIM_HAL_USB_COMPUTER 2
int jim_hal_usb_power(void);
/* The date and the time of day from the platform's real-time clock (E82, E245). `set`: 1 if the clock was set at some
 * time, 0 if it only counts from its reset (the date then means nothing). 0, or -1: no clock here. Main loop; must
 * not block. */
typedef struct jim_hal_datetime {
    uint16_t year;      /* 2026 */
    uint8_t month, day; /* 1-12, 1-31 */
    uint8_t hour, minute, second;
    uint8_t set;
} jim_hal_datetime;
int jim_hal_clock(jim_hal_datetime *out);
/* E278: the clock set to `to` (the date and the time of day now; its `set` is ignored), when the owner asks: the
 * `time-set` service's request or `jimos clock set`, never as a side effect (SAFETY.md S11). It is a request: a
 * real-time clock takes a new time on its own tick, so the platform carries it out over later main-loop passes (on the
 * OP-1 within two seconds, the time kept right meanwhile) and jim_hal_clock reads the old time until it has landed.
 *   to != null   JIM_CLOCK_SET_ACCEPTED: taken, landing; JIM_CLOCK_SET_PENDING: an earlier one is still landing, this
 *                one wasn't taken (ask again); JIM_CLOCK_SET_FAILED: no clock here, or not a time it can hold
 *                (jim/date.h's jim_date_pack: a real date, 2011-01-01 to 2099-09-18).
 *   to == null   the last one asked: PENDING while it lands, ACCEPTED once the clock has it (or none was asked), FAILED
 *                if it didn't land.
 * Main loop only; never blocks. */
enum { JIM_CLOCK_SET_FAILED = -1, JIM_CLOCK_SET_ACCEPTED = 0, JIM_CLOCK_SET_PENDING = 1 };
int jim_hal_clock_set(const jim_hal_datetime *to);
/* The volume knob's position, 0 (fully down) to 1000 (fully up), or -1 if the platform reads none (E247). What the
 * knob does to the sound is the platform's. Main loop; must not block. */
int jim_hal_volume(void);
/* Sound in's source (M3.19, E81): the built-in mic, the line input jack, or (M7, E186) a computer's sound over USB
 * audio. 0 if the platform switched to it, -1 if it has no such input. The input reaches the core through
 * jim_os_audio_in (jim/os.h). */
/* E212: and the FM radio, through the line input (on the OP-1 the receiver and the jack share the codec's line input:
 * selecting one powers the receiver up or down). Main loop. */
typedef enum { JIM_SOUND_IN_MIC, JIM_SOUND_IN_LINE, JIM_SOUND_IN_USB, JIM_SOUND_IN_RADIO } jim_sound_in;
int jim_hal_sound_in_select(jim_sound_in source);
/* E212: the FM receiver. Tune to `freq` in 10 kHz (6400..10800), or seek the next station up (up != 0) or down: 0, or
 * -1 if the platform has none (or the frequency is out of range). Both are requests: the status says when they are
 * done. The status: the frequency (10 kHz), the signal (RSSI, dBuV), its SNR (dB) and busy (powering up, tuning,
 * seeking): 0, or -1 if there is no receiver. Main loop only; none of them blocks. */
#define JIM_RADIO_FREQ_MIN 6400u  /* the band a receiver tunes: 64.00 MHz, in 10 kHz */
#define JIM_RADIO_FREQ_MAX 10800u /* to 108.00 MHz */
int jim_hal_radio_tune(uint16_t freq);
int jim_hal_radio_seek(int up);
int jim_hal_radio_status(uint16_t *freq, uint8_t *rssi, uint8_t *snr, uint8_t *busy);
/* Issue #66: the receiver's FM de-emphasis, 50 or 75 microseconds (the region's): taken at its next step if powered,
 * and kept for every power-up after. 0, or -1 if the platform has no receiver or `us` is neither. Main loop only. */
int jim_hal_radio_deemphasis(unsigned us);
/* M7 (E198): the audio jacks holding a cable now, JIM_JACK_IN | JIM_JACK_OUT, or -1 when the platform can't tell (the
 * simulator until a "jack" command). Main loop only; must not block. */
#define JIM_JACK_IN 1
#define JIM_JACK_OUT 2
int jim_hal_jacks(void);
/* M7 (E198, ADR 0017): the built-in speaker on (1) or off (0), as the core decides (off while a cable is in the
 * output jack). 0, or -1 if the platform has no speaker to switch. Main loop only. */
int jim_hal_speaker(int on);
/* M7 (E187), issue #124: what a computer hears from the unit over USB audio: the master (as the album records it,
 * before the volume knob) or what a module sends (the buffers the platform gave jim_os_audio_usb), told as it is
 * chosen; the sound itself comes through jim_hal_usb_audio. 0, or -1 if the platform has no USB audio. Main loop. */
typedef enum { JIM_USB_OUT_MASTER, JIM_USB_OUT_MODULE } jim_usb_out;
int jim_hal_usb_out(jim_usb_out what);
/* Issue #125: what a computer hears over USB audio, a chunk at a time: `pairs` stereo pairs (streams[2p] the left,
 * streams[2p + 1] the right, Q31), `frames` long. The core calls it from the audio path at the end of every chunk it
 * renders, in order and with none missed, so the chunks put together are the stream: the master's one pair, or the
 * chosen module's pairs (jim_os_audio_usb's buffers, which the next chunk writes over). Pairs past `pairs` are silent.
 * The core gives a default that does nothing (weak), for a platform without USB audio. Must be cheap. */
void jim_hal_usb_audio(const int32_t *const *streams, uint32_t pairs, uint32_t frames);
/* M7: the input's gain in half-dB steps (-48 to +80: -24 to +40 dB), for whichever source is in (kept across a source
 * change), applied before the core hears the input: on the OP-1 the codec's analog stage as near as it goes (the line
 * PGA, the mic's boost), the rest digitally. The gain applied, or -1 (a write failed). Main loop. */
int jim_hal_input_gain(int32_t half_db);

/* The slot graph (ADR 0008). A free-running cycle counter, read from the audio path (cheap, never blocking; on the
 * unit in L1), and its rate in counts a second: 0 where the platform has none (the core's CPU meters then read 0). */
uint32_t jim_hal_cycles(void);
uint32_t jim_hal_cycles_hz(void);
/* E343: called by the core between two modules' process() (from the render and wherever else process() is called):
 * the platform may serve here what can't wait for the render's end. The unit serves USB's start of frame when its
 * interrupt waits behind a long render (the isochronous endpoints hold 2 ms). The core gives a default that does
 * nothing (weak), so a platform without such work needn't define it. Must be cheap: it runs for every module. */
void jim_hal_audio_between(void);
/* Zeroes `bytes` at `p` (both multiples of 32 apart from p's alignment, which is 32): module state and big memory the
 * core gives a module. The platform does it its own way: on the unit, memory DMA, since the core's own writes to SDRAM
 * starve the panel's video (E40, E63). Main loop only; returns when done. */
void jim_hal_clear(void *p, uint32_t bytes);

/* Storage (ADR 0011): one filesystem, paths from its root, '/'-separated, no leading slash ("samples/kick.wav"; "" the
 * root). Main loop only. On the unit, the NAND's YAFFS2 (blocks 132-4095): writes are queued and land a page a
 * main-loop pass, and reads see the queue. The simulator keeps files in a directory each session starts empty. */
/* The `index`-th entry of `dir` in name order (bytes): its name (cut to name_max), its size, whether it is a
 * directory. 0, or -1 past the end (or no such directory). */
int jim_hal_store_list(const char *dir, uint32_t index, char *name, uint32_t name_max, uint32_t *bytes, int *is_dir);
/* Up to `max` bytes of a file from `offset`: bytes read (0 at the end). Synchronous: on the unit about 1.5 us a byte
 * (E120), so a caller bounds `max`. */
int32_t jim_hal_store_read(const char *path, uint32_t offset, void *buf, uint32_t max); /* -1 none, -2 not ready */
/* A whole file, `head` then `body` (either may be empty; a WAV: its header, then the samples where they are), its
 * directories made: afterwards the old one or the new, never half. */
int jim_hal_store_write(const char *path, const void *head, uint32_t head_bytes, const void *body,
                        uint32_t body_bytes); /* atomic; queued; 0, or -1 (no room, or a protected file) */
/* E306: the same whole file handed over a part a call, for a caller that must not hold the main loop for a big copy
 * (on the unit a 128 KB copy into the queue took 9 ms beside a recording). One at a time. Atomic as
 * jim_hal_store_write: afterwards the old file or the new, and what is asked after `begin` is written after it.
 *   begin  0: taken, `bytes` long (give them all, or abort), or -1 as jim_hal_store_write (or one is already open);
 *          a file of 0 bytes is whole at once;
 *   part   offered the next `bytes`: how many it took (copied before it returns; the platform's own step, the unit's
 *          8 KB a call, half a millisecond), or -1 failed (dropped). Once all are taken the file is queued: read as
 *          the new one from then on, the old one until then;
 *   abort  dropped: nothing of it is written, the old file stays. */
int jim_hal_store_write_begin(const char *path, uint32_t bytes);
int32_t jim_hal_store_write_part(const void *data, uint32_t bytes);
void jim_hal_store_write_abort(void);
int jim_hal_store_remove(const char *path);    /* a file, or an empty directory; -1 none or protected */
int jim_hal_store_protected(const char *path); /* 1: the system needs it (TE-BOOT's files): never removed */

/* A file written while it grows (the album as it records), `head_bytes` of header (written last, when its sizes are
 * known) then its body. One at a time. Main loop only; each call short.
 *   begin   a handle (0 or more), or -1: no streaming here (or one already open): write the file whole at the end.
 *   stream  the body's next bytes, as many as the platform takes now (copied before it returns; a few pages at most):
 *           the count taken (0: call again later), or -1 (no room, or a fault: take no more; `end` still closes the
 *           file as far as it was written, or fails and the old file stays).
 *   end     every pass until it returns 0 (done) or -1 (failed): the header, then the file whole. Until then the
 *           file read is the old one (or none); after, the new. */
int jim_hal_store_stream_begin(const char *path, uint32_t head_bytes);
int32_t jim_hal_store_stream(int handle, const void *data, uint32_t bytes);
int jim_hal_store_stream_end(int handle, const void *head);
/* E362: the file being streamed dropped, nothing of it written: the old file stays (the album's rename, left for a new
 * recording or a newer name). */
void jim_hal_store_stream_abort(int handle);

/* What the storage holds, in bytes. Cheap (what the platform already knows). What the space holds is the core's to work
 * out by walking the files. */
typedef struct jim_storage_info {
    uint32_t total_bytes, free_bytes, bad_bytes, reserve_bytes; /* reserve: kept free, part of free */
    int ready;     /* the drive is mounted */
    int simulated; /* the simulator's directory */
    uint32_t changes; /* E139: counts changes to the files' names (made, removed, replaced): a listing kept by the core
                       * (the sample library's) stays good while it stays the same */
} jim_storage_info;
int jim_hal_storage_info(jim_storage_info *out); /* 0, or -1: no storage */

/* Disk mode (issue #53): the storage's files on a computer over USB, as a disk (FAT); the computer's
 * changes are applied when it ejects the disk, or when disk mode is left. While it is anything but off, the storage's
 * writes are refused (the computer has the files); reads go on. Main loop only. */
enum { JIM_DISK_MODE_OFF, JIM_DISK_MODE_STARTING, JIM_DISK_MODE_ON, JIM_DISK_MODE_SAVING, JIM_DISK_MODE_FAILED };
typedef struct jim_disk_info {
    int state;      /* JIM_DISK_MODE_*: FAILED: it couldn't start (off again at jim_hal_disk_mode(0)) */
    int connected;  /* the computer has configured the disk */
    int ejected;    /* the computer ejected it */
    uint32_t read_kb, written_kb, room_kb; /* room: what the computer may add */
    uint32_t done, todo;                   /* saving: files written of those to write */
    uint32_t errors;                       /* changes that couldn't be applied (after saving: the last session's) */
} jim_disk_info;
/* 1: start (0, or -1: no disk mode here, or the storage not ready, or a file being recorded). 0: leave (ON: the
 * computer is disconnected, then its changes saved: SAVING until OFF). */
int jim_hal_disk_mode(int on);
void jim_hal_disk_info(jim_disk_info *out);

#endif
