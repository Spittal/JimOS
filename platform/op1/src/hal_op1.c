/*
 * jim/hal.h on the OP-1. The core draws into a landscape canvas in SDRAM;
 * presenting copies it into the panel's rotated frame (op1_display.h), which
 * the panel shows (the Samsung panel's video streams it continuously).
 *
 * The log (E37): lines "[   s.mmm] level module: text", as the simulator
 * prints them, into a 64 KB ring in SDRAM (16 KB until E77), read over USB with vendor
 * request 3 (`jimos log`). The ring is not cleared at start when it is
 * intact (its magic and position make sense), so a restart without power
 * loss (the watchdog, `jimos run`) keeps the lines before it: each start
 * adds a "boot N" line.
 *
 * Request 3: the position to read from is value | index << 16 (bytes since the
 * log began). The reply is the position its data starts at (4 bytes, little
 * endian), then up to 60 bytes of log. The start is later than asked when
 * the ring overwrote those bytes, and earlier than asked when the device
 * restarted with a new log (the host's position is ahead of the log's end):
 * then it starts at the oldest byte kept.
 *
 * Request 7 (M3.5, E64): the screen as shown, for `jimos screenshot --target device`. The position is value |
 * index << 16. 0xFFFFFFFF: the screen's width and height (two 16-bit words, little endian). Otherwise the byte
 * offset into the screen column by column (column x, then its rows top to bottom, RGB565 little endian): the reply
 * is up to 64 bytes from there, never past the column's end. A column is one stored line of the panel's rotated
 * frame, so each reply reads contiguous SDRAM, 16 words: no run of scattered reads to starve the video (E40). The
 * frame is read while it may be redrawn: a shot taken while the screen changes can mix two frames.
 */
#include "hal_op1.h"
#include "bulk.h"
#include "keys.h"
#include "jim/platform/op1_cache.h"
#include "jim/platform/op1_cycles.h"
#include "jim/platform/op1_twi.h"
#include "jim/platform/op1_audio.h"
#include "jim/platform/op1_usb.h"
#include "jim/platform/op1_codec.h"

#include "jim/os.h"
#include "jim/path.h"
#include "jim/ui.h"
#include "jim/platform/op1_display.h"
#include "jim/platform/op1_panel.h"
#include "accel.h"
#include "gauge.h"
#include "log_ring.h"
#include "radio.h" /* E212: the FM receiver, for the HAL's radio */
#include "rtc.h"    /* E245: the real-time clock, for the HAL's clock */
#include "volume.h" /* E247: the knob's position */

static jim_rgb565 *panel_frame;
static jim_op1_screen panel_screen;
/* E169: two frames on the Samsung path. The changed blocks go into the frame the panel isn't showing, which is then
 * streamed from the panel's next refresh on: no frame is ever shown half drawn. `queued`: the frame the video was last
 * told to stream. `panel_frames[1]` null: one frame, drawn while shown (the other panels). */
static jim_rgb565 *panel_frames[2];
static int queued;
static uint32_t queued_serial, streamed_serial; /* E188: frames queued; the last one streamed */
static uint32_t stream_cycles; /* E188: the main loop's cycles copying frames for the stream, since start */
/* E179: the panel's refresh, measured at start from the video's position: cycles a refresh, the last frame start seen,
 * and the refreshes counted since. 0 cycles: not measured (one frame, or the other panels). */
static uint32_t refresh_cycles, refresh_start, refresh_count;
static uint32_t now_ms;
static uint32_t last_status;
static int copy_failed;

/* In .persist (E45): one log across images run from RAM, at the same address in every image. */
static jim_log_ring ring __attribute__((section(".persist.3log"), aligned(4)));

static void log_put(const char *s)
{
    jim_log_ring_put(&ring, s);
}

static void clear_sums(void);

/* `frame` streamed from the video's next frame on, waited for at most `ms` while the video is at a frame's end. */
static void stream(const jim_rgb565 *frame, uint32_t ms)
{
    const uint32_t t0 = jim_op1_cycles();
    while (jim_op1_panel_stream(frame) == 1 && jim_op1_cycles() - t0 < ms * JIM_OP1_CYCLES_PER_MS) {
    }
}

/* The video's next frame start, waited for (at most 50 ms): the cycle count then, or 0. Reads only. */
static uint32_t next_frame_start(void)
{
    const uint32_t t0 = jim_op1_cycles();
    uint32_t last = jim_op1_panel_lines_left();
    while (jim_op1_cycles() - t0 < 50u * JIM_OP1_CYCLES_PER_MS) {
        const uint32_t now = jim_op1_panel_lines_left();
        if (now > last + 100u) { /* the count went back up: a new frame */
            return jim_op1_cycles();
        }
        last = now;
    }
    return 0;
}

void jim_hal_op1_init(jim_rgb565 *frame, jim_rgb565 *second, jim_op1_screen screen)
{
    jim_ui_set_recording(0); /* E87: nothing on the unit reads the record of what is drawn */
    panel_frame = frame;
    panel_screen = screen;
    panel_frames[0] = frame;
    panel_frames[1] = 0;
    queued = 0;
    clear_sums();
    if (screen.script == 'S' && second) {
        /* E169: the first frame streamed (an image run from RAM may have left the video on its second), and the second
         * made a copy of it: what lies outside the screen's blocks (the lines' unshown ends) is never drawn again */
        stream(frame, 50u);
        if (jim_op1_panel_stream(frame) == 0) {
            const uint32_t *from = (const uint32_t *)frame;
            uint32_t *to = (uint32_t *)second;
            for (uint32_t i = 0; i < JIM_OP1_DISPLAY_MAX_PIXELS / 2u; i++) {
                to[i] = from[i];
            }
            panel_frames[1] = second;
            /* E179: a refresh measured, frame start to frame start, for the frame clock to lock to */
            const uint32_t a = next_frame_start(), b = a ? next_frame_start() : 0;
            if (b && b - a > 5u * JIM_OP1_CYCLES_PER_MS && b - a < 50u * JIM_OP1_CYCLES_PER_MS) {
                refresh_cycles = b - a;
                refresh_start = b;
                refresh_count = 0;
            }
        }
    }
    char number[12];
    jim_decimal(number, (int32_t)jim_log_ring_boot(&ring));
    log_put("--- boot ");
    log_put(number);
    log_put(" ---\n");
    if (refresh_cycles) { /* E179 */
        char line[40];
        jim_str_copy(line, sizeof line, "refresh us ");
        jim_decimal(number, (int32_t)(refresh_cycles / 400u));
        jim_str_append(line, sizeof line, number);
        jim_hal_log(JIM_LOG_INFO, "display", line);
    }
}

