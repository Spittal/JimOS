/*
 * The OP-1's panel as the stock TE-BOOT drives it (docs/hardware/display.md):
 * frames of RGB565 pixels streamed by DMA channel 0 through the PPI, one
 * frame at a time. The size depends on the panel variant the guarded panel
 * driver found (op1_panel.h): 400 x 200 for the default panel, 320 x 156 for
 * variant A, 320 x 160 for the Samsung panel. The frame is stored rotated:
 * screen column x (left to right with the panel landscape) is line
 * first - x (plus lines if that is negative), screen row y is the pixel
 * within the line.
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
    int first;         /* the frame line that holds screen column 0 */
} jim_op1_screen;

/*
 * The screen of the panel set up by the script `script`; width 0 for any other.
 * 'D' 400 x 200 and 'A' 320 x 156, sent a frame at a time (x = 0 at the last
 * line); 'S' the Samsung panel, 320 x 160 of its 334 x 240 video frame,
 * streamed continuously from the panel script's RGB_START: the part the panel
 * shows (E32, E33, E35), x = 0 at line 311, wrapping from line 0 to line
 * 333 at x = 312; y = 0-159 the line's first 160 samples (PPI_DELAY 0, S8).
 */
jim_op1_screen jim_op1_display_screen(char script);

/* Pixel (x, y) of the landscape screen inside a rotated frame. */
static inline jim_rgb565 *jim_op1_display_pixel(jim_rgb565 *frame, jim_op1_screen screen, int x, int y)
{
    int line = screen.first - x;
    if (line < 0) {
        line += screen.lines;
    }
    return frame + line * screen.stride + y;
}

/*
 * Sends `frame` (screen.width lines of screen.height pixels, rotated as above)
 * to the panel once, and returns when the DMA has finished: the panel keeps
 * showing it. Returns 0, or 1 if the DMA did not finish within a second.
 */
int jim_op1_display_show(const jim_rgb565 *frame, jim_op1_screen screen);

/*
 * Copies a block of the landscape screen, `width` x `height` pixels at screen position (x0, y0), from `src` (rows
 * `stride` pixels apart; a tile in L1, E41) into the rotated frame by memory DMA (E40): bands of 32 rows, split
 * at the frame's wrap. Memory DMA has a lower priority than the PPI's DMA0, so the copy cannot starve the video;
 * the core waits, touching no SDRAM. Returns 0, or 1 if a transfer failed (the block may be partly copied).
 */
int jim_op1_display_copy(jim_rgb565 *frame, jim_op1_screen screen, const jim_rgb565 *src, int stride, int x0, int y0,
                         int width, int height);

/* E387: the same in two parts, so the caller can work while the last transfer runs (on nothing it reads or writes:
 * not the source, not the frame). _start: every transfer but the last waited for, the last begun; 1 if one failed.
 * _finish: the last waited for; 1 if it failed, 0 if none runs. A _start waits for the one before it. */
int jim_op1_display_copy_start(jim_rgb565 *frame, jim_op1_screen screen, const jim_rgb565 *src, int stride, int x0,
                               int y0, int width, int height);
int jim_op1_display_copy_finish(void);

/* PPI_STATUS (low 16 bits: its sticky error flags, such as a FIFO underrun or a frame-track error) and
 * DMA0_IRQ_STATUS (high 16), as read now. Reads only (E40). */
uint32_t jim_op1_display_status(void);

/* Stops the video for good (E76, standby): frame timers, PPI and DMA off, the DMA waited for. Only a restart
 * starts it again. */
void jim_op1_display_stop(void);

#endif
