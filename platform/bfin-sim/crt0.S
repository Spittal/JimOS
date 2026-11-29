/*
 * Startup for programs run in GDB's Blackfin simulator (bfin-elf-run).
 * Not for hardware: the OP-1 platform has its own boot path.
 *
 * Sets up the stack, zeroes .bss, enables the CYCLES counter, calls main,
 * and ends the simulation with the simulator's exit instructions:
 * HLT (exit status 0) when main returns 0, ABORT (exit status 1) otherwise.
 */
    .section .text.start, "ax"
    .global start
    .type start, STT_FUNC
start:
    SP.H = __stack_top;
    SP.L = __stack_top;
    FP = SP;

    /* Zero .bss, one byte at a time (runs once; simplicity wins). */
    P0.H = __bss_start;
    P0.L = __bss_start;
    P1.H = __bss_end;
    P1.L = __bss_end;
    R0 = 0;
.Lzero:
    CC = P0 < P1 (IU);
    IF !CC JUMP .Lzeroed;
    B[P0++] = R0;
    JUMP .Lzero;
.Lzeroed:

    /* SYSCFG.CCEN: start the 64-bit cycle counter. */
    R0 = SYSCFG;
    BITSET(R0, 1);
    SYSCFG = R0;
    CSYNC;

    SP += -12;          /* outgoing argument area the C ABI expects */
    CALL _main;
    CC = R0 == 0;
    IF !CC JUMP .Lfail;
    HLT;
.Lfail:
    ABORT;
    .size start, . - start
