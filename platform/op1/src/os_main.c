/*
 * jimos-os: the JimOS core (core/os) on the OP-1, behind jim/hal.h. The same
 * shell the simulator runs (tests/ui/shell.jss), driven by the unit's keys
 * and encoders (keys.c, E39). Serves USB: the restart request (E34) and the log (vendor
 * request 3, `jimos log`, E37).
 * Built and gated like any image; to hardware only as a released package
 * (SAFETY.md S5).
 */
#include <stdint.h>

#include "hal_op1.h"
#include "keys.h"
#include "jim/os.h"
#include "jim/platform/op1_clocks.h"
#include "jim/platform/op1_display.h"
#include "jim/platform/op1_panel.h"
#include "jim/platform/op1_usb.h"

static jim_rgb565 frame[JIM_OP1_DISPLAY_MAX_PIXELS] __attribute__((section(".sdram"), aligned(32)));
static jim_rgb565 canvas_pixels[400 * 200] __attribute__((section(".sdram"), aligned(32)));

static int vendor_in(uint8_t request, uint16_t value, uint16_t index, uint8_t *out, unsigned max)
{
    return request == JIM_OP1_USB_LOG_REQUEST ? jim_hal_op1_log_reply(value, index, out, max) : -1;
}

static inline uint32_t cycles(void)
{
    uint32_t value;
    __asm__ volatile("%0 = CYCLES;" : "=d"(value));
    return value;
}

int main(void)
{
    static jim_op1_clocks clocks;
    jim_op1_clocks_as_te_boot(&clocks); /* 400 MHz core (E21) */
    static jim_op1_panel_result panel;
    if (jim_op1_panel_init(&panel, 0, frame) != 0) {
        return 2; /* the panel is not set up: no frame may be sent to it (SAFETY.md S8) */
    }
    const jim_op1_screen screen = jim_op1_display_screen(panel.script);
    if (screen.width == 0) {
        return 2;
    }
    jim_hal_op1_init(frame, screen);
    const jim_canvas canvas = { canvas_pixels, screen.width, screen.height, screen.width };
    /* The safe area (jim/ui.h): on the Samsung panel the bezel covers the right edge (column 319, E35; the owner
     * asked for 5 more, E40) and about the bottom 15 rows (the owner's eye, E39). Provisional: M3.17 measures it
     * to the pixel. Other panels: all of it, until seen. */
    const jim_rect safe = { 0, 0, screen.width - (panel.script == 'S' ? 6 : 0),
                            screen.height - (panel.script == 'S' ? 15 : 0) };
    jim_os_start(canvas, safe, 0);

    jim_op1_usb_set_string(JIM_OP1_USB_MANUFACTURER, "JimOS");
    jim_op1_usb_set_string(JIM_OP1_USB_PRODUCT, "JimOS " JIM_OS_VERSION);
    jim_op1_usb_on_vendor_in(vendor_in); /* the log: jimos log (E37) */
    jim_op1_usb_start();
    jim_hal_log(JIM_LOG_INFO, "usb", "started: JimOS 1209:0001");
    jim_keys_init(); /* the keys and encoders (E39) */
    uint32_t last = cycles(), now_ms = 0, spare = 0;
    for (;;) {
        jim_op1_usb_service(); /* and the restart request (E34) */
        if (panel.script == 'S') {
            jim_op1_panel_video_service(); /* the Samsung panel's video streams on (E28) */
        }
        const uint32_t t = cycles();
        spare += t - last; /* 400,000 cycles a millisecond at 400 MHz */
        last = t;
        now_ms += spare / 400000u;
        spare %= 400000u;
        jim_hal_op1_set_time(now_ms);
        jim_keys_poll(now_ms, jim_os_input);
        jim_os_tick(now_ms);
    }
}
