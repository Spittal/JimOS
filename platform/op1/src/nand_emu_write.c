/*
 * jimos-emu-nandwrite (M6 stage 2, E113): the NAND write path proved in op1emu, never on a unit. Booted from the
 * emulated NAND by the boot ROM and TE-BOOT (scripts/emu-nand-write.sh), it draws a line a check, green when it
 * holds:
 *   REFUSE  erasing blocks 3 (TE-BOOT), 4 (the image), 79 and 132, programming block 5, and a spare whose mark byte
 *           isn't 0xFF, are all refused;
 *   ERASE   block 80 erases and reads back all 0xFF;
 *   PROGRAM its 64 pages, each 2048 bytes of a pattern and the BCH parity of its four 512-byte chunks in the spare,
 *           read back the same, every chunk clean;
 *   AGAIN   block 80 erased again reads all 0xFF;
 *   LAST    the region's last page (block 131, page 63) programs and reads back.
 * The script then compares the NAND before and after: nothing outside blocks 80-131 may differ.
 */
#include "bch.h"
#include "jim/platform/op1_clocks.h"
#include "jim/platform/op1_display.h"
#include "jim/platform/op1_panel.h"
#include "jim/platform/op1_usb.h"
#include "nand_read.h"
#include "nand_write.h"
#include "screen_text.h"

static jim_rgb565 frame[JIM_OP1_DISPLAY_MAX_PIXELS] __attribute__((section(".sdram"), aligned(32)));
static uint8_t data[JIM_NAND_PAGE] __attribute__((section(".sdram")));
static uint8_t back[JIM_NAND_PAGE + JIM_NAND_SPARE] __attribute__((section(".sdram")));
static uint8_t spare[JIM_NAND_SPARE];

static void line(const jim_op1_canvas *c, int y, const char *name, int ok)
{
    char text[24];
    jim_str_copy(text, sizeof text, name);
    jim_str_append(text, sizeof text, ok ? " OK" : " FAIL");
    jim_op1_text(c, 8, y, 2, text, ok ? JIM_GREEN : JIM_RED);
}

static void pattern(uint32_t page)
{
    for (uint32_t i = 0; i < JIM_NAND_PAGE; i++) {
        data[i] = (uint8_t)(i * 7u + page * 13u + (i >> 8));
    }
    for (uint32_t i = 0; i < JIM_NAND_SPARE; i++) {
        spare[i] = 0xFF;
    }
    for (uint32_t k = 0; k < 4u; k++) { /* the four chunks' parity at spare 8 + 8k (bytes 0 and 63 stay 0xFF) */
        jim_bch_encode(&data[k * JIM_BCH_DATA], &spare[8u + 8u * k]);
    }
}

static int erased(uint32_t block)
{
    int ok = 1;
    for (uint32_t p = 0; p < JIM_NAND_PAGES && ok; p += 21u) { /* pages 0, 21, 42, 63 */
        ok = !jim_nand_read(block, p, 0, back, JIM_NAND_PAGE + JIM_NAND_SPARE);
        for (uint32_t i = 0; i < JIM_NAND_PAGE + JIM_NAND_SPARE && ok; i++) {
            ok = back[i] == 0xFFu;
        }
    }
    return ok;
}

static int written(uint32_t block, uint32_t page)
{
    pattern(page);
    if (jim_nand_read(block, page, 0, back, JIM_NAND_PAGE + JIM_NAND_SPARE)) {
        return 0;
    }
    int ok = 1;
    for (uint32_t i = 0; i < JIM_NAND_PAGE; i++) {
        ok &= back[i] == data[i];
    }
    for (uint32_t k = 0; k < 4u; k++) {
        ok &= jim_bch_correct(&back[k * JIM_BCH_DATA], &back[JIM_NAND_PAGE + 8u + 8u * k]) == 0;
    }
    return ok;
}

int main(void)
{
    static jim_op1_clocks clocks;
    jim_op1_clocks_as_te_boot(&clocks);
    static jim_op1_panel_result panel;
    if (jim_op1_panel_init(&panel, 0, frame) != 0) {
        return 2;
    }
    const jim_op1_canvas c = { frame, jim_op1_display_screen(panel.script) };
    if (c.screen.width == 0) {
        return 2;
    }
    jim_op1_fill(&c, 0, 0, c.screen.width, c.screen.height, JIM_BLACK);
    jim_bch_init();
    jim_nand_reset();

    pattern(0);
    int refuse = jim_nand_erase(3) < 0 && jim_nand_erase(4) < 0 && jim_nand_erase(79) < 0 && jim_nand_erase(132) < 0 &&
                 jim_nand_program(5, 0, data, spare) < 0;
    spare[0] = 0x00;
    refuse &= jim_nand_program(80, 0, data, spare) < 0;
    line(&c, 4, "REFUSE", refuse);

    const int erase = jim_nand_erase(80) == 0 && erased(80);
    line(&c, 22, "ERASE", erase);

    int program = 1;
    for (uint32_t p = 0; p < JIM_NAND_PAGES && program; p++) {
        pattern(p);
        program = jim_nand_program(80, p, data, spare) == 0;
    }
    for (uint32_t p = 0; p < JIM_NAND_PAGES && program; p++) {
        program = written(80, p);
    }
    line(&c, 40, "PROGRAM", program);

    const int again = jim_nand_erase(80) == 0 && erased(80);
    line(&c, 58, "AGAIN", again);

    pattern(63);
    const int last = jim_nand_erase(131) == 0 && jim_nand_program(131, 63, data, spare) == 0 && written(131, 63);
    line(&c, 76, "LAST", last);

    jim_op1_display_show(frame, c.screen);
    jim_op1_usb_start();
    for (;;) {
        jim_op1_usb_service();
        if (panel.script == 'S') {
            jim_op1_panel_video_service();
        }
    }
}
