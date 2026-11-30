/*
 * jimos-diag-panel: a diagnostic image for a unit whose owner confirmed it
 * has panel variant A (SAFETY.md S7 item 5, S8; experiment E20). Goes to
 * hardware only as a gated, released package (S5).
 *
 * Plays the panel script with the owner's confirmation: where the probe
 * identifies no variant, it goes on in A's script, TE-BOOT's own traffic for
 * that panel, instead of stopping. Then it shows what the probes read:
 *
 *   PANEL DIAG A
 *   A1 wwww wwww wwww    the five words read after command 0x00A1
 *      wwww wwww
 *   04 wwww wwww wwww    the five read after 0x0004 (TE-BOOT's test for A:
 *      wwww wwww         the low bytes of the 2nd and 3rd are FE, 94)
 *   ID OK  or  ID BY OWNER   the probe identified A, or the owner's word did
 *   S nnn                the script steps played
 *   colour bars          white yellow cyan green magenta red blue black
 *
 * Nothing else: no audio, no NAND, no codec.
 */
#include <stdint.h>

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

int main(void)
{
    static jim_op1_panel_result panel;
    if (jim_op1_panel_init(&panel, 'A') != 0) {
        return 2; /* stopped: a probe named another variant, or I2C failed; no frame (SAFETY.md S8) */
    }
    const jim_canvas c = { frame, jim_op1_display_screen(panel.script) };
    const int W = c.screen.width, H = c.screen.height;
    if (W == 0) {
        return 2;
    }
    jim_fill(&c, 0, 0, W, H, JIM_BLACK);
    jim_text(&c, 4, 4, 2, "PANEL DIAG", JIM_CYAN);
    jim_text(&c, 4 + 12 * 11, 4, 2, panel.script == 'A' ? "A" : "?", JIM_CYAN);
    words(&c, 24, "A1", &panel.id[0]);
    words(&c, 60, "04", &panel.id[5]);
    jim_text(&c, 4, 96, 2, panel.by_owner ? "ID BY OWNER" : "ID OK", panel.by_owner ? JIM_YELLOW : JIM_GREEN);
    char line[16] = "S ";
    jim_decimal(&line[2], panel.steps);
    jim_text(&c, 4 + 12 * 13, 96, 2, line, JIM_WHITE);
    jim_bars(&c, H - 36, H);
    jim_op1_display_show(frame, c.screen);
    return 0;
}