void jim_hal_op1_set_time(uint32_t ms)
{
    now_ms = ms;
}

/* E89, E164: the frame is drawn once into a list (draw() runs once), and the list is played into a strip at a time,
 * the screen's width and STRIP rows, in L1 data (E41: drawing never touches SDRAM; memory DMA, which yields to the
 * panel's video DMA, moves the pixels into the frame). Each BLOCK-wide part of a strip is copied only when its pixels
 * changed since the copy before: a checksum a block. */
#define STRIP 20
#define BLOCK 32
#define STRIP_W 400 /* the widest screen: 'D' (op1emu's default panel) 400 x 200; the unit's is 320 x 160 */
#define STRIP_ROWS_MAX 200
#define STRIPS ((STRIP_ROWS_MAX + STRIP - 1) / STRIP)
#define BLOCKS ((STRIP_W + BLOCK - 1) / BLOCK)
static jim_rgb565 strip[STRIP_W * STRIP] __attribute__((section(".l1b_hi"), aligned(4)));

void *jim_hal_op1_idle_scratch(uint32_t *bytes)
{
    /* E101: only present() draws into it; modules' idle() runs before, never during. E168: 2 KB less than it holds,
     * so a loop's pointer stepped one row past what it was given stays inside L1 bank B (anomaly 05000245) */
    *bytes = sizeof strip - 2048u;
    return strip;
}
/* Each frame's blocks' checksums as last copied, and 1 where the frame holds the block as `sums` says (E169: two
 * frames, each a frame behind the other). In SDRAM, cached (L1 bank A has 1.3 KB left); not zeroed there: cleared by
 * jim_hal_op1_init. */
static uint32_t sums[2][STRIPS][BLOCKS] __attribute__((section(".sdram")));
static uint8_t copied[2][STRIPS][BLOCKS] __attribute__((section(".sdram")));

static int list_at, list_shown; /* E199: below */
/* E201: 1 where the shown frame's strip was its list's the same as the frame before it's (jim_list_band_same): the
 * frame drawn into now (the one before the shown one, with two) holds that strip's pixels already */
static uint8_t strip_kept[STRIPS];

static void clear_sums(void)
{
    list_shown = 0; /* the frames' pixels no longer known to be a list's */
    for (int s = 0; s < STRIPS; s++) {
        strip_kept[s] = 0;
    }
    for (int f = 0; f < 2; f++) {
        for (int y = 0; y < STRIPS; y++) {
            for (int x = 0; x < BLOCKS; x++) {
                copied[f][y][x] = 0;
            }
        }
    }
}
static uint32_t present_max; /* E68: the slowest present since the last report, in cycles */
static uint32_t draw_cycles, draw_at_max; /* E87: drawing's share of a present (the rest: the tiles' copies) */
static uint32_t blocks_copied, blocks_at_max; /* E89: blocks copied by a present, of BLOCKS a strip */
/* E160: every present since the last report: how many, their time, drawing's share, blocks, and the gaps between
 * them (from one present's start to the next's) */
typedef struct {
    uint32_t n, present, draw, record, play, sums, copies, words, blocks, last, gap_min, gap_max, gap_sum, gaps, swap_wait, swap_late, keys;
    uint32_t same; /* E199: presents whose list was the shown frame's: not played */
    uint32_t kept; /* E201: strips whose calls were the last two frames' (jim_list_band_same): not played */
} frame_stats;
static frame_stats frames;

/* E164: the scene drawn once a present, written down as a list of its drawing calls (in SDRAM, read through the data
 * cache), then played into each strip in L1: a module's draw() is called once a frame and never sees the strips. The
 * tape's page: 329 calls, 4.7 KB. A list that overflows: the scene drawn into each strip, as before. */
static uint16_t list_words[2][32768] __attribute__((section(".sdram"), aligned(32))); /* E170: Gears' runs, 13 K */
/* E199: two lists, this present's and the shown frame's. A present whose list is word for word the one the panel
 * shows (list_shown: played, every block copied) has nothing new to show: it isn't played, checked or swapped. On the
 * unit a module animating while still (Gears with its voices on but silent, its sparks or a turned part's name gone)
 * was played into the strips 42 times a second for nothing: 13 of its 21 ms. */
static jim_list lists[2] __attribute__((section(".sdram")));
/* E201: each list's calls by the strips they touch (jim_list_bands_make), 16 KB each, in the write-back SDRAM */
static jim_list_bands list_bands[2] __attribute__((section(".sdram")));
static uint32_t present_rows(int x0, int y0, int x1, int y1);
static void capture_finish(int frame);

/* E169: the frame to draw into. With two frames, the one not shown: the one queued last must be streaming first (the
 * video takes it at its next refresh), so this waits for that refresh at most, a pass that presents faster than the
 * panel refreshes. Returns the cycles waited. */
static uint32_t back_frame(int *back)
{
    if (!panel_frames[1]) {
        *back = 0;
        return 0;
    }
    const uint32_t t0 = jim_op1_cycles(), bytes = JIM_OP1_DISPLAY_MAX_PIXELS * sizeof(jim_rgb565);
    const uint32_t q = (uint32_t)panel_frames[queued];
    uint32_t at = jim_op1_panel_reading();
    while ((at < q || at >= q + bytes) && jim_op1_cycles() - t0 < 25u * JIM_OP1_CYCLES_PER_MS) {
        at = jim_op1_panel_reading();
    }
    if (at < q || at >= q + bytes) { /* not streaming the queued frame after a refresh and more: follow what it does */
        const uint32_t o = (uint32_t)panel_frames[queued ^ 1];
        queued = at >= o && at < o + bytes ? queued ^ 1 : queued;
        frames.swap_late++;
    }
    *back = queued ^ 1;
    capture_finish(*back); /* E188: the stream's copy of it done before it is drawn into */
    return jim_op1_cycles() - t0;
}

static int display_off; /* E76: the panel's supply is off: nothing more to show */

