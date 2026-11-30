/*
 * The OP-1's panel as the stock TE-BOOT drives it (docs/hardware/display.md):
 * frames of RGB565 pixels streamed by DMA channel 0 through the PPI, one
 * frame at a time. The size depends on the panel variant the guarded panel
 * driver found (op1_panel.h): 400 x 200 for the default panel, 320 x 156 for
 * variant A, 320 x 160 for the Samsung panel. The frame is stored rotated:
 * screen column x (left to right with the panel landscape) is line
 * lines - 1 - x, screen row y is the pixel within the line.
 *
 * Streaming only: the panel is powered up and initialised first by the
 * guarded panel driver (SAFETY.md S8), which also puts its frame command and
 * the bus pins in place before each frame (jim_op1_panel_frame_start).
 * Emulator only until the emulator gate exists (SAFETY.md S5).
 */
#ifndef JIM_PLATFORM_OP1_DISPLAY_H
#define JIM_PLATFORM_OP1_DISPLAY_H

#include <stdint.h>

#define JIM_OP1_DISPLAY_MAX_PIXELS (334 * 256) /* the Samsung panel's frame: 334 lines of 256 (240 sent) */

typedef uint16_t jim_rgb565;

typedef struct jim_op1_screen {
    int width, height; /* landscape, as the user sees it */
    char script;       /* the panel script that set it up (jim_op1_panel_result.script) */
    int lines, stride; /* the frame: lines, and pixels from one line to the next */
} jim_op1_screen;

/*
 * The screen of the panel set up by the script `script`; width 0 for any other.
 * 'D' 400 x 200 and 'A' 320 x 156, sent a frame at a time; 'S' the Samsung
 * panel, 320 x 160 of its 334 x 240 video frame (x = 0 at the last line, as
 * TE-BOOT draws it), streamed continuously from the panel script's RGB_START.
 */
jim_op1_screen jim_op1_display_screen(char script);

/* Pixel (x, y) of the landscape screen inside a rotated frame. */
static inline jim_rgb565 *jim_op1_display_pixel(jim_rgb565 *frame, jim_op1_screen screen, int x, int y)
{
    return frame + (screen.lines - 1 - x) * screen.stride + y;
}

/*
 * Sends `frame` (screen.width lines of screen.height pixels, rotated as above)
 * to the panel once, and returns when the DMA has finished: the panel keeps
 * showing it. Returns 0, or 1 if the DMA did not finish within a second.
 */
int jim_op1_display_show(const jim_rgb565 *frame, jim_op1_screen screen);

#endif
