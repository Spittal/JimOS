/*
 * jimos-diag-panel: a diagnostic image for a unit whose owner confirmed it
 * has panel variant A (SAFETY.md S7 item 5, S8; experiments E20, E21). Goes
 * to hardware only as a gated, released package (S5).
 *
 * First sets the clocks as TE-BOOT does (op1_clocks.h; v3, E22). Then plays
 * the panel script with the owner's confirmation: where the probe
 * identifies no variant, it goes on in A's script, TE-BOOT's own traffic for
 * that panel, instead of stopping. Then it shows the same screen twice:
 *
 *   1. "GPIO FRAME": written by the CPU over the panel's bus (the frame
 *      command, then each pixel's high byte, then its low byte), the way the
 *      script's memory clear is written: no PPI, no timers.
 *   2. After a pause (2 s at 400 MHz, longer at a slower clock), "PPI FRAME":
 *      streamed by the PPI and its timers, as TE-BOOT streams frames.
 *
 *   A1 wwww wwww wwww    the five words read after command 0x00A1
 *      wwww wwww
 *   04 wwww wwww wwww    the five read after 0x0004 (TE-BOOT's test for A:
 *      wwww wwww         the low bytes of the 2nd and 3rd are FE, 94)
 *   ID OK  or  ID BY OWNER, and S nnn (script steps played)
 *   PLL cccc dddd ssss   PLL_CTL and PLL_DIV as found, then PLL_STAT after the
 *                        image set them as TE-BOOT does (2000, 0005; 0x20 = locked)
 *   colour bars          white yellow cyan green magenta red blue black
 *
 * Nothing else: no audio, no NAND, no codec.
 */
#include <stdint.h>

#include "jim/platform/op1_clocks.h"
#include "jim/platform/op1_cycles.h"
#include "jim/platform/op1_display.h"
#include "jim/platform/op1_panel.h"
#include "screen_text.h"

static jim_rgb565 frame[JIM_OP1_DISPLAY_MAX_PIXELS] __attribute__((section(".sdram"), aligned(32)));

static void words(const jim_canvas *c, int y, const char *label, const uint16_t *w)
{
    char line[24];
    int n = 0;
    for (const char *s = label; *s; s++) {
        line[n++] = *s;
    }
    for (int i = 0; i < 5; i++) {
        if (i == 3) {
            line[n] = 0;
            jim_text(c, 4, y, 2, line, JIM_WHITE);
            n = 0;
            line[n++] = ' ';
            line[n++] = ' ';
            y += 18;
        }
        line[n++] = ' ';
        jim_hex(&line[n], w[i], 4);
        n += 4;
    }
    line[n] = 0;
    jim_text(c, 4, y, 2, line, JIM_WHITE);
}

static void draw(const jim_canvas *c, const jim_op1_panel_result *panel, const char *title, jim_rgb565 colour,
                 const jim_op1_clocks *clocks)
{
    const int W = c->screen.width, H = c->screen.height;
    jim_fill(c, 0, 0, W, H, JIM_BLACK);
    jim_text(c, 4, 4, 2, title, colour);
    words(c, 24, "A1", &panel->id[0]);
    words(c, 60, "04", &panel->id[5]);
    jim_text(c, 4, 96, 2, panel->by_owner ? "ID BY OWNER" : "ID OK", panel->by_owner ? JIM_YELLOW : JIM_GREEN);
    char line[24] = "S ";
    jim_decimal(&line[2], panel->steps);
    jim_text(c, 4 + 12 * 13, 96, 2, line, JIM_WHITE);
    char pll[24] = "PLL ";
    jim_hex(&pll[4], clocks->pll_ctl_found, 4);
    pll[8] = ' ';
    jim_hex(&pll[9], clocks->pll_div_found, 4);
    pll[13] = ' ';
    jim_hex(&pll[14], clocks->pll_stat, 4);
    jim_text(c, 4, 114, 2, pll, JIM_WHITE);
    jim_bars(c, H - 22, H);
}

int main(void)
{
    static jim_op1_clocks clocks;
    jim_op1_clocks_as_te_boot(&clocks);
    static jim_op1_panel_result panel;
    if (jim_op1_panel_init(&panel, 'A') != 0) {
        return 2; /* stopped: a probe named another variant, or I2C failed; no frame (SAFETY.md S8) */
    }
    const jim_canvas c = { frame, jim_op1_display_screen(panel.script) };
    if (c.screen.width == 0) {
        return 2;
    }
    draw(&c, &panel, "GPIO FRAME A", JIM_CYAN, &clocks);
    jim_op1_panel_frame_gpio(frame, (uint32_t)(c.screen.width * c.screen.height));

    for (int ms = 0; ms < 2000; ms++) {
        jim_op1_wait_cycles(JIM_OP1_CYCLES_PER_MS);
    }

    draw(&c, &panel, "PPI FRAME A", JIM_MAGENTA, &clocks);
    jim_op1_display_show(frame, c.screen);
    return 0;
}