void jim_hal_op1_panel_off(void)
{
    if (display_off) {
        return;
    }
    display_off = 1;
    jim_op1_display_stop();
    /* 0x20 OLATB = 0x00: the panel's supply bits 3 and 5 off, as the stock application at switch-off (E75); the
     * value is TE-BOOT's own (E3). SAFETY.md S8, the owner's approval, 2026-12-01. */
    const jim_twi_status status = jim_op1_twi_write(0x20, 0x15, 0x00);
    jim_hal_log(status == JIM_TWI_OK ? JIM_LOG_INFO : JIM_LOG_WARN, "display",
                status == JIM_TWI_OK ? "panel supply off (standby)" : "panel supply off: write failed");
}

uint32_t jim_hal_present(void)
{
    if (display_off || panel_screen.width > STRIP_W || panel_screen.height > STRIP_ROWS_MAX) {
        return 0;
    }
    return present_rows(0, 0, panel_screen.width, panel_screen.height);
}

/* A block's checksum: FNV-1a over its 32-bit words (two pixels each). E104: it was rotate-by-5-and-add, whose
 * rotations repeat every 32 words, two rows of a block: content moved two rows, or changed in ways that cancel
 * within those classes, summed the same, the block was skipped and the panel kept the old pixels (the help box
 * part-drawn, the EQ's curve missing; 188 of 11316 changed blocks across 14 simulator screens collided). Multiplying
 * each word in mixes every bit and position: none of those collide. */
static uint32_t block_sum(const jim_rgb565 *p, int stride, int w, int h)
{
    uint32_t sum = 0x811C9DC5u;
    for (int y = 0; y < h; y++) {
        const uint32_t *row = (const uint32_t *)(p + y * stride);
        for (int i = 0; i < w / 2; i++) {
            sum = (sum ^ row[i]) * 0x01000193u;
        }
    }
    return sum;
}

/* E387: the block whose copy into frame `back` was started and not yet waited for, and what it becomes once the
 * wait says how it went: the frame holds it (its checksum kept), or doesn't. */
static struct {
    uint8_t on, s, b;
    uint32_t sum;
} copy_pending;
static int copy_settle(int back, int failed) /* 1: it failed */
{
    if (!copy_pending.on) {
        return 0;
    }
    copy_pending.on = 0;
    if (failed) {
        copied[back][copy_pending.s][copy_pending.b] = 0;
        if (!copy_failed) {
            copy_failed = 1;
            jim_hal_log(JIM_LOG_WARN, "display", "memory DMA copy failed");
        }
        return 1;
    }
    sums[back][copy_pending.s][copy_pending.b] = copy_pending.sum;
    copied[back][copy_pending.s][copy_pending.b] = 1;
    blocks_copied++;
    return 0;
}

