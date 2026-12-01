/*
 * Startup for JimOS images on the OP-1 (emulator only for now).
 *
 * Stack in the scratchpad, .bss zeroed (in L1) and .sdram_bss zeroed (the
 * core's state in SDRAM, op1.ld; .sdram itself is not cleared: whoever owns a
 * buffer there fills it), CYCLES started, then main. If main
 * returns, the core idles in a loop. main runs at IVG15 (E60); only IVG15 is unmasked here.
 */
    .section .text.start, "ax"
    .global start
    .type start, STT_FUNC
start:
    SP.H = __stack_top;
    SP.L = __stack_top;
    FP = SP;

    P0.H = __bss_start;
    P0.L = __bss_start;
    P1.H = __bss_end;
    P1.L = __bss_end;
    R0 = 0;
.Lzero:
    CC = P0 < P1 (IU);
    IF !CC JUMP .Lzeroed;
    [P0++] = R0;
    JUMP .Lzero;
.Lzeroed:

    P0.H = __sdram_bss_start;
    P0.L = __sdram_bss_start;
    P1.H = __sdram_bss_end;
    P1.L = __sdram_bss_end;
.Lzero_sdram:
    CC = P0 < P1 (IU);
    IF !CC JUMP .Lzeroed_sdram;
    [P0++] = R0;
    JUMP .Lzero_sdram;
.Lzeroed_sdram:

    R0 = SYSCFG;
    BITSET(R0, 1);          /* CCEN: start the cycle counter */
    SYSCFG = R0;
    CSYNC;

    /* M3.7 (E60): main runs at IVG15, the lowest priority, so interrupts (the audio DMA's) can preempt it. The boot
     * ROM enters here in its reset context, which nothing preempts; a run from RAM (E45) enters from the previous
     * image's IVG15 with interrupts masked. Either way: EVT15 points at main's entry, IVG15 unmasked, raised, and RTI
     * leaves the present level; IVG15 is then taken at once. */
    P0.H = 0xFFE0;
    P0.L = 0x203C;          /* EVT15 */
    R0.H = .Livg15;
    R0.L = .Livg15;
    [P0] = R0;
    CLI R1;
    BITSET(R1, 15);         /* IVG15 unmasked; nothing else yet */
    STI R1;
    RAISE 15;
    P0.H = .Lwait;
    P0.L = .Lwait;
    RETI = P0;
    RTI;
.Lwait:
    JUMP .Lwait;

.Livg15:
    [--SP] = RETI;          /* interrupts may nest from here on: higher priorities preempt main */
    SP += -12;              /* outgoing argument area the C ABI expects */
    CALL _main;
.Lhalt:
    IDLE;
    JUMP .Lhalt;
    .size start, . - start
