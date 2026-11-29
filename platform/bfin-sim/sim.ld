/*
 * Memory layout for bfin-elf-run. The simulator models flat memory with no
 * cache or SDRAM latency, and no pipeline stalls, so cycle counts measured
 * here are an instruction-level estimate (docs/architecture.md, "What
 * simulator cycle counts mean"), closest to hardware for L1-resident code.
 */
ENTRY(start)

SECTIONS
{
    . = 0x00001000;
    .text : {
        KEEP(*(.text.start))
        *(.text .text.*)
    }
    .rodata : { *(.rodata .rodata.*) }
    .data : { *(.data .data.*) }
    .bss (NOLOAD) : {
        __bss_start = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(4);
        __bss_end = .;
    }
    __stack_top = 0x03FFFF00;

    /DISCARD/ : { *(.comment) *(.note*) }
}