/* Columns x0..x1 (multiples of BLOCK) of the strips from row y0 (a multiple of STRIP) to row y1. */
static uint32_t present_rows(int x0, int y0, int x1, int y1)
{
    /* Rows the screen's width apart, not STRIP_W (E168): the strip ends 384 bytes before L1 bank B's end, and a row
     * pointer stepped past the last row there is reserved memory, which a load in a predicted-not-taken branch's
     * shadow touches anyway: a false hardware error (anomaly 05000245, NR003768H p. 5). At 320 wide the last step
     * stays inside the strip. */
    const int stride = panel_screen.width;
    /* E40, E41: the core's own SDRAM traffic (a canvas drawn and copied in SDRAM, uncached, the core first in the
     * SDRAM controller's arbitration) made the Samsung panel's continuous video DMA underrun (PPI_STATUS UNDR),
     * and the picture came back shifted. The scene is drawn in L1 and copied by memory DMA. */
    uint32_t t0, t1;
    draw_cycles = 0;
    blocks_copied = 0;
    uint32_t keys_cycles = 0, wait_cycles = 0;
    int back = -1; /* E169: chosen before the first copy, so the list is drawn while the panel finishes its frame */
    t0 = jim_op1_cycles();
    if (frames.last) { /* E160: the gap since the last present began */
        const uint32_t gap = t0 - frames.last;
        frames.gap_min = !frames.gaps || gap < frames.gap_min ? gap : frames.gap_min;
        frames.gap_max = gap > frames.gap_max ? gap : frames.gap_max;
        frames.gap_sum += gap / 400u;
        frames.gaps++;
    }
    frames.last = t0;
    { /* E173: the path filler's cells in L1, the strip's rows unused at this width; 512 bytes kept clear of bank B's
       * end (anomaly 05000245, E168). Lent again each present: idle() may have used the strip. In SDRAM (16 KB, as big
       * as the data cache) fills cost 3.6x the simulator's figure. */
        const uint32_t used = (uint32_t)stride * STRIP * sizeof(jim_rgb565), spare = sizeof strip - used;
        jim_path_scratch(spare > 1536u + 512u ? (uint8_t *)strip + used : 0, spare - 512u);
    }
    jim_list *const list = &lists[list_at];
    int same, fails = 0;
    {
        jim_canvas c = jim_list_canvas(list, list_words[list_at], sizeof list_words[0] / sizeof list_words[0][0],
                                       x1 - x0, y1 - y0);
        c.x0 = x0;
        c.y0 = y0;
        list->clip = (jim_rect){ x0, y0, x1, y1 };
        const uint32_t d0 = jim_op1_cycles();
        jim_os_draw(&c);
        same = list_shown && jim_list_same(list, &lists[list_at ^ 1]); /* E199: the frame shown already */
        if (!same) { /* E201: its calls by strip, to compare each strip with the shown frame's */
            jim_list_bands_make(list, &list_bands[list_at], STRIP, STRIPS);
        }
        draw_cycles += jim_op1_cycles() - d0;
        frames.record += (jim_op1_cycles() - d0) / 400u; /* E170: of drawing, the list written (draw() itself) */
    }
    frames.same += (uint32_t)same;
    /* E201: a strip whose calls are the shown frame's (this list's against it), where the shown frame's were the frame
     * before it's (strip_kept): the frame drawn into holds its pixels already (with two frames it is that frame before,
     * with one the shown one), and its checksums and copies stand: not played, summed or copied. A moving page's still
     * part (the blocks under FWFFT's picture, Gears' bar) costs nothing. */
    uint8_t kept_now[STRIPS] = { 0 };
    int played = 0;
    for (int sy = y0; sy < y1 && !same; sy += STRIP) {
        const int th = y1 - sy < STRIP ? y1 - sy : STRIP;
        const int si = sy / STRIP;
        kept_now[si] = (uint8_t)(list_shown && y0 == 0 &&
                                 jim_list_band_same(list, &list_bands[list_at], &lists[list_at ^ 1],
                                                    &list_bands[list_at ^ 1], si));
        if (kept_now[si] && strip_kept[si]) {
            frames.kept++;
            continue;
        }
        played++;
        jim_rgb565 *const src = strip;
        const jim_canvas c = { strip + x0, x1 - x0, th, stride, x0, sy, 0 };
        uint32_t d0, d1;
        d0 = jim_op1_cycles();
        if (!list->overflow) { /* E389: the strip's calls from the index made above (the walk, if it has no such band) */
            jim_list_play_band(list, &list_bands[list_at], si, &c);
        } else { /* too long a list: the scene itself, as before */
            jim_os_draw(&c);
        }
        d1 = jim_op1_cycles();
        draw_cycles += d1 - d0; /* E87: the scene drawn, against the copies */
        frames.play += (d1 - d0) / 40u; /* E173: tenths of a microsecond */
        jim_keys_sample(); /* a fast flick isn't lost while the screen is drawn (E91); not counted as drawing */
        d0 = jim_op1_cycles();
        keys_cycles += d0 - d1;
        for (int bx = x0; bx < x1; bx += BLOCK) {
            const int bw = x1 - bx < BLOCK ? x1 - bx : BLOCK;
            const int s = sy / STRIP, b = bx / BLOCK;
            const uint32_t s0 = jim_op1_cycles();
            const uint32_t sum = block_sum(src + bx, stride, bw, th);
            frames.sums += jim_op1_cycles() - s0;
            if (back < 0) {
                wait_cycles = back_frame(&back);
            }
            if (copied[back][s][b] && sums[back][s][b] == sum) {
                continue; /* the frame holds these pixels already */
            }
            /* E387: the copy before this one waited for only now: its transfer ran while this block was summed
             * (the sum reads the strip, as the transfer does; neither writes it). */
            const uint32_t c0 = jim_op1_cycles();
            fails |= copy_settle(back, jim_op1_display_copy_finish());
            if (jim_op1_display_copy_start(panel_frames[back], panel_screen, src + bx, stride, bx, sy, bw, th)) {
                (void)jim_op1_display_copy_finish();
                copy_pending.on = 1; /* settled as failed */
                copy_pending.s = (uint8_t)s;
                copy_pending.b = (uint8_t)b;
                fails |= copy_settle(back, 1);
            } else {
                copy_pending.on = 1;
                copy_pending.s = (uint8_t)s;
                copy_pending.b = (uint8_t)b;
                copy_pending.sum = sum;
            }
            frames.copies += jim_op1_cycles() - c0;
        }
        { /* the strip's last copy done before the strip is drawn into again */
            const uint32_t c0 = jim_op1_cycles();
            fails |= copy_settle(back, jim_op1_display_copy_finish());
            frames.copies += jim_op1_cycles() - c0;
        }
    }
    frames.words += list->used;
    jim_path_scratch(0, 0); /* the strip's spare rows are idle()'s again */
    if (!same && !played) {
        same = 1; /* E201: every strip kept (the lists differ only where nothing shows): as E199, the panel keeps its frame */
    }
    if (!same) { /* E199: this list is now the shown frame's, if every block of it went into the frame */
        list_shown = !list->overflow && !fails;
        list_at ^= 1;
        for (int s = 0; s < STRIPS; s++) { /* E201: the frame now shown, strip by strip, the same as the one before */
            strip_kept[s] = (uint8_t)(list_shown && kept_now[s]);
        }
    }
    if (same) {
        /* E199: nothing new: the panel keeps the frame it shows */
    } else if (panel_frames[1] && back >= 0) { /* E169: shown whole from the panel's next refresh */
        stream(panel_frames[back], 2u);
        queued = back;
        queued_serial++; /* E188: a new whole frame for the screen stream */
        jim_hal_op1_screen_stream(); /* E190: its copy started now, not at the next pass: a whole frame's time */
    } else {
        jim_op1_display_show(panel_frame, panel_screen);
    }
    t1 = jim_op1_cycles();
    t1 -= keys_cycles + wait_cycles; /* the wait isn't drawing's cost: the frame clock paces by that */
    frames.swap_wait += wait_cycles / 400u;
    frames.keys += keys_cycles / 400u;
    frames.n++;
    frames.present += (t1 - t0) / 400u;
    frames.draw += draw_cycles / 400u;
    frames.blocks += blocks_copied;
    if (t1 - t0 > present_max) {
        draw_at_max = draw_cycles;
        blocks_at_max = blocks_copied;
        present_max = t1 - t0;
    }
    const uint32_t status = jim_op1_display_status();
    /* The PPI's and the DMA's flags, when the PPI's change (E40; E68: the DMA's half toggles every frame, and the
     * screensaver presents 25 times a second). */
    if ((status ^ last_status) & 0xFFFFu) {
        char line[40], hex[10];
        jim_str_copy(line, sizeof line, "PPI/DMA status ");
        jim_hex(hex, status, 8);
        jim_str_append(line, sizeof line, hex);
        jim_hal_log(JIM_LOG_INFO, "display", line);
        last_status = status;
    }
    return (t1 - t0) / 400u; /* 400 cycles a microsecond */
}

uint32_t jim_hal_op1_present_max_us(void)
{
    const uint32_t m = present_max;
    present_max = 0;
    return m / 400u; /* 400 cycles a microsecond */
}

/* E160: "frames N (E199: same N, not played; E201: strips kept N, not played), present mean/max us, draw mean us (E173: of it the list written, played into the strips; the
 * blocks' checksums and copies; the list's words), blocks mean, gap min/mean/max ms" since the last call (E169,
 * with two frames: "swap wait us" mean, "late": swaps the video didn't take within 25 ms); then the counts start
 * again. */
