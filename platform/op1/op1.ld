/*
 * Memory layout for JimOS images on the OP-1's ADSP-BF524 (emulator only
 * until the emulator gate exists, SAFETY.md S5).
 *
 *   code        L1 instruction SRAM  0xFFA00000, 48 KB (32 KB and 16 KB, contiguous; the stock image uses all 48)
 *   data, bss   L1 data bank A       0xFF800000, 16 KB
 *   rodata      L1 data bank B       0xFF900000, 16 KB
 *   stack       scratchpad           0xFFB00000, 4 KB (grows down from the top)
 *   .sdram_bss  SDRAM                0x02000000, zeroed by crt0: the JimOS core's
 *                                    state (core/gfx, hal, ui, os), kept out of L1,
 *                                    which is for audio (docs/plans/system-budget.md)
 *   .sdram      SDRAM                after it, not loaded (buffers)
 *   .persist    SDRAM                0x02400000, not loaded, never zeroed: what outlives an image
 *                                    run from RAM (E45): the frame buffer, the video's DMA
 *                                    descriptor, the hand-off record
 *   (staging)   SDRAM                0x02800000, 1 MB: an image received over USB (ramrun.c)
 *   .ramrun_text SDRAM               0x02C00000, loaded: the loader that replaces L1 with a
 *                                    received image, so it must not live in L1 itself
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
    sdram      (rw)  : ORIGIN = 0x02000000, LENGTH = 4M
    persist    (rw)  : ORIGIN = 0x02400000, LENGTH = 4M
    ramrun     (rx)  : ORIGIN = 0x02C00000, LENGTH = 64K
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
    } > sdram
    .sdram (NOLOAD) : { *(.sdram .sdram.*) } > sdram
    /* Read-only data used rarely, loaded into SDRAM (E59): the panel's start-up script, read once at power-on. */
    .sdram_rodata : { *(.sdram_rodata .sdram_rodata.*) } > sdram
    /* In a fixed order, so every image finds each at the same address (E45): the hand-off record, then the
     * frame buffer (a fixed size), then the video's DMA descriptor. */
    .persist (NOLOAD) : {
        KEEP(*(.persist.0record))
        KEEP(*(.persist.1frame))
        KEEP(*(.persist.2desc))
        KEEP(*(.persist.3log))
        *(.persist .persist.*)
    } > persist
    .ramrun_text : { *(.ramrun_text .ramrun_text.*) } > ramrun
    __stack_top = ORIGIN(scratch) + LENGTH(scratch) - 16;

    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame) }
}
