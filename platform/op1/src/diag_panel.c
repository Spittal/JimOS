/*
 * jimos-diag-panel: a diagnostic image for a unit whose owner confirmed it
 * has the Samsung panel (SAFETY.md S7 item 5, S8: the stock firmware's
 * register state read on the unit, E23; experiments E24-E26). Goes to
 * hardware only as a gated, released package (S5).
 *
 * Sets the clocks as TE-BOOT does, draws its screen into the frame, then
 * plays the panel script: the codec's register 0 chooses it as TE-BOOT does
 * (nonzero: the SAMSUNG script); a read that fails goes on in the SAMSUNG
 * script on the owner's word. The video starts streaming the frame partway
 * through the script (RGB_START), so the screen shows from then on; at the end
 * the results are drawn into it:
 *
 *   PANEL DIAG S         the script played ('S', or '?' if another)
 *   CODEC cccc rr        the codec's register 0 as read, and the read's status
 *   ID BY CODEC / ID BY OWNER, and S nnn (script steps played)
 *   PLL cccc dddd ssss   PLL_CTL and PLL_DIV as found, PLL_STAT after
 *   colour bars          white yellow cyan green magenta red blue black
 *
 * Nothing else: no audio, no NAND, no codec register written.
 *
 * jimos-diag-slow (E28) is the same image built with JIM_DIAG_SLOW_MS: every
 * pause of the script is that much longer (jim_op1_panel_slow_motion), so
 * the owner can time which step changes the screen. jimos-diag-codec (E29)
 * is built with JIM_DIAG_CODEC_SIGNAL: the panel lights 10 s after the start
 * if the codec answered nonzero, 30 s if the read failed, never if it
 * answered 0 (jim_op1_panel_codec_signal).
 */
#include <stdint.h>

#include "jim/platform/op1_clocks.h"
#include "jim/platform/op1_display.h"
#include "jim/platform/op1_panel.h"
#include "screen_text.h"

#ifndef JIM_DIAG_CODEC_SIGNAL
#define JIM_DIAG_CODEC_SIGNAL 0
#endif
#ifndef JIM_DIAG_SLOW_MS
#define JIM_DIAG_SLOW_MS 0
#endif

static jim_rgb565 frame[JIM_OP1_DISPLAY_MAX_PIXELS] __attribute__((section(".sdram"), aligned(32)));

static void draw(const jim_canvas *c, const jim_op1_panel_result *panel, const jim_op1_clocks *clocks, int done)
{
    const int W = c->screen.width, H = c->screen.height;
    jim_fill(c, 0, 0, W, H, JIM_BLACK);
    jim_text(c, 4, 4, 2, done ? (panel->script == 'S' ? "PANEL DIAG S" : "PANEL DIAG ?") : "PANEL DIAG ...",
             JIM_CYAN);
    char line[24] = "CODEC ";
    jim_hex(&line[6], panel->codec, 4);
    line[10] = ' ';
    jim_hex(&line[11], panel->codec_read, 2);
    jim_text(c, 4, 24, 2, done ? line : "CODEC ....", JIM_WHITE);
    if (done) {
        jim_text(c, 4, 42, 2, panel->by_owner ? "ID BY OWNER" : "ID BY CODEC", panel->by_owner ? JIM_YELLOW : JIM_GREEN);
        char steps[16] = "S ";
        jim_decimal(&steps[2], panel->steps);
        jim_text(c, 4 + 12 * 13, 42, 2, steps, JIM_WHITE);
    }
    char pll[24] = "PLL ";
    jim_hex(&pll[4], clocks->pll_ctl_found, 4);
    pll[8] = ' ';
    jim_hex(&pll[9], clocks->pll_div_found, 4);
    pll[13] = ' ';
    jim_hex(&pll[14], clocks->pll_stat, 4);
    jim_text(c, 4, 60, 2, pll, JIM_WHITE);
    jim_bars(c, H - 40, H);
    jim_fill(c, 0, 0, W, 1, JIM_WHITE); /* the screen's edges: where the window cuts the picture */
    jim_fill(c, 0, H - 1, W, H, JIM_WHITE);
    jim_fill(c, 0, 0, 1, H, JIM_WHITE);
    jim_fill(c, W - 1, 0, W, H, JIM_WHITE);
}

int main(void)
{
    static jim_op1_clocks clocks;
    jim_op1_clocks_as_te_boot(&clocks);
    static jim_op1_panel_result panel;
    const jim_canvas c = { frame, jim_op1_display_screen('S') };
    draw(&c, &panel, &clocks, 0);
    jim_op1_panel_slow_motion(JIM_DIAG_SLOW_MS);
    jim_op1_panel_codec_signal(JIM_DIAG_CODEC_SIGNAL);
    if (jim_op1_panel_init(&panel, 'S', frame) != 0) {
        return 2; /* stopped: what the frame shows is all there is (SAFETY.md S8) */
    }
    if (panel.script != 'S') {
        return 2;
    }
    draw(&c, &panel, &clocks, 1);
    for (;;) {
        jim_op1_panel_video_service(); /* as TE-BOOT's handler, after each frame (E28) */
    }
}