void jim_hal_op1_frames_line(char *line, int max)
{
    char n[12];
    const uint32_t f = frames.n ? frames.n : 1u, g = frames.gaps ? frames.gaps : 1u;
    jim_str_copy(line, max, "frames ");
    jim_decimal(n, (int32_t)frames.n);
    jim_str_append(line, max, n);
    jim_str_append(line, max, " (same "); /* E199: of them, the shown frame's list again: not played */
    jim_decimal(n, (int32_t)frames.same);
    jim_str_append(line, max, n);
    jim_str_append(line, max, ", strips kept "); /* E201: strips not played, 8 a frame on the unit */
    jim_decimal(n, (int32_t)frames.kept);
    jim_str_append(line, max, n);
    jim_str_append(line, max, "), present mean us ");
    jim_decimal(n, (int32_t)(frames.present / f));
    jim_str_append(line, max, n);
    jim_str_append(line, max, ", draw mean us ");
    jim_decimal(n, (int32_t)(frames.draw / f));
    jim_str_append(line, max, n);
    jim_str_append(line, max, " (list ");
    jim_decimal(n, (int32_t)(frames.record / f));
    jim_str_append(line, max, n);
    jim_str_append(line, max, ", play ");
    jim_decimal(n, (int32_t)(frames.play / f / 10u));
    jim_str_append(line, max, n);
    jim_str_append(line, max, ", sums ");
    jim_decimal(n, (int32_t)(frames.sums / f / 400u));
    jim_str_append(line, max, n);
    jim_str_append(line, max, ", copies ");
    jim_decimal(n, (int32_t)(frames.copies / f / 400u));
    jim_str_append(line, max, n);
    jim_str_append(line, max, ", keys ");
    jim_decimal(n, (int32_t)(frames.keys / f));
    jim_str_append(line, max, n);
    jim_str_append(line, max, ", words ");
    jim_decimal(n, (int32_t)(frames.words / f));
    jim_str_append(line, max, n);
    jim_str_append(line, max, "), blocks mean ");
    jim_decimal(n, (int32_t)(frames.blocks / f));
    jim_str_append(line, max, n);
    jim_str_append(line, max, ", gap ms ");
    jim_decimal(n, (int32_t)(frames.gap_min / 400000u));
    jim_str_append(line, max, n);
    jim_str_append(line, max, "/");
    jim_decimal(n, (int32_t)(frames.gap_sum / g / 1000u));
    jim_str_append(line, max, n);
    jim_str_append(line, max, "/");
    jim_decimal(n, (int32_t)(frames.gap_max / 400000u));
    jim_str_append(line, max, n);
    if (panel_frames[1]) { /* E169 */
        jim_str_append(line, max, ", swap wait us ");
        jim_decimal(n, (int32_t)(frames.swap_wait / f));
        jim_str_append(line, max, n);
        jim_str_append(line, max, ", late ");
        jim_decimal(n, (int32_t)frames.swap_late);
        jim_str_append(line, max, n);
    }
    const uint32_t last = frames.last;
    frames = (frame_stats){ 0 };
    frames.last = last;
}

/* E179: the panel's refreshes since start, from where the video is in its frame now (a pass may miss several: the
 * time since the last frame start seen counts them), and its period. None measured: 0 and 0. */
uint32_t jim_hal_refreshes(uint32_t *period_us)
{
    if (!refresh_cycles || !panel_frames[1]) {
        *period_us = 0;
        return 0;
    }
    *period_us = refresh_cycles / 400u;
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    const uint32_t now = jim_op1_cycles(), left = jim_op1_panel_lines_left();
    __asm__ volatile("STI %0;" : : "d"(mask));
    /* this frame's start: now less the lines sent (the blanking counts as the last line) */
    const uint32_t lines = (uint32_t)panel_screen.lines;
    const uint32_t sent = left >= 1u && left <= lines ? lines - left : 0u;
    const uint32_t start = now - refresh_cycles / lines * sent;
    const uint32_t n = (start - refresh_start + refresh_cycles / 2u) / refresh_cycles;
    if (n) {
        refresh_count += n;
        refresh_start = start; /* the frame start just seen: a period measured a little off can't build up */
    }
    return refresh_count;
}

/* E169: before a hand-over to an image run from RAM: the first frame streamed again, the one every image draws into
 * (an image before E169 knows no other). Called by ramrun.c (weak). */
void jim_hal_op1_display_home(void)
{
    if (panel_frames[1]) {
        stream(panel_frames[0], 50u);
    }
}

uint32_t jim_hal_op1_draw_at_max_us(void)
{
    return draw_at_max / 400u;
}

uint32_t jim_hal_op1_blocks_at_max(void)
{
    return blocks_at_max;
}

/* ADR 0008: memory the core gives a module, zeroed: L1 data by the core's own stores, SDRAM by memory DMA (the core's
 * writes to SDRAM starve the panel's video, E40, E63). E110: in pieces of CLEAR_PIECE bytes, because memory DMA has
 * SDRAM before the core (E103): one 345 KB clear (the delay's line) held the audio interrupt's instruction fetches
 * from SDRAM (a module's code, E109) for 3.5 blocks. A piece is about 80 us of the bus. */
#define CLEAR_PIECE 8192u
void jim_hal_clear(void *p, uint32_t bytes)
{
    if ((uintptr_t)p >= 0xFF800000u) {
        for (volatile uint32_t *w = p; bytes >= 4u; bytes -= 4u) {
            *w++ = 0;
        }
        return;
    }
    for (uint8_t *at = p; bytes >= 4u;) {
        const uint32_t n = (bytes < CLEAR_PIECE ? bytes : CLEAR_PIECE) & ~3u;
        if (jim_op1_mdma_zero(at, n) != 0) {
            jim_hal_log(JIM_LOG_ERROR, "memory", "clear by memory DMA failed");
            return;
        }
        at += n;
        bytes -= n;
    }
}

/* E211, E213: the codec's line input from the line-in jack (1) or the FM receiver (0): expander 0x20's OLATB B0, as
 * TE-BOOT's input selector sets it. Its other bits are the panel's supply (3, 5): written only from 0x28 or 0x29, the
 * panel on, to 0x29 or 0x28 (SAFETY.md, approved inferred writes). 0, or -1 if not written (the read failed, or OLATB
 * held anything else: standby's 0x00, say). */
int jim_op1_line_source(int jack)
{
    uint8_t olat[2];
    if (jim_op1_twi_read(0x20, 0x14, olat, 2) != JIM_TWI_OK || (olat[1] != 0x28u && olat[1] != 0x29u)) {
        jim_hal_log(JIM_LOG_WARN, "input", "the line's source not switched: 0x20 OLATB not as it runs");
        return -1;
    }
    const uint8_t want = jack ? 0x29u : 0x28u;
    if (olat[1] == want) {
        return 0;
    }
    const jim_twi_status status = jim_op1_twi_write(0x20, 0x15, want);
    jim_hal_log(status == JIM_TWI_OK ? JIM_LOG_INFO : JIM_LOG_WARN, "input",
                status != JIM_TWI_OK ? "the line's source: the write failed"
                : jack               ? "the line's source: the jack"
                                     : "the line's source: the radio");
    return status == JIM_TWI_OK ? 0 : -1;
}

