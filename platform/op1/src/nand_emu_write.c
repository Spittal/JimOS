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
 * The stock storage area's guards (M7, E122), on the YAFFS2 the script lays out (block 132 holds its files; the
 * script makes block 3000 a checkpoint's):
 *   YREFUSE refused: erasing block 132 (data); programming 132's erased page 20 (another sequence), a free block's
 *           page 5 before its page 0, a spare with a mark byte or a checkpoint's sequence; erasing block 79;
 *           and a spare without JimOS's mark ("JIM" in bytes 1-3);
 *   YWRITE  free block 4000: page 0 then page 1 with one sequence number program and read back; page 1 again
 *           (not erased) and page 2 with another sequence are refused; then 4000, JimOS's whole, erases;
 *   YCKPT   the checkpoint's block 3000 erases and reads back erased;
 *   YMIXED  block 3100 (the script: page 0 JimOS's, page 1 not) is refused an erase.
 * The YAFFS2 pages are well-formed (tags ECC, data Hamming ECC: yaffs_page()); YREFUSE also tries a wrong tags ECC, a
 * wrong data ECC and object 0 (E124: refused).
 * The script then compares the NAND before and after: outside blocks 80-131, only blocks that were free or the
 * checkpoint's may differ.
 */
#include "bch.h"
#include "jim/platform/op1_clocks.h"
#include "jim/platform/op1_display.h"
#include "jim/platform/op1_panel.h"
#include "jim/platform/op1_usb.h"
#include "nand_read.h"
#include "nand_write.h"
#include "yaffs_write.h"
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

/* `data` and `spare` as a page of TE's YAFFS2 (E119, E121), with JimOS's mark: tags, their ECC, the data's ECC. */
static void yaffs_page(uint32_t sequence, uint32_t object, uint32_t chunk)
{
    for (uint32_t i = 0; i < JIM_NAND_SPARE; i++) {
        spare[i] = 0xFF;
    }
    spare[1] = 'J', spare[2] = 'I', spare[3] = 'M';
    const uint32_t v[4] = { sequence, object, chunk, JIM_NAND_PAGE };
    for (unsigned k = 0; k < 4u; k++) {
        for (unsigned b = 0; b < 4u; b++) {
            spare[4u + 4u * k + b] = (uint8_t)(v[k] >> (8u * b));
        }
    }
    jim_yaffs_tags_ecc(spare + 4, spare + 20);
    for (uint32_t k = 0; k < 8u; k++) {
        uint16_t e0, e1;
        jim_yaffs_hamming(data + 256u * k, &e0, &e1);
        spare[32u + 4u * k] = (uint8_t)e0, spare[33u + 4u * k] = (uint8_t)(e0 >> 8);
        spare[34u + 4u * k] = (uint8_t)e1, spare[35u + 4u * k] = (uint8_t)(e1 >> 8);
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
    line(&c, 2, "REFUSE", refuse);

    const int erase = jim_nand_erase(80) == 0 && erased(80);
    line(&c, 18, "ERASE", erase);

    int program = 1;
    for (uint32_t p = 0; p < JIM_NAND_PAGES && program; p++) {
        pattern(p);
        program = jim_nand_program(80, p, data, spare) == 0;
    }
    for (uint32_t p = 0; p < JIM_NAND_PAGES && program; p++) {
        program = written(80, p);
    }
    line(&c, 34, "PROGRAM", program);

    const int again = jim_nand_erase(80) == 0 && erased(80);
    line(&c, 50, "AGAIN", again);

    pattern(63);
    const int last = jim_nand_erase(131) == 0 && jim_nand_program(131, 63, data, spare) == 0 && written(131, 63);
    line(&c, 66, "LAST", last);

    /* the stock storage area */
    pattern(0);
    yaffs_page(0x1234, 0x500, 1);
    int yrefuse = jim_nand_erase(132) < 0 && jim_nand_program(132, 20, data, spare) < 0 &&
                  jim_nand_program(4001, 5, data, spare) < 0 && jim_nand_erase(79) < 0;
    spare[0] = 0x00;
    yrefuse &= jim_nand_program(4001, 0, data, spare) < 0; /* the bad-block mark byte */
    spare[0] = 0xFF, spare[2] = 0xFF;
    yrefuse &= jim_nand_program(4001, 0, data, spare) < 0; /* without JimOS's mark */
    yaffs_page(0x21, 0x500, 1);
    yrefuse &= jim_nand_program(4001, 0, data, spare) < 0; /* a checkpoint's sequence */
    yaffs_page(0x1234, 0x500, 1);
    spare[24] ^= 1u;
    yrefuse &= jim_nand_program(4001, 0, data, spare) < 0; /* a wrong tags ECC */
    yaffs_page(0x1234, 0x500, 1);
    spare[40] ^= 1u;
    yrefuse &= jim_nand_program(4001, 0, data, spare) < 0; /* a wrong data ECC */
    yaffs_page(0x1234, 0, 0);
    yrefuse &= jim_nand_program(4001, 0, data, spare) < 0; /* object 0, chunk 0 */
    line(&c, 82, "YREFUSE", yrefuse);

    yaffs_page(0x1234, 0x500, 1);
    int ywrite = jim_nand_program(4000, 0, data, spare) == 0;
    yaffs_page(0x1234, 0x500, 2);
    ywrite &= jim_nand_program(4000, 1, data, spare) == 0;
    ywrite &= jim_nand_read(4000, 1, 0, back, JIM_NAND_PAGE + JIM_NAND_SPARE) == 0;
    for (uint32_t i = 0; i < JIM_NAND_PAGE && ywrite; i++) {
        ywrite = back[i] == data[i];
    }
    ywrite &= jim_nand_program(4000, 1, data, spare) < 0; /* not erased */
    yaffs_page(0x1235, 0x500, 3);
    ywrite &= jim_nand_program(4000, 2, data, spare) < 0 && jim_nand_erase(4000) == 0 && erased(4000);
    line(&c, 98, "YWRITE", ywrite);

    const int yckpt = jim_nand_erase(3000) == 0 && erased(3000);
    line(&c, 114, "YCKPT", yckpt);
    line(&c, 130, "YMIXED", jim_nand_erase(3100) < 0);

    jim_op1_display_show(frame, c.screen);
    jim_op1_usb_start();
    for (;;) {
        jim_op1_usb_service();
        if (panel.script == 'S') {
            jim_op1_panel_video_service();
        }
    }
}
