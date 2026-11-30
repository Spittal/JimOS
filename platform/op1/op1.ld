/*
 * Memory layout for JimOS images on the OP-1's ADSP-BF524 (emulator only
 * until the emulator gate exists, SAFETY.md S5).
 *
 *   code        L1 instruction SRAM  0xFFA00000, 32 KB
 *   data, bss   L1 data bank A       0xFF800000, 16 KB
 *   rodata      L1 data bank B       0xFF900000, 16 KB
 *   stack       scratchpad           0xFFB00000, 4 KB (grows down from the top)
 *   .sdram      SDRAM                0x02000000, not loaded (frame buffers)
 *
 * The loader (TE-BOOT, or op1emu's host loader) puts the sections in place
 * by DMA; nothing ever writes L1 instruction memory with core stores
 * (docs/hardware/l1-memory.md). 0x02000000 is where the stock firmware keeps
 * its frame buffers, so TE-BOOT has the SDRAM there set up.
 */
ENTRY(start)

MEMORY
{
    l1_code    (rx)  : ORIGIN = 0xFFA00000, LENGTH = 32K
    l1_data_a  (rw)  : ORIGIN = 0xFF800000, LENGTH = 16K
    l1_data_b  (rw)  : ORIGIN = 0xFF900000, LENGTH = 16K
    scratch    (rw)  : ORIGIN = 0xFFB00000, LENGTH = 4K
    sdram      (rw)  : ORIGIN = 0x02000000, LENGTH = 1M
}

SECTIONS
{
    .text : {
        KEEP(*(.text.start))
        *(.text .text.*)
    } > l1_code
    .rodata : { *(.rodata .rodata.*) } > l1_data_b
    .data : { *(.data .data.*) } > l1_data_a
    .bss (NOLOAD) : {
        __bss_start = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > l1_data_a
    .sdram (NOLOAD) : { *(.sdram .sdram.*) } > sdram
    __stack_top = ORIGIN(scratch) + LENGTH(scratch) - 16;

    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame) }
}