int jim_hal_sound_in_select(jim_sound_in source)
{
    jim_op1_audio_input_usb(source == JIM_SOUND_IN_USB); /* E186: the render takes the computer's sound */
    /* E212: the radio and the line jack share the codec's line input (E211: 0x20's B0 chooses, 0 the radio, 1 the
     * jack); the receiver is powered only while it is the input */
    jim_op1_radio_power(source == JIM_SOUND_IN_RADIO);
    if (source == JIM_SOUND_IN_USB) {
        jim_hal_log(JIM_LOG_INFO, "audio", "input: usb");
        return 0;
    }
    const int line = source == JIM_SOUND_IN_LINE || source == JIM_SOUND_IN_RADIO;
    int status = line ? jim_op1_codec_line_in() : jim_op1_codec_mic_in();
    if (line && jim_op1_line_source(source == JIM_SOUND_IN_LINE) != 0) {
        status = -1;
    }
    jim_hal_log(status ? JIM_LOG_WARN : JIM_LOG_INFO, "audio",
                source == JIM_SOUND_IN_RADIO  ? (status ? "radio in: write failed" : "input: radio")
                : source == JIM_SOUND_IN_LINE ? (status ? "line in: write failed" : "input: line")
                                              : (status ? "mic in: write failed" : "input: mic"));
    return status ? -1 : 0;
}

/* E212: the FM receiver (radio.h, E213): requests it takes at its next step, and what it last said. */
int jim_hal_radio_tune(uint16_t freq)
{
    return jim_op1_radio_tune(freq);
}

int jim_hal_radio_seek(int up)
{
    return jim_op1_radio_seek(up);
}

int jim_hal_radio_deemphasis(unsigned us)
{
    return jim_op1_radio_deemphasis(us);
}

int jim_hal_radio_status(uint16_t *freq, uint8_t *rssi, uint8_t *snr, uint8_t *busy)
{
    return jim_op1_radio_status(freq, rssi, snr, busy);
}

int jim_hal_usb_out(jim_usb_out what)
{
    (void)what; /* issue #125: the core hands the unit what is chosen, a chunk at a time (jim_hal_usb_audio) */
    return 0;
}

/* E277: power on the USB cable, read from the controller's PHY: USB_OTG_DEV_CTL's VBUS level (HRM p26-132; op1_usb.h),
 * "above VBUS valid" (3) being a cable with power in it, whatever is at its other end: a computer, a wall charger, a
 * battery full or not. And a computer talking (E244): its starts of frame (one a millisecond, or eight at high speed,
 * while it is connected and not asleep), any since the last look; a computer talking is power too, whatever the level
 * reads. Looked at most once every 100 ms. -1 (can't tell: the core goes by the charging) only before the controller
 * is started, the PHY still in reset. The raw register and what was made of it are logged when either changes. */
JIM_COLD static void usb_power_log(int level, uint16_t raw, int computer, int answer)
{
    static const char hex[] = "0123456789ABCDEF";
    char line[96];
    const char r[5] = { hex[raw >> 12 & 15u], hex[raw >> 8 & 15u], hex[raw >> 4 & 15u], hex[raw & 15u], 0 };
    const char l[2] = { (char)('0' + (level < 0 ? 0 : level)), 0 };
    jim_str_copy(line, sizeof line, "usb: dev_ctl 0x");
    jim_str_append(line, sizeof line, level < 0 ? "----" : r);
    jim_str_append(line, sizeof line, " vbus ");
    jim_str_append(line, sizeof line, level < 0 ? "-" : l);
    jim_str_append(line, sizeof line, computer ? " frames yes: " : " frames no: ");
    jim_str_append(line, sizeof line, answer < 0                        ? "can't tell"
                                      : answer & JIM_HAL_USB_COMPUTER ? "cable power, a computer"
                                      : answer                        ? "cable power, no computer"
                                                                      : "no cable power");
    jim_hal_log(JIM_LOG_INFO, "power", line);
}

int jim_hal_usb_power(void)
{
    static uint32_t seen __attribute__((section(".sdram"))), at_ms __attribute__((section(".sdram")));
    static int answer __attribute__((section(".sdram"))); /* main loop only: SDRAM, zeroed at start */
    static uint16_t raw_was __attribute__((section(".sdram")));
    static uint8_t looked __attribute__((section(".sdram")));
    if (!looked || (uint32_t)(now_ms - at_ms) >= 100u) {
        const uint32_t count = jim_op1_usb_sof_count(0);
        const int computer = looked && count != seen;
        uint16_t raw = 0;
        const int level = jim_op1_usb_vbus(&raw);
        const int was = answer;
        seen = count;
        at_ms = now_ms;
        answer = level < 0 ? -1
                           : (level == 3 || computer ? JIM_HAL_USB_POWER : 0) | (computer ? JIM_HAL_USB_COMPUTER : 0);
        if (!looked || answer != was || raw != raw_was) {
            usb_power_log(level, raw, computer, answer);
        }
        raw_was = raw;
        looked = 1;
    }
    return answer;
}

int jim_hal_clock(jim_hal_datetime *out)
{
    return jim_rtc_read(out); /* the processor's real-time clock (rtc.h, E82, E84) */
}

int jim_hal_clock_set(const jim_hal_datetime *to)
{
    return jim_rtc_set(to); /* E278: when the owner asks (SAFETY.md S11); it lands over later passes */
}

int jim_hal_volume(void)
{
    return jim_volume_position(); /* the knob as last read (volume.h, E65) */
}

int jim_hal_battery_low(void)
{
    return jim_gauge_low(); /* the gauge's VBAT alert (gauge.h, E83) */
}

int jim_hal_battery_charging(void)
{
    return jim_gauge_charging(); /* the gauge's count rising (gauge.h, E70) */
}

/* 10^(x/20) as Q27 (1.0 = 2^27) for x = 0, 0.5, ... 5.5 dB, and for -x; 6 dB up and down (10^(+-6/20)). */
static const int32_t db_up[12] = { 134217728, 142170628, 150594768, 159518069, 168970108, 178982217, 189587580, 200821350, 212720763, 225325261, 238676622, 252819101 };
static const int32_t db_down[12] = { 134217728, 126709706, 119621676, 112930144, 106612931, 100649097, 95018875, 89703602, 84685661, 79948420, 75476175, 71254104 };
#define DB6_UP 267799575
#define DB6_DOWN 67268212

