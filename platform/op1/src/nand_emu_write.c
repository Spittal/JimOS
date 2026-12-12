/*
 * jimos-emu-nandwrite (E134): the NAND write driver's suite (nand_write.c, SAFETY.md S3), in op1emu only, never on a
 * unit. Booted from the emulated NAND by the boot ROM and TE-BOOT (scripts/emu-nand-write.sh), it draws a line a
 * check, green when it holds. The script lays out a unit's NAND (TE-BOOT, an image at block 4, a YAFFS2 from block
 * 132) and marks block 4000 bad on page 0 and block 4001 on page 1.
 *   OUTSIDE  erasing blocks 0, 3, 4, 79 and 131, and programming a well-formed page into 5 and 131: refused
 *   BAD      erasing and programming the bad blocks 4000 and 4001: refused
 *   MALFORM  into erased block 4002: a wrong tags ECC, a wrong data ECC, object 0, chunk 0, a byte of spare 1-3 not
 *            0xFF, a checkpoint's sequence, an erased sequence: each refused (E124)
 *   WRITE    block 4002's 64 pages programmed well-formed and read back the same; page 5 again: refused
 *   UNKNOWN  block 4003, erased but not by this run: its page 0 programs (the driver reads it first), then again refused
 *   MARK     block 4004 marked bad: spare byte 0 of pages 0 and 1 00h; then its erase is refused
 *   UNMARK   E383 (S3's exception): a block not listed (4003, 100): refused; 4000, marked on page 0 alone (not this
 *            driver's mark), and 4008, not marked: left; 4007, erased, three pages written, marked bad by this
 *            driver: its erase refused, then unmarked, blank, a page programs and reads back; unmarked again: left
 * The script then compares the NAND before and after: only blocks 4002-4007 and 4024 may differ.
 */
#include "jim/platform/op1_clocks.h"
#include "jim/platform/op1_display.h"
#include "jim/platform/op1_panel.h"
#include "jim/platform/op1_usb.h"
#include "nand_read.h"
#include "nand_write.h"
#include "screen_text.h"
#include "yaffs_format.h"

static jim_rgb565 frame[JIM_OP1_DISPLAY_MAX_PIXELS] __attribute__((section(".sdram"), aligned(32)));
static uint8_t data[JIM_NAND_PAGE] __attribute__((section(".sdram"), aligned(4)));
static uint8_t back[JIM_NAND_PAGE + JIM_NAND_SPARE] __attribute__((section(".sdram"), aligned(4)));
static uint8_t spare[JIM_NAND_SPARE];

static void line(const jim_op1_canvas *c, int y, const char *name, int ok)
{
    char text[24];
    jim_str_copy(text, sizeof text, name);
    jim_str_append(text, sizeof text, ok ? " OK" : " FAIL");
    jim_op1_text(c, 8, y, 2, text, ok ? JIM_GREEN : JIM_RED);
}

/* `data` a pattern and `spare` a well-formed page's for these tags. */
static void page(uint32_t sequence, uint32_t object, uint32_t chunk, uint32_t seed)
{
    for (uint32_t i = 0; i < JIM_NAND_PAGE; i++) {
        data[i] = (uint8_t)(i * 7u + seed * 13u + (i >> 8));
    }
    const jim_yaffs_tags t = { sequence, object, chunk, JIM_NAND_PAGE };
    jim_yaffs_spare(&t, data, spare);
}

