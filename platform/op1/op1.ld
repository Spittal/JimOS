/*
 * Memory layout for JimOS images on the OP-1's ADSP-BF524 (emulator only
 * until the emulator gate exists, SAFETY.md S5).
 *
 *   code        L1 instruction SRAM  0xFFA00000, 48 KB (32 KB and 16 KB, contiguous; the stock image uses all 48)
 *   data, bss   L1 data bank A       0xFF800000, 16 KB
 *   rodata      L1 data bank B       0xFF900000, 16 KB
 *   stack       scratchpad           0xFFB00000, 4 KB (grows down from the top)
 *   .sdram_bss  L1 data bank A       after .bss, zeroed by crt0: the JimOS core's state
 *                                    (core/gfx, hal, ui, os). Named for where it was until
 *                                    E63: in SDRAM, uncached, the core's traffic to it made
 *                                    the video underrun
 *   .bulk       SDRAM                0x00100000, 31 MB, not loaded: the big memory modules ask for (the
 *                                    tape's tracks, tape.md), cleared by memory DMA (bulk.c)
 *   .sdram      SDRAM                after it, not loaded (buffers)
 *   .persist    SDRAM                0x02400000, not loaded, never zeroed: what outlives an image
 *                                    run from RAM (E45): the frame buffer, the video's DMA
 *                                    descriptor, the hand-off record
 *   (staging)   SDRAM                0x02800000, 1 MB: an image received over USB (ramrun.c)
 *   .ramrun_text SDRAM               loaded at 0x02C01000, run at 0x02C08000: the loader that
 *                                    replaces L1 with a received image, so it must not live in L1
 *                                    itself; copied to where it runs first, which no image loads
 *                                    into (E63: SOUND2's loader, run where it was loaded, overwrote
 *                                    itself with a changed loader and hung)
 *
 * The loader (TE-BOOT, or op1emu's host loader) puts the sections in place
 * by DMA; nothing ever writes L1 instruction memory with core stores
 * (docs/hardware/l1-memory.md). 0x02000000 is where the stock firmware keeps
 * its frame buffers, so TE-BOOT has the SDRAM there set up.
 */
ENTRY(start)

MEMORY
{
    l1_code    (rx)  : ORIGIN = 0xFFA00000, LENGTH = 48K
    l1_data_a  (rw)  : ORIGIN = 0xFF800000, LENGTH = 16K
    l1_data_b  (rw)  : ORIGIN = 0xFF900000, LENGTH = 16K
    scratch    (rw)  : ORIGIN = 0xFFB00000, LENGTH = 4K
    bulk       (rw)  : ORIGIN = 0x00100000, LENGTH = 31M
    sdram      (rw)  : ORIGIN = 0x02000000, LENGTH = 4M
    persist    (rw)  : ORIGIN = 0x02400000, LENGTH = 4M
    ramrun_ld  (rx)  : ORIGIN = 0x02C01000, LENGTH = 28K
    ramrun_run (rx)  : ORIGIN = 0x02C08000, LENGTH = 32K
}

SECTIONS
{
    .text : {
        KEEP(*(.text.start))
        *(.text .text.*)
    } > l1_code
    .rodata : { *(.rodata .rodata.*) } > l1_data_b
    /* L1 data bank B's free space, not loaded or zeroed: buffers their owners fill (the audio ring, E48). */
    .l1b (NOLOAD) : { *(.l1b .l1b.*) } > l1_data_b
    .data : { *(.data .data.*) } > l1_data_a
    .bss (NOLOAD) : {
        __bss_start = .;
        *(EXCLUDE_FILE(*libjim_gfx.a:* *libjim_hal.a:* *libjim_ui.a:* *libjim_os.a:*) .bss
          EXCLUDE_FILE(*libjim_gfx.a:* *libjim_hal.a:* *libjim_ui.a:* *libjim_os.a:*) .bss.*
          EXCLUDE_FILE(*libjim_gfx.a:* *libjim_hal.a:* *libjim_ui.a:* *libjim_os.a:*) COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > l1_data_a
    .sdram_bss (NOLOAD) : {
        . = ALIGN(4);
        __sdram_bss_start = .;
        *libjim_gfx.a:*(.bss .bss.* COMMON)
        *libjim_hal.a:*(.bss .bss.* COMMON)
        *libjim_ui.a:*(.bss .bss.* COMMON)
        *libjim_os.a:*(.bss .bss.* COMMON)
        . = ALIGN(4);
        __sdram_bss_end = .;
    } > l1_data_a /* E63: in L1 after all. In SDRAM the core's uncached traffic to it (the UI kit's 5.6 KB record of
                   * what is drawn, rewritten at every tile of every redraw) starved the video while keys were
                   * played: PPI underruns, the picture shifted (E40's cause again) */
    .sdram (NOLOAD) : { *(.sdram .sdram.*) } > sdram
    /* tape.md T1: the big memory modules ask for, not loaded; cleared by memory DMA (bulk.c) */
    .bulk (NOLOAD) : { *(.bulk .bulk.*) } > bulk
    /* Read-only data used rarely, loaded into SDRAM (E59): the panel's start-up script, read once at power-on. */
    .sdram_rodata : { *(.sdram_rodata .sdram_rodata.*) } > sdram
    /* In a fixed order, so every image finds each at the same address (E45): the hand-off record, then the
     * frame buffer (a fixed size), then the video's DMA descriptor. */
    .persist (NOLOAD) : {
        KEEP(*(.persist.0record))
        KEEP(*(.persist.1frame))
        KEEP(*(.persist.2desc))
        KEEP(*(.persist.3log))
        /* E69: the crash record and `alive`, after the log so earlier addresses stay. First 32 bytes kept clear:
         * images before E69 (SOUND4) put their loader's `zero` word (ramrun.c) right after the log, and a RAM run
         * from them writes it. */
        . = ALIGN(32);
        . += 32;
        KEEP(*(.persist.4crash))
        KEEP(*(.persist.5stack))
        *(.persist .persist.*)
    } > persist
    /* Loaded at 0x02C01000, run from 0x02C08000 once copied there (ramrun.c, E63): the running loader's own
     * address is never a block of the image it loads, so a changed loader cannot overwrite itself mid-copy.
     * Images before E63 (SOUND2) run their loader from 0x02C00000: 0x02C01000 is clear of it. */
    .ramrun_text : {
        ___ramrun_text_start = .;
        *(.ramrun_text .ramrun_text.*)
        ___ramrun_text_end = .;
    } > ramrun_run AT> ramrun_ld
    ___ramrun_text_load = LOADADDR(.ramrun_text);
    __stack_top = ORIGIN(scratch) + LENGTH(scratch) - 16;

    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame) }
}
