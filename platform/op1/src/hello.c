/*
 * jimos-emu-hello: the first JimOS image (experiment E14). Goes to hardware
 * only as a gated, released package (SAFETY.md S5, docs/first-flash.md).
 *
 * Powers up and initialises the panel as TE-BOOT does (op1_panel.h, M2.1);
 * if the panel script stopped, sends no frame and stops. Otherwise draws
 * colour bars and "JIMOS" at the panel's size, shows them, then renders the
 * sub engine's chords scenario through the runner and shows the output hash
 * (it must equal tests/test_engine_sub.c's GOLDEN_CHORDS) and the cycles it
 * took per 32-frame block.
 *
 * The screen's edges are drawn one pixel wide, each its own colour (left
 * yellow, right magenta, top cyan, bottom green), so a photo shows whether the
 * drawing window is the panel's to the pixel (E35). Then it serves USB, as
 * "JimOS" 1209:0001, for the restart request (E34: tools/op1_usb.py --reboot,
 * COM held, opens TE-BOOT's menu with USB in) and the Samsung panel's video.
 */
#include <stddef.h>
#include <stdint.h>

#include "jim/engines/sub.h"
#include "jim/platform/op1_clocks.h"
#include "jim/platform/op1_display.h"
#include "jim/platform/op1_panel.h"
#include "jim/platform/op1_usb.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "screen_text.h"

#define BLOCK 32u

static jim_rgb565 frame[JIM_OP1_DISPLAY_MAX_PIXELS] __attribute__((section(".sdram"), aligned(32)));
static uint64_t state[2048 / 8];

static inline uint32_t cycles(void)
{
    uint32_t value;
    __asm__ volatile("%0 = CYCLES;" : "=d"(value));
    return value;
}

int main(void)
{
    static jim_op1_clocks clocks;
    jim_op1_clocks_as_te_boot(&clocks); /* 400 MHz core, 80 MHz system clock, as TE-BOOT (E21) */
    static jim_op1_panel_result panel;
    if (jim_op1_panel_init(&panel, 0, frame) != 0) {
        return 2; /* the panel is not set up: no frame may be sent to it (SAFETY.md S8) */
    }
    const jim_op1_canvas c = { frame, jim_op1_display_screen(panel.script) };
    const int W = c.screen.width, H = c.screen.height;
    const int row2 = H * 2 / 5, row3 = H * 14 / 25, bars_top = H * 3 / 4;
    if (W == 0) {
        return 2;
    }
    jim_op1_fill(&c, 0, 0, W, H, JIM_BLACK);
    jim_op1_bars(&c, bars_top, H - 1);
    jim_op1_fill(&c, 0, 0, 1, H, JIM_YELLOW);      /* the screen's edges, one pixel each (E35) */
    jim_op1_fill(&c, W - 1, 0, W, H, JIM_MAGENTA);
    jim_op1_fill(&c, 1, 0, W - 1, 1, JIM_CYAN);
    jim_op1_fill(&c, 1, H - 1, W - 1, H, JIM_GREEN);
    jim_op1_text(&c, 20, 16, 6, "JIMOS", JIM_WHITE);
    const char played[2] = { panel.script, 0 };
    jim_op1_text(&c, W - 20 - 6 * 3, 16, 3, played, JIM_CYAN); /* the panel script played: D, A or S */
    jim_op1_display_show(frame, c.screen);

    /* The sub engine, the same render as tests/test_engine_sub.c's golden. */
    jim_runner runner;
    const jim_scenario *scenario = &jim_scenario_chords;
    if (jim_runner_init(&runner, &jim_engine_sub, state, sizeof state, BLOCK, scenario->events,
                        scenario->event_count) != JIM_RUNNER_OK) {
        jim_op1_text(&c, 20, row2, 3, "E", JIM_RED);
        jim_op1_display_show(frame, c.screen);
        return 1;
    }
    q31 left[BLOCK], right[BLOCK];
    uint32_t hash = 2166136261u, blocks = 0, spent = 0;
    for (uint32_t done = 0; done < scenario->frames; done += BLOCK, blocks++) {
        uint32_t frames = scenario->frames - done < BLOCK ? scenario->frames - done : BLOCK;
        uint32_t start = cycles();
        jim_runner_render(&runner, left, right, frames);
        spent += cycles() - start;
        for (uint32_t n = 0; n < frames; n++) {
            uint32_t samples[2] = { (uint32_t)left[n], (uint32_t)right[n] };
            for (int ch = 0; ch < 2; ch++) {
                for (int byte = 0; byte < 4; byte++) {
                    hash ^= (samples[ch] >> (8 * byte)) & 0xFFu;
                    hash *= 16777619u;
                }
            }
        }
    }
    char line[12];
    jim_hex(line, hash, 8);
    jim_op1_text(&c, 20, row2, 3, line, hash == 0x327F3EA7u ? JIM_GREEN : JIM_RED); /* green: the golden hash */
    jim_decimal(line, spent / blocks);
    jim_op1_text(&c, 20, row3, 3, line, JIM_CYAN);
    jim_op1_display_show(frame, c.screen);
    jim_op1_usb_set_string(JIM_OP1_USB_MANUFACTURER, "JimOS");
    jim_op1_usb_set_string(JIM_OP1_USB_PRODUCT, "JimOS");
    char serial[12];
    serial[0] = 'S';
    serial[1] = panel.script;
    serial[2] = ' ';
    jim_hex(&serial[3], hash, 8);
    jim_op1_usb_set_string(JIM_OP1_USB_SERIAL, serial);
    jim_op1_usb_start();
    for (;;) {
        jim_op1_usb_service(); /* and the restart request (E34) */
        if (panel.script == 'S') {
            jim_op1_panel_video_service(); /* the Samsung panel's video streams on (E28) */
        }
    }
}
