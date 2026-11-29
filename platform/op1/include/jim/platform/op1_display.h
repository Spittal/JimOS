/*
 * The OP-1's panel as the stock TE-BOOT drives it (docs/hardware/display.md):
 * frames of 400 lines of 200 RGB565 pixels, streamed by DMA channel 0
 * through the PPI. The frame is stored rotated: screen column x (0-399, left
 * to right with the panel landscape) is line 399 - x, screen row y (0-199) is
 * the pixel within the line.
 *
 * EMULATOR ONLY. This does not power up or initialise the panel controller:
 * on hardware that needs the I2C supply writes (SAFETY.md S4) and the
 * controller's register sequence, which no JimOS code may send until it is
 * covered by an allowlist like S4's. op1emu shows PPI frames without them.
 */
#ifndef JIM_PLATFORM_OP1_DISPLAY_H
#define JIM_PLATFORM_OP1_DISPLAY_H

#include <stdint.h>

#define JIM_OP1_DISPLAY_WIDTH 400  /* landscape, as the user sees it */
#define JIM_OP1_DISPLAY_HEIGHT 200

typedef uint16_t jim_rgb565;

/* Pixel (x, y) of the landscape screen inside a rotated frame. */
static inline jim_rgb565 *jim_op1_display_pixel(jim_rgb565 *frame, int x, int y)
{
    return frame + (JIM_OP1_DISPLAY_WIDTH - 1 - x) * JIM_OP1_DISPLAY_HEIGHT + y;
}

/* Streams `frame` (400 x 200 pixels, rotated as above) to the panel, over and over. */
void jim_op1_display_start(const jim_rgb565 *frame);

#endif