/* `half_db` (clamped to +-24 dB) as a Q27 gain. Main loop: 64-bit products are fine here. */
static int32_t half_db_q27(int32_t half_db)
{
    half_db = half_db > 48 ? 48 : half_db < -48 ? -48 : half_db;
    const int32_t n = half_db < 0 ? -half_db : half_db;
    int64_t g = half_db < 0 ? db_down[n % 12] : db_up[n % 12];
    for (int32_t k = 0; k < n / 12; k++) {
        g = g * (half_db < 0 ? DB6_DOWN : DB6_UP) >> 27;
    }
    return g > 0x7FFFFFFF ? 0x7FFFFFFF : (int32_t)g;
}

int jim_hal_input_gain(int32_t half_db)
{
    int32_t analog = 0;
    const int failed = jim_op1_codec_input_gain(half_db, &analog);
    jim_op1_audio_input_trim(half_db_q27(half_db - analog)); /* what the codec can't do, digitally */
    return failed ? -1 : half_db;
}

int jim_hal_jacks(void)
{
    return jim_keys_jacks(); /* E198: expander 0x27's GP6 and GP7, read in the keys' background scan */
}

int jim_hal_motion(int16_t mg[3])
{
    int32_t v[3];
    if (!jim_accel_last(v, now_ms)) { /* asking keeps it reading every 100 ms (accel.h) */
        return -1;
    }
    for (unsigned axis = 0; axis < 3; axis++) {
        mg[axis] = (int16_t)(v[axis] > 32767 ? 32767 : v[axis] < -32768 ? -32768 : v[axis]);
    }
    return 0;
}

int jim_hal_battery_percent(void)
{
    return jim_gauge_last_percent(); /* an estimate (gauge.h, E67) */
}

void jim_hal_log(jim_log_level level, const char *module, const char *text)
{
    static const char *const levels[] = { "debug ", "info  ", "warn  ", "error " };
    char stamp[20], number[12];
    /* "[%4u.%03u] " */
    int n = jim_decimal(number, (int32_t)(now_ms / 1000u));
    int at = 0;
    stamp[at++] = '[';
    for (int pad = n; pad < 4; pad++) {
        stamp[at++] = ' ';
    }
    for (int i = 0; i < n; i++) {
        stamp[at++] = number[i];
    }
    stamp[at++] = '.';
    const uint32_t ms = now_ms % 1000u;
    stamp[at++] = (char)('0' + ms / 100u);
    stamp[at++] = (char)('0' + ms / 10u % 10u);
    stamp[at++] = (char)('0' + ms % 10u);
    stamp[at++] = ']';
    stamp[at++] = ' ';
    stamp[at] = 0;
    log_put(stamp);
    log_put(levels[level & 3]);
    log_put(module);
    log_put(": ");
    log_put(text);
    log_put("\n");
}

/* E188, E190: the screen stream (usb.c): when the computer wants a frame and a buffer is free, the frame queued last,
 * whole, copied as the screen request reads it, column by column; once per frame queued (a still screen sends one,
 * then nothing), the first at once. By memory DMA (the frame is uncached and the video comes first on SDRAM: the
 * core's reads took 23 ms a frame), in chunks of CAPTURE_COLUMNS columns: a whole frame at once (100 KB, 8 ms) held
 * the bus so long the audio's render, waiting on SDRAM behind it, was late 400 times in 20 s.
 *
 * E190: the chunks are started by the start of frame (jim_hal_op1_screen_tick, 8000 a second at high speed) on memory
 * DMA stream 1, the lowest priority there is, each CAPTURE_GAP starts of frame after the last finished: a frame copies
 * in a fixed time whatever the main loop does. E188 started one a main-loop pass, so a busy page (the tape recording)
 * took longer to copy than a frame lasts and nearly every copy was dropped. The main loop only starts a copy
 * (jim_hal_op1_screen_stream). A present about to draw into the frame being copied drops the copy (capture_finish):
 * no frame is ever torn. */
#define CAPTURE_COLUMNS 8 /* 2.5 KB, about 0.2 ms of memory DMA */
/* E455: a start of frame left free between chunks. With none (E190), a frame's 40 chunks ran back to back for 5 ms and
 * the render, waiting on SDRAM behind them, was late: 659 times in 22 s of chords over a playing tape at 7 frames a
 * second streamed; with one, 0, and at 20 frames a second too. A frame then copies in 10.6 ms, under the panel's 23.8. */
#define CAPTURE_GAP 1u    /* starts of frame between chunks: 125 us each */
static volatile int capture_frame = -1, capture_next; /* the frame being copied (-1: none), its next column */
static volatile uint32_t capture_wait;                /* starts of frame before the next chunk */
static uint8_t *capture_to;                           /* the buffer's pixels */
static uint32_t capture_dropped, capture_ticks;       /* copies a present overtook; starts of frame copying */

/* Columns [x, x + n) of the frame being copied, from column x down to line 0 at most (the frame's wrap): column x is
 * line first - x, so lines go down through memory. The columns started. */
static int capture_start(int x, int n)
{
    const int h = panel_screen.height, stride = panel_screen.stride;
    const int16_t modify = (int16_t)(-stride * 2 - (h / 2 - 1) * 4);
    int line = panel_screen.first - x;
    if (line < 0) {
        line += panel_screen.lines;
    }
    const int run = line + 1 < n ? line + 1 : n;
    jim_op1_mdma1_gather_start(capture_to + x * h * 2, panel_frames[capture_frame] + line * stride,
                               (uint16_t)(h / 2), (uint16_t)run, modify);
    return run;
}

static void copy_begin(int from_tick);

/* From the start of frame (IVG10, usb.c's hook): the copy's next chunk once the last has finished and the gap has
 * passed; a copy done goes to be sent. */
static void screen_tick(void)
{
    if (capture_frame < 0) {
        return;
    }
    capture_ticks++;
    const int busy = jim_op1_mdma1_poll();
    if (busy > 0) {
        return;
    }
    if (busy < 0 || !jim_op1_usb_screen_filling()) { /* an error, or the stream ended: dropped */
        jim_op1_mdma1_stop();
        capture_frame = -1;
        jim_op1_usb_screen_drop();
        return;
    }
    if (capture_wait) {
        capture_wait--;
        return;
    }
    const int w = panel_screen.width;
    if (capture_next >= w) {
        capture_frame = -1;
        jim_op1_usb_screen_send();
        copy_begin(1); /* a frame queued while this one copied: at once */
        return;
    }
    const int n = w - capture_next < CAPTURE_COLUMNS ? w - capture_next : CAPTURE_COLUMNS;
    capture_next += capture_start(capture_next, n);
    capture_wait = CAPTURE_GAP;
}

