/*
 * jim/hal.h on the OP-1. The core draws into a landscape canvas in SDRAM;
 * presenting copies it into the panel's rotated frame (op1_display.h), which
 * the panel shows (the Samsung panel's video streams it continuously).
 *
 * The log (E37): lines "[   s.mmm] level module: text", as the simulator
 * prints them, into a 16 KB ring in SDRAM, read over USB with vendor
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
 */
#include "hal_op1.h"

#include "jim/os.h"
#include "jim/platform/op1_display.h"
#include "log_ring.h"

static jim_rgb565 *panel_frame;
static jim_op1_screen panel_screen;
static uint32_t now_ms;
static uint32_t last_status;
static int copy_failed;

/* In .persist (E45): one log across images run from RAM, at the same address in every image. */
static jim_log_ring ring __attribute__((section(".persist.3log"), aligned(4)));

static void log_put(const char *s)
{
    jim_log_ring_put(&ring, s);
}

void jim_hal_op1_init(jim_rgb565 *frame, jim_op1_screen screen)
{
    panel_frame = frame;
    panel_screen = screen;
    char number[12];
    jim_decimal(number, (int32_t)jim_log_ring_boot(&ring));
    log_put("--- boot ");
    log_put(number);
    log_put(" ---\n");
}

void jim_hal_op1_set_time(uint32_t ms)
{
    now_ms = ms;
}

/* The tile the core draws into: L1 data (E41). Drawing never touches SDRAM; memory DMA, which yields to the
 * panel's video DMA, moves each tile into the frame. */
#define TILE 32
static jim_rgb565 tile[TILE * TILE] __attribute__((aligned(4)));

void jim_hal_present(void)
{
    /* E40, E41: the core's own SDRAM traffic (a canvas drawn and copied in SDRAM, uncached, the core first in the
     * SDRAM controller's arbitration) made the Samsung panel's continuous video DMA underrun (PPI_STATUS UNDR),
     * and the picture came back shifted. Now the scene is drawn a 32 x 32 tile at a time in L1 and each tile is
     * copied by memory DMA. */
    const int w = panel_screen.width, h = panel_screen.height;
    for (int y0 = 0; y0 < h; y0 += TILE) {
        for (int x0 = 0; x0 < w; x0 += TILE) {
            const int tw = w - x0 < TILE ? w - x0 : TILE, th = h - y0 < TILE ? h - y0 : TILE;
            const jim_canvas c = { tile, tw, th, TILE, x0, y0 };
            jim_os_draw(&c);
            if (jim_op1_display_copy(panel_frame, panel_screen, tile, TILE, x0, y0, tw, th) && !copy_failed) {
                copy_failed = 1;
                jim_hal_log(JIM_LOG_WARN, "display", "memory DMA copy failed");
            }
        }
    }
    jim_op1_display_show(panel_frame, panel_screen);
    const uint32_t status = jim_op1_display_status();
    if (status != last_status) { /* the PPI's and the DMA's flags, when they change (E40) */
        char line[40], hex[10];
        jim_str_copy(line, sizeof line, "PPI/DMA status ");
        jim_hex(hex, status, 8);
        jim_str_append(line, sizeof line, hex);
        jim_hal_log(JIM_LOG_INFO, "display", line);
        last_status = status;
    }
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

int jim_hal_op1_log_reply(uint16_t value, uint16_t index, uint8_t *out, unsigned max)
{
    return jim_log_ring_reply(&ring, (uint32_t)value | (uint32_t)index << 16, out, max);
}
