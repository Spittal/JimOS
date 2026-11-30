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
 * answered 0 (jim_op1_panel_codec_signal). jimos-diag-usb (E30) is built
 * with JIM_DIAG_USB: after the script (played or stopped) it also tells
 * everything over the USB port, as string descriptors (op1_usb.h):
 *
 *   serial         S<script><variant> C<codec> R<read> O<by owner> N<steps> T<I2C failures>
 *   configuration  SPI <packets> OR <rx or> AND <rx and> LAST <3 bytes> STAT <SPI_STAT>
 *   interface      PLL <ctl found> <div found> <stat> USB <requests>
 *
 * jimos-diag-ruler (E31, E32) is jimos-diag-usb drawing, instead of its
 * text, a ruler over the whole 334 x 240 video frame, not only the 320 x 160
 * window JimOS draws in: a grid line every 10 pixels (every 50 white), the x
 * (landscape column, x = 0 at the frame's last line) labelled every 20 in
 * yellow, y every 20 in cyan; sawteeth whose height is the pixel's last
 * digit (green: columns, at y 30 and 208; magenta: rows, at x 150 and 250).
 * The frame outside the 320 x 160 window is tinted (x 320-333 blue, y
 * 160-239 red). A photo of the panel tells which part of the frame it shows,
 * to the pixel.
 */
#include <stdint.h>

#include "jim/platform/op1_clocks.h"
#include "jim/platform/op1_cycles.h"
#include "jim/platform/op1_display.h"
#include "jim/platform/op1_panel.h"
#include "jim/platform/op1_restart.h"
#include "jim/platform/op1_usb.h"
#include "screen_text.h"

#ifndef JIM_DIAG_CODEC_SIGNAL
#define JIM_DIAG_CODEC_SIGNAL 0
#endif
#ifndef JIM_DIAG_USB
#define JIM_DIAG_USB 0
#endif
#ifndef JIM_DIAG_RULER
#define JIM_DIAG_RULER 0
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

#define GREY 0x4208u
#define DARK_BLUE 0x0008u
#define DARK_RED 0x4000u

/* The ruler over the whole video frame (E31). */
static void draw_ruler(void)
{
    const jim_op1_screen s = jim_op1_display_screen('S');
    const jim_canvas c = { frame, { s.lines, 240, s.script, s.lines, s.stride } };
    const int W = c.screen.width, H = c.screen.height;
    jim_fill(&c, 0, 0, W, H, JIM_BLACK);
    jim_fill(&c, s.width, 0, W, H, DARK_BLUE);
    jim_fill(&c, 0, s.height, s.width, H, DARK_RED);
    for (int x = 0; x < W; x += 10) {
        jim_fill(&c, x, 0, x + 1, H, x % 50 == 0 ? JIM_WHITE : GREY);
    }
    for (int y = 0; y < H; y += 10) {
        jim_fill(&c, 0, y, W, y + 1, y % 50 == 0 ? JIM_WHITE : GREY);
    }
    /* Sawteeth: the tooth at column x is 3 * (x % 10 + 1) rows tall (green), the one at row y
     * 3 * (y % 10 + 1) columns long (magenta), so the first tooth inside an edge gives the pixel. */
    for (int x = 0; x < W; x++) {
        const int tooth = 3 * (x % 10 + 1);
        jim_fill(&c, x, 30, x + 1, 30 + tooth, JIM_GREEN);
        jim_fill(&c, x, 208, x + 1, 208 + tooth, JIM_GREEN);
    }
    for (int y = 0; y < H; y++) {
        const int tooth = 3 * (y % 10 + 1);
        jim_fill(&c, 150, y, 150 + tooth, y + 1, JIM_MAGENTA);
        jim_fill(&c, 250, y, 250 + tooth, y + 1, JIM_MAGENTA);
    }
    jim_fill(&c, W - 1, 0, W, H, JIM_MAGENTA); /* the frame's first line */
    char n[12];
    for (int x = 0; x < W; x += 20) {
        jim_decimal(n, (uint32_t)x);
        jim_text(&c, x + 2, 12, 1, n, JIM_YELLOW);
        jim_text(&c, x + 2, 92, 1, n, JIM_YELLOW);
    }
    for (int y = 0; y < H; y += 20) {
        jim_decimal(n, (uint32_t)y);
        jim_text(&c, 192, y + 2, 1, n, JIM_CYAN);
        jim_text(&c, 292, y + 2, 1, n, JIM_CYAN);
    }
}

#if JIM_DIAG_USB
/* Appends `text` at *at. */
static void put_text(char *line, unsigned *at, const char *text)
{
    while (*text && *at < JIM_OP1_USB_STRING_MAX) {
        line[(*at)++] = *text++;
    }
    line[*at] = 0;
}

/* Appends `text`, then `value` in `digits` hex digits (0: decimal), at *at. */
static void put(char *line, unsigned *at, const char *text, uint32_t value, int digits)
{
    put_text(line, at, text);
    char number[12];
    if (digits) {
        jim_hex(number, value, digits);
    } else {
        jim_decimal(number, value);
    }
    for (const char *n = number; *n && *at < JIM_OP1_USB_STRING_MAX; n++) {
        line[(*at)++] = *n;
    }
    line[*at] = 0;
}

static void report(const jim_op1_panel_result *panel, const jim_op1_clocks *clocks)
{
    char line[JIM_OP1_USB_STRING_MAX + 1];
    unsigned at = 0;
    const char sv[3] = { panel->script ? panel->script : '-', panel->variant ? panel->variant : '-', 0 };
    put_text(line, &at, "S");
    put_text(line, &at, sv);
    put(line, &at, " C", panel->codec, 4);
    put(line, &at, " R", panel->codec_read, 1);
    put(line, &at, " O", panel->by_owner, 1);
    put(line, &at, " N", panel->steps, 0);
    put(line, &at, " T", panel->twi_failed, 0);
    jim_op1_usb_set_string(JIM_OP1_USB_SERIAL, line);

    jim_op1_panel_spi spi;
    jim_op1_panel_spi_seen(&spi);
    at = 0;
    put(line, &at, "SPI ", spi.packets, 0);
    put(line, &at, " OR ", spi.rx_or, 2);
    put(line, &at, " AND ", spi.rx_and, 2);
    put(line, &at, " LAST ", (uint32_t)spi.rx_last[0] << 16 | (uint32_t)spi.rx_last[1] << 8 | spi.rx_last[2], 6);
    put(line, &at, " STAT ", spi.stat_last, 4);
    jim_op1_usb_set_string(JIM_OP1_USB_CONFIGURATION, line);

    at = 0;
    put(line, &at, "PLL ", clocks->pll_ctl_found, 4);
    put(line, &at, " ", clocks->pll_div_found, 4);
    put(line, &at, " ", clocks->pll_stat, 4);
    jim_op1_usb_set_string(JIM_OP1_USB_INTERFACE, line);
}

/* Vendor request 1 (E33): the pins now, as 22 bytes, little-endian: "JP", PORTFIO, PORTGIO,
 * PORTHIO, their INEN, PORTGIO_DIR, PORTHIO_DIR, then the cycle counter. */
static void put16(uint8_t *out, uint16_t v)
{
    out[0] = (uint8_t)v;
    out[1] = (uint8_t)(v >> 8);
}

static int vendor_in(uint8_t request, uint16_t value, uint8_t *out, unsigned max)
{
    (void)value;
    if (request != 1 || max < 22) {
        return -1;
    }
    jim_op1_panel_pins_seen p;
    jim_op1_panel_pins(&p);
    out[0] = 'J';
    out[1] = 'P';
    put16(out + 2, p.f);
    put16(out + 4, p.g);
    put16(out + 6, p.h);
    put16(out + 8, p.f_inen);
    put16(out + 10, p.g_inen);
    put16(out + 12, p.h_inen);
    put16(out + 14, p.g_dir);
    put16(out + 16, p.h_dir);
    const uint32_t t = jim_op1_cycles();
    put16(out + 18, (uint16_t)t);
    put16(out + 20, (uint16_t)(t >> 16));
    return 22;
}

/* Serves the report over USB, and the video if it runs, for ever. */
static void serve(const jim_op1_panel_result *panel, const jim_op1_clocks *clocks)
{
    jim_op1_usb_set_string(JIM_OP1_USB_MANUFACTURER, "JimOS");
    jim_op1_usb_set_string(JIM_OP1_USB_PRODUCT, JIM_DIAG_RULER ? "JimOS diagnostics E34" : "JimOS diagnostics E30");
    report(panel, clocks);
    jim_op1_usb_on_vendor_in(vendor_in);
    jim_op1_usb_start();
    for (;;) {
        jim_op1_usb_poll();
        if (jim_op1_usb_restart_asked()) {
            const uint32_t start = jim_op1_cycles();
            while (jim_op1_cycles() - start < 50u * JIM_OP1_CYCLES_PER_MS) {
                jim_op1_usb_poll(); /* the status stage */
            }
            jim_op1_restart();
        }
        if (panel->script == 'S') {
            jim_op1_panel_video_service();
        }
    }
}
#endif

int main(void)
{
    static jim_op1_clocks clocks;
    jim_op1_clocks_as_te_boot(&clocks);
    static jim_op1_panel_result panel;
    const jim_canvas c = { frame, jim_op1_display_screen('S') };
    if (JIM_DIAG_RULER) {
        draw_ruler();
    } else {
        draw(&c, &panel, &clocks, 0);
    }
    jim_op1_panel_slow_motion(JIM_DIAG_SLOW_MS);
    jim_op1_panel_codec_signal(JIM_DIAG_CODEC_SIGNAL);
    if (jim_op1_panel_init(&panel, 'S', frame) != 0 || panel.script != 'S') {
#if JIM_DIAG_USB
        serve(&panel, &clocks); /* stopped: no frame, but the report */
#endif
        return 2; /* stopped: what the frame shows is all there is (SAFETY.md S8) */
    }
    if (!JIM_DIAG_RULER) {
        draw(&c, &panel, &clocks, 1);
    }
#if JIM_DIAG_USB
    serve(&panel, &clocks);
#endif
    for (;;) {
        jim_op1_panel_video_service(); /* as TE-BOOT's handler, after each frame (E28) */
    }
}
