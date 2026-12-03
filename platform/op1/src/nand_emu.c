/*
 * jimos-emu-nandread (M6 stage 4, docs/plans/m6-storage.md): the read-only NAND driver (nand_read.c) proved in op1emu
 * before it reads a unit. Booted from the NAND by the boot ROM and TE-BOOT (scripts/emu-e6.sh --boot-rom), as hello
 * is: the panel set up, then the NAND read and the results drawn, a line each, for the screenshots:
 *   the ID (op1emu: 2CDC9095, byte 4 56), the reset and status;
 *   block 4's first 16 pages, FNV-1a, to compare with the same 32 KiB of the image file (the host's, E112);
 *   blocks 4-131: erased, with data, marked bad.
 * Nothing is written: the driver can't (SAFETY.md S3, read-only NAND code).
 */
#include "jim/platform/op1_clocks.h"
#include "jim/platform/op1_cycles.h"
#include "jim/platform/op1_display.h"
#include "jim/platform/op1_panel.h"
#include "jim/platform/op1_usb.h"
#include "nand_read.h"
#include "screen_text.h"

static jim_rgb565 frame[JIM_OP1_DISPLAY_MAX_PIXELS] __attribute__((section(".sdram"), aligned(32)));
static uint8_t page[JIM_NAND_PAGE + JIM_NAND_SPARE] __attribute__((section(".sdram")));

static void hex_line(const jim_op1_canvas *c, int y, const char *label, uint32_t v, int digits, jim_rgb565 colour)
{
    char line[32], n[12];
    jim_str_copy(line, sizeof line, label);
    jim_hex(n, v, digits);
    jim_str_append(line, sizeof line, n);
    jim_op1_text(c, 8, y, 2, line, colour);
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
    hex_line(&c, 4, "CTL ", jim_nand_ctl(), 4, JIM_WHITE);
    const int reset = jim_nand_reset();
    uint8_t id[5] = { 0 };
    const int idr = jim_nand_read_id(id);
    hex_line(&c, 22, "ID ", (uint32_t)id[0] << 24 | (uint32_t)id[1] << 16 | (uint32_t)id[2] << 8 | id[3], 8,
             reset || idr ? JIM_RED : JIM_WHITE);
    hex_line(&c, 40, "ID4 ", id[4], 2, JIM_WHITE);
    hex_line(&c, 40, "         ST ", (uint32_t)jim_nand_status(), 2, JIM_WHITE);
    uint32_t h = 0x811C9DC5u;
    int failed = 0;
    for (uint32_t p = 0; p < 16u && !failed; p++) {
        failed = jim_nand_read(4, p, 0, page, JIM_NAND_PAGE);
        for (uint32_t i = 0; i < JIM_NAND_PAGE && !failed; i++) {
            h = (h ^ page[i]) * 0x01000193u;
        }
    }
    hex_line(&c, 58, "B4 ", h, 8, failed ? JIM_RED : JIM_CYAN);
    uint32_t erased = 0, used = 0, bad = 0, errors = 0;
    for (uint32_t b = 4; b <= 131u; b++) {
        uint8_t spare1[JIM_NAND_SPARE];
        if (jim_nand_read(b, 0, 0, page, JIM_NAND_PAGE + JIM_NAND_SPARE) ||
            jim_nand_read(b, 1, JIM_NAND_PAGE, spare1, JIM_NAND_SPARE)) {
            errors++;
            continue;
        }
        int all_ff = 1; /* the data area: a block TE-BOOT wrote has ECC words in its spare, so data comes first */
        for (uint32_t i = 0; i < JIM_NAND_PAGE; i++) {
            all_ff &= page[i] == 0xFFu;
        }
        if (!all_ff) {
            used++;
        } else if (page[JIM_NAND_PAGE] != 0xFFu || page[JIM_NAND_PAGE + 63u] != 0xFFu || spare1[63] != 0xFFu) {
            bad++; /* an empty block with a mark: Micron's (spare byte 0) or the boot ROM's (byte 63, pages 0-1) */
        } else {
            erased++;
        }
    }
    hex_line(&c, 76, "ERASED ", erased, 3, JIM_GREEN);
    hex_line(&c, 94, "DATA ", used, 3, JIM_WHITE);
    hex_line(&c, 112, "BAD ", bad, 3, bad ? JIM_YELLOW : JIM_WHITE);
    hex_line(&c, 130, "ERR ", errors, 3, errors ? JIM_RED : JIM_WHITE);
    jim_op1_display_show(frame, c.screen);
    jim_op1_usb_start();
    for (;;) {
        jim_op1_usb_service();
        if (panel.script == 'S') {
            jim_op1_panel_video_service();
        }
    }
}