/* Before a present draws into `frame`: a copy of it under way is stopped and dropped (finishing it at once is a burst
 * on SDRAM that holds the audio's interrupt off); the next frame queued is copied instead. */
static void capture_finish(int frame)
{
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    if (capture_frame == frame) {
        jim_op1_mdma1_stop();
        capture_frame = -1;
        jim_op1_usb_screen_drop();
        capture_dropped++;
    }
    __asm__ volatile("STI %0;" : : "d"(mask));
}

static int stream_first = 1; /* the stream's first frame goes at once, still screen or not */

/* A copy of the frame queued last into a free buffer, if there is a new one: from the main loop with interrupts off,
 * or from the start of frame as the last copy ends (at high speed only: at full speed the whole buffer's cache is
 * flushed here, too long for an interrupt). */
static void copy_begin(int from_tick)
{
    if (capture_frame >= 0 || !jim_op1_usb_screen_wanted()) {
        return; /* copying, or both buffers busy: one sending, one waiting */
    }
    const int w = panel_screen.width, h = panel_screen.height, high = jim_op1_usb_speed_high();
    if ((from_tick && !high) || !panel_frames[1] || w <= 0 || h <= 0 || w > 320 || h > 160 || (h & 1) ||
        (panel_screen.stride & 1) || ((uint32_t)panel_frames[queued] & 3u) ||
        (!stream_first && streamed_serial == queued_serial)) {
        return;
    }
    uint8_t *out = jim_op1_usb_screen_take();
    if (!out) {
        return;
    }
    stream_first = 0;
    streamed_serial = queued_serial;
    const uint32_t us = now_ms * 1000u; /* the log's clock (ms since boot): a recording lines frames up with keys */
    const uint8_t header[JIM_OP1_USB_SCREEN_HEADER] = {
        'J', 'S', 'C', 'R', (uint8_t)queued_serial, (uint8_t)(queued_serial >> 8), (uint8_t)(queued_serial >> 16),
        (uint8_t)(queued_serial >> 24), (uint8_t)us, (uint8_t)(us >> 8), (uint8_t)(us >> 16), (uint8_t)(us >> 24),
        (uint8_t)w, (uint8_t)(w >> 8), (uint8_t)h, (uint8_t)(h >> 8),
    };
    for (unsigned i = 0; i < sizeof header; i++) {
        out[i] = header[i];
    }
    /* The core touches the buffer only here and (usb.c) in its last 16 bytes, the frame's short packet: the header's
     * line written back and dropped, as the copy's DMA writes the rest of it; the last line dropped too (usb.c
     * reads it after the DMA). The USB DMA reads the rest from SDRAM itself. */
    const uint32_t bytes = JIM_OP1_USB_SCREEN_HEADER + (uint32_t)w * (uint32_t)h * 2u;
    if (high) {
        jim_op1_dcache_flush_invalidate(out, JIM_OP1_USB_SCREEN_HEADER);
        jim_op1_dcache_flush_invalidate(out + bytes - 32u, 32u);
    } else {
        jim_op1_dcache_flush_invalidate(out, bytes); /* full speed: the core loads every packet itself */
    }
    capture_to = out + JIM_OP1_USB_SCREEN_HEADER;
    capture_next = 0;
    capture_wait = 0;
    capture_frame = queued; /* the start of frame takes it from here */
}

void jim_hal_op1_screen_stream(void)
{
    static int hooked;
    if (!hooked) {
        hooked = 1;
        jim_op1_usb_screen_tick(screen_tick);
    }
    if (!jim_op1_usb_screen_on()) {
        stream_first = 1;
        return;
    }
    const uint32_t t0 = jim_op1_cycles();
    uint32_t mask;
    __asm__ volatile("CLI %0;" : "=d"(mask));
    copy_begin(0);
    __asm__ volatile("STI %0;" : : "d"(mask));
    stream_cycles += jim_op1_cycles() - t0;
}

uint32_t jim_hal_op1_screen_stream_ticks(void)
{
    return capture_ticks;
}

uint32_t jim_hal_op1_screen_stream_dropped(void)
{
    return capture_dropped;
}

uint32_t jim_hal_op1_screen_stream_cycles(void)
{
    return stream_cycles;
}

int jim_hal_op1_screen_reply(uint16_t value, uint16_t index, uint8_t *out, unsigned max)
{
    const uint32_t at = (uint32_t)value | (uint32_t)index << 16;
    const int w = panel_screen.width, h = panel_screen.height;
    if (!panel_frame || w <= 0 || h <= 0 || max < 4u) {
        return -1;
    }
    if (at == 0xFFFFFFFFu) {
        out[0] = (uint8_t)w;
        out[1] = (uint8_t)(w >> 8);
        out[2] = (uint8_t)h;
        out[3] = (uint8_t)(h >> 8);
        return 4;
    }
    const uint32_t column_bytes = (uint32_t)h * 2u;
    if (at % 4u != 0u || at >= (uint32_t)w * column_bytes) {
        return -1;
    }
    const int x = (int)(at / column_bytes);
    const uint32_t in_column = at % column_bytes;
    uint32_t n = column_bytes - in_column;
    if (n > (max & ~3u)) {
        n = max & ~3u;
    }
    int line = panel_screen.first - x;
    if (line < 0) {
        line += panel_screen.lines;
    }
    const volatile uint32_t *from =
        (const volatile uint32_t *)(panel_frames[queued] + line * panel_screen.stride + (int)(in_column / 2u)); /* shown */
    if ((uint32_t)from % 4u != 0u) {
        return -1; /* every stored line starts 4-byte aligned (an even stride); a frame that broke it says so */
    }
    for (uint32_t i = 0; i < n / 4u; i++) {
        const uint32_t word = from[i];
        out[4u * i] = (uint8_t)word;
        out[4u * i + 1u] = (uint8_t)(word >> 8);
        out[4u * i + 2u] = (uint8_t)(word >> 16);
        out[4u * i + 3u] = (uint8_t)(word >> 24);
    }
    return (int)n;
}

int jim_hal_op1_log_reply(uint16_t value, uint16_t index, uint8_t *out, unsigned max)
{
    return jim_log_ring_reply(&ring, (uint32_t)value | (uint32_t)index << 16, out, max);
}