static int same(uint32_t block, uint32_t p)
{
    if (jim_nand_read(block, p, 0, back, JIM_NAND_PAGE + JIM_NAND_SPARE)) {
        return 0;
    }
    int ok = 1;
    for (uint32_t i = 0; i < JIM_NAND_PAGE; i++) {
        ok &= back[i] == data[i];
    }
    for (uint32_t i = 0; i < JIM_NAND_SPARE; i++) {
        ok &= back[JIM_NAND_PAGE + i] == spare[i];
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
    jim_nand_reset();

    page(0x5000, 0x500, 1, 0);
    const int outside = jim_nand_erase(0) < 0 && jim_nand_erase(3) < 0 && jim_nand_erase(4) < 0 &&
                        jim_nand_erase(79) < 0 && jim_nand_erase(131) < 0 && jim_nand_program(5, 0, data, spare) < 0 &&
                        jim_nand_program(131, 63, data, spare) < 0 && jim_nand_mark_bad(131) < 0;
    line(&c, 2, "OUTSIDE", outside);

    const int bad = jim_nand_erase(4000) < 0 && jim_nand_erase(4001) < 0 && jim_nand_program(4000, 2, data, spare) < 0 &&
                    jim_nand_program(4001, 2, data, spare) < 0;
    line(&c, 18, "BAD", bad);

    int malform = jim_nand_erase(4002) == 0;
    page(0x5000, 0x500, 1, 0);
    spare[24] ^= 1u;
    malform &= jim_nand_program(4002, 0, data, spare) < 0; /* the tags' ECC */
    page(0x5000, 0x500, 1, 0);
    spare[40] ^= 1u;
    malform &= jim_nand_program(4002, 0, data, spare) < 0; /* the data's ECC */
    page(0x5000, 0, 1, 0);
    malform &= jim_nand_program(4002, 0, data, spare) < 0; /* object 0 */
    page(0x5000, 0x500, 0, 0);
    malform &= jim_nand_program(4002, 0, data, spare) < 0; /* chunk 0 */
    page(0x5000, 0x500, 1, 0);
    spare[2] = 'I';
    malform &= jim_nand_program(4002, 0, data, spare) < 0; /* spare 1-3 */
    page(0x21, 0x500, 1, 0);
    malform &= jim_nand_program(4002, 0, data, spare) < 0; /* a checkpoint's sequence */
    page(0xFFFFFFFFu, 0x500, 1, 0);
    malform &= jim_nand_program(4002, 0, data, spare) < 0; /* an erased sequence */
    line(&c, 34, "MALFORM", malform);

    int write = 1;
    for (uint32_t p = 0; p < JIM_NAND_PAGES && write; p++) {
        page(0x5000, 0x500, p + 1u, p);
        write = jim_nand_program(4002, p, data, spare) == 0 && same(4002, p);
    }
    page(0x5000, 0x500, 6, 5);
    write &= jim_nand_program(4002, 5, data, spare) < 0;
    line(&c, 50, "WRITE", write);

    page(0x5001, 0x501, 1, 9);
    const int unknown = jim_nand_program(4003, 0, data, spare) == 0 && same(4003, 0) &&
                        jim_nand_program(4003, 0, data, spare) < 0;
    line(&c, 66, "UNKNOWN", unknown);

    /* E378: several erased blocks kept. A page is programmed without the read only as the next of a block this
     * driver erased; a page already programmed is refused whichever way it is asked, with other blocks erased between,
     * with the block pushed out of the table (18 more erases: it holds 16), and after its block is erased again. */
    int keptok = jim_nand_erase(4005) == 0 && jim_nand_erase(4006) == 0;
    page(0x5002, 0x502, 1, 21);
    keptok &= jim_nand_program(4005, 0, data, spare) == 0 && same(4005, 0);
    keptok &= jim_nand_program(4005, 0, data, spare) < 0;
    page(0x5003, 0x503, 1, 22);
    keptok &= jim_nand_program(4006, 0, data, spare) == 0 && same(4006, 0);
    page(0x5002, 0x502, 2, 23);
    keptok &= jim_nand_program(4005, 1, data, spare) == 0 && same(4005, 1);
    keptok &= jim_nand_program(4006, 0, data, spare) < 0 && jim_nand_program(4005, 0, data, spare) < 0;
    for (uint32_t b = 4007; b < 4025u; b++) {
        keptok &= jim_nand_erase(b) == 0;
    }
    keptok &= jim_nand_program(4005, 1, data, spare) < 0 && jim_nand_program(4006, 0, data, spare) < 0;
    page(0x5002, 0x502, 3, 24);
    keptok &= jim_nand_program(4005, 2, data, spare) == 0 && same(4005, 2);
    keptok &= jim_nand_program(4005, 2, data, spare) < 0;
    page(0x5002, 0x502, 5, 25);
    keptok &= jim_nand_program(4024, 4, data, spare) == 0 && same(4024, 4); /* out of order in a kept block */
    keptok &= jim_nand_program(4024, 4, data, spare) < 0;
    page(0x5002, 0x502, 1, 26);
    keptok &= jim_nand_program(4024, 0, data, spare) == 0 && jim_nand_program(4024, 0, data, spare) < 0;
    keptok &= jim_nand_erase(4005) == 0;
    page(0x5004, 0x504, 1, 27);
    keptok &= jim_nand_program(4005, 0, data, spare) == 0 && same(4005, 0) && jim_nand_program(4005, 0, data, spare) < 0;
    line(&c, 98, "KEPT", keptok);

    uint8_t s0 = 0xFF, s1 = 0xFF;
    const int mark = jim_nand_mark_bad(4004) == 0 && !jim_nand_read(4004, 0, JIM_NAND_PAGE, &s0, 1) &&
                     !jim_nand_read(4004, 1, JIM_NAND_PAGE, &s1, 1) && s0 == 0 && s1 == 0 && jim_nand_erase(4004) < 0;
    line(&c, 82, "MARK", mark);

    int un = jim_nand_unmark(4003) == -2 && jim_nand_unmark(100) == -2 && jim_nand_unmark(4000) == 1 &&
             jim_nand_erase(4000) < 0 && jim_nand_unmark(4008) == 1;
    un &= jim_nand_erase(4007) == 0;
    for (uint32_t p = 0; p < 3u; p++) {
        page(0x5007, 0x507, p + 1u, 30u + p);
        un &= jim_nand_program(4007, p, data, spare) == 0;
    }
    un &= jim_nand_mark_bad(4007) == 0 && jim_nand_erase(4007) < 0 && jim_nand_program(4007, 3, data, spare) < 0;
    un &= jim_nand_unmark(4007) == 0;
    s0 = s1 = 0;
    un &= !jim_nand_read(4007, 0, JIM_NAND_PAGE, &s0, 1) && !jim_nand_read(4007, 1, JIM_NAND_PAGE, &s1, 1) &&
          s0 == 0xFFu && s1 == 0xFFu;
    page(0x5008, 0x508, 1, 40);
    un &= jim_nand_program(4007, 0, data, spare) == 0 && same(4007, 0) && jim_nand_unmark(4007) == 1;
    line(&c, 114, "UNMARK", un);

    jim_op1_display_show(frame, c.screen);
    jim_op1_usb_start();
    for (;;) {
        jim_op1_usb_service();
        if (panel.script == 'S') {
            jim_op1_panel_video_service();
        }
    }
}
