/*
 * The hardware layer: what the JimOS core needs from a platform, and what it
 * tells a platform. The core and modules reach hardware only through here, so
 * the same core runs on the device (platform/op1), in the simulator
 * (platform/sim) and in tests. docs/plans/developer-experience.md.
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

typedef enum jim_log_level {
    JIM_LOG_DEBUG,
    JIM_LOG_INFO,
    JIM_LOG_WARN,
    JIM_LOG_ERROR,
} jim_log_level;

/* The scene changed: draw it with jim_os_draw (jim/os.h) into the platform's canvases and show it. The platform
 * chooses how: the simulator in one pass into one canvas, the device strip by strip in fast memory (E41, E89).
 * Returns how long it took in microseconds, or 0 if the platform doesn't measure it: the core paces its frames by
 * it (E89). */
uint32_t jim_hal_present(void);
/* Only part of the scene changed, inside `area` (screen coordinates): the platform may redraw just that much
 * (E68: the device redraws the tiles it touches, the simulator the rectangle). Everything outside it must look
 * as it did at the last present. Returns its time, as jim_hal_present. */
uint32_t jim_hal_present_area(jim_rect area);

/* One log line, without a newline. `module` names the part of JimOS that wrote it ("os", "ui", a module id).
 * Platforms keep or send it (simulator: stdout; device: a ring buffer read over USB). Must not block. */
void jim_hal_log(jim_log_level level, const char *module, const char *text);

/* The battery's charge in percent (0-100), or -1 when the platform has no estimate (the simulator). The device's is
 * an estimate (platform/op1/src/gauge.h, E67). Must not block. */
int jim_hal_battery_percent(void);
/* M7: the unit's motion, the accelerometer's last reading in milli-g (x, y, z): 0, or -1 when the platform has none
 * (the simulator until a "tilt" command). Main loop only; asking keeps the readings coming (on the OP-1 every 100 ms
 * while asked, E79, E92), so the core asks only while a module wants them (JIM_FLAG_MOTION). */
int jim_hal_motion(int16_t mg[3]);
/* 1 if the battery is charging now, 0 if not, -1 if the platform can't tell (E70). */
int jim_hal_battery_charging(void);
/* 1 if the battery is about to run out (M3.21, E83: on the OP-1 the gauge's VBAT alert, below 3.0 V, twice in a row
 * while not charging), else 0. */
int jim_hal_battery_low(void);
/* Sound in's source (M3.19, E81): the built-in mic or the line input jack. 0 if the platform switched to it, -1 if
 * it has no such input. The input reaches the core through jim_os_audio_in (jim/os.h). */
typedef enum { JIM_SOUND_IN_MIC, JIM_SOUND_IN_LINE } jim_sound_in;
int jim_hal_sound_in_select(jim_sound_in source);
/* M7: the input's gain in half-dB steps (-48 to +80: -24 to +40 dB), for whichever source is in (kept across a source
 * change), applied before the core hears the input: on the OP-1 the codec's analog stage as near as it goes (the line
 * PGA, the mic's boost), the rest digitally. The gain applied, or -1 (a write failed). Main loop. */
int jim_hal_input_gain(int32_t half_db);

/* The slot graph (ADR 0008). A free-running cycle counter, read from the audio path (cheap, never blocking; on the
 * unit in L1), and its rate in counts a second: 0 where the platform has none (the core's CPU meters then read 0). */
uint32_t jim_hal_cycles(void);
uint32_t jim_hal_cycles_hz(void);
/* Zeroes `bytes` at `p` (both multiples of 32 apart from p's alignment, which is 32): module state and big memory the
 * core gives a module. The platform does it its own way: on the unit, memory DMA, since the core's own writes to SDRAM
 * starve the panel's video (E40, E63). Main loop only; returns when done. */
void jim_hal_clear(void *p, uint32_t bytes);

/* Storage (ADR 0009): whole files by path, '/'-separated ("samples/sample 01.wav"), checked by the core
 * (core/os/src/store.c) before they get here. Main loop only; each call may take milliseconds. The simulator keeps
 * files in a directory each session starts empty; the unit keeps them in SDRAM until its NAND storage is reviewed
 * (SAFETY.md S3), so they are gone at restart. */
/* The `index`-th entry of `dir` in name order: its name, its size; 0, or -1 past the end (or no such dir). */
int jim_hal_store_list(const char *dir, uint32_t index, char *name, uint32_t name_max, uint32_t *bytes);
/* Up to `max` bytes from `offset` of a file: bytes read, or -1 if there is no such file, or -2 if the storage isn't
 * ready yet (M7: the stock area mounting at start; ask again later). A big file gives a few pages a call (ADR 0010). */
int32_t jim_hal_store_read(const char *path, uint32_t offset, void *buf, uint32_t max);
/* A whole file, `head` then `body` (either may be empty), atomically: afterwards the old one or the new one, never
 * half; its directories made. 0, or -1. (A WAV: its header, then the samples where they are.) */
int jim_hal_store_write(const char *path, const void *head, uint32_t head_bytes, const void *body,
                        uint32_t body_bytes);
/* 0, or -1 if there was none. */
int jim_hal_store_remove(const char *path);

/* M7 (the owner, 2026-12-03: the album saved as it records, ADR 0010): a file written while it grows, `head_bytes`
 * of header (written last, when its sizes are known) then its body. One at a time. Main loop only; each call short.
 *   begin   a handle (0 or more), or -1: no streaming here (or one already open): write the file whole at the end.
 *   stream  every main-loop pass while it grows: the body so far is the first `body_bytes` at `body`, which stay
 *           where they are, unchanged, until the end; the platform writes some of what it hasn't yet. 0, or -1
 *           (failed: the stream is gone; the old file, if any, stays).
 *   end     every pass until it returns 0 (done) or -1 (failed): the rest of the body, then the header. Until then
 *           the file read is the old one (or none); after, the new. */
int jim_hal_store_stream_begin(const char *path, uint32_t head_bytes);
int jim_hal_store_stream(int handle, const void *body, uint32_t body_bytes);
int jim_hal_store_stream_end(int handle, const void *head, const void *body, uint32_t body_bytes);

#endif
