/*
 * jim/hal.h on the OP-1. The core draws into a landscape canvas in SDRAM;
 * presenting copies it into the panel's rotated frame (op1_display.h), which
 * the panel shows (the Samsung panel's video streams it continuously).
 * Log lines go to a buffer in SDRAM, for M3.1's USB log stream.
 */
#include "hal_op1.h"

#include "jim/platform/op1_display.h"

static jim_rgb565 *panel_frame;
static jim_op1_screen panel_screen;

static char log_buffer[16384] __attribute__((section(".sdram")));
static uint32_t log_used;

void jim_hal_op1_init(jim_rgb565 *frame, jim_op1_screen screen)
{
    panel_frame = frame;
    panel_screen = screen;
}

void jim_hal_present(const jim_canvas *c)
{
    const int w = c->width < panel_screen.width ? c->width : panel_screen.width;
    const int h = c->height < panel_screen.height ? c->height : panel_screen.height;
    for (int y = 0; y < h; y++) {
        const jim_rgb565 *row = c->pixels + y * c->stride;
        for (int x = 0; x < w; x++) {
            *jim_op1_display_pixel(panel_frame, panel_screen, x, y) = row[x];
        }
    }
    jim_op1_display_show(panel_frame, panel_screen);
}

static void log_put(const char *s)
{
    while (*s && log_used < sizeof log_buffer) {
        log_buffer[log_used++] = *s++;
    }
}

void jim_hal_log(jim_log_level level, const char *module, const char *text)
{
    static const char *const levels[] = { "debug ", "info ", "warn ", "error " };
    log_put(levels[level & 3]);
    log_put(module);
    log_put(": ");
    log_put(text);
    log_put("\n");
}

const char *jim_hal_op1_log(uint32_t *length)
{
    *length = log_used;
    return log_buffer;
}
